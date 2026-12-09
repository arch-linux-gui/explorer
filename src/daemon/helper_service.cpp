#include "helper_service.h"

#include "core/atomic_file.h"
#include "core/helper_dbus.h"
#include "core/pacman_conf.h"
#include "core/pacman_conf_edit.h"
#include "helper_commands.h"
#include "polkit_authority.h"
#include "proc_scan.h"
#include "staging.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

#include <csignal>
#include <spdlog/spdlog.h>
#include <sys/stat.h>

namespace
{

// More fds than any AUR build produces; bounds the work per call.
constexpr qsizetype maxPackageFiles = 64;

QString busyText()
{
    return QStringLiteral("another operation is running");
}

QString cancelledText()
{
    return QStringLiteral("Operation cancelled");
}

}  // namespace

struct HelperService::Operation
{
    QString id;
    QString owner;  // unique bus name of the caller that started it
    OutputBuffer output;
    bool cancelled = false;
    QPointer<QProcess> process;
    std::function<bool()> onSuccess;  // runs after pacman exits with 0
    QPointer<QFutureWatcher<Staging::Result>> staging;
    QList<QDBusUnixFileDescriptor> packageFiles;  // kept open while staging
    QString stagingDirectory;
};

HelperService::HelperService(const HelperConfig& config, const QDBusConnection& bus, QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_bus(bus)
    , m_polkit(
          new PolkitAuthority(config.sessionBus ? QDBusConnection::sessionBus() : QDBusConnection::systemBus(), this))
    , m_idleTimer(new QTimer(this))
{
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(m_config.idleTimeoutMs);
    connect(m_idleTimer,
            &QTimer::timeout,
            this,
            []()
            {
                spdlog::info("idle, exiting");
                QCoreApplication::quit();
            });
    updateIdleTimer();
}

HelperService::~HelperService()
{
    // Never reached with an operation running (the helper only quits when
    // idle), but if it were: QProcess's destructor would SIGKILL pacman
    // mid-transaction. Leave the child running instead.
    if (m_operation && m_operation->process && m_operation->process->state() != QProcess::NotRunning)
    {
        m_operation->process->setParent(nullptr);
    }
}

// ---------------------------------------------------------------------------
// D-Bus methods
// ---------------------------------------------------------------------------

QString HelperService::Install(const QStringList& names, bool asDeps)
{
    QString error;
    if (!HelperCommands::validatePackageNames(names, error))
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument), error);
        return { };
    }
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this, names, asDeps](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      startPacman(HelperCommands::install(names, asDeps));
                  });
    return { };
}

QString HelperService::Remove(const QStringList& names, bool force)
{
    QString error;
    if (!HelperCommands::validatePackageNames(names, error))
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument), error);
        return { };
    }
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this, names, force](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      startPacman(HelperCommands::remove(names, force));
                  });
    return { };
}

QString HelperService::Upgrade()
{
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      startPacman(HelperCommands::upgrade());
                  });
    return { };
}

QString HelperService::InstallBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps)
{
    if (packageFiles.isEmpty() || packageFiles.size() > maxPackageFiles)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument),
                       QStringLiteral("expected 1 to %1 package files").arg(maxPackageFiles));
        return { };
    }
    for (const QDBusUnixFileDescriptor& file : packageFiles)
    {
        struct stat st { };
        if (!file.isValid() || ::fstat(file.fileDescriptor(), &st) != 0 || !S_ISREG(st.st_mode))
        {
            sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument),
                           QStringLiteral("every package file must be an open regular file"));
            return { };
        }
    }
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this, packageFiles, asDeps](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      Operation& operation = beginOperation(request);
                      operation.packageFiles = packageFiles;

                      QList<int> fds;
                      for (const QDBusUnixFileDescriptor& file : packageFiles)
                      {
                          fds << file.fileDescriptor();
                      }

                      // Copying and loading packages can take a while: keep the event
                      // loop (and so the bus) responsive. The worker has its own alpm
                      // handle and touches nothing else.
                      auto* watcher = new QFutureWatcher<Staging::Result>(this);
                      operation.staging = watcher;
                      connect(watcher,
                              &QFutureWatcher<Staging::Result>::finished,
                              this,
                              [this, watcher, asDeps]()
                              {
                                  watcher->deleteLater();
                                  if (m_operation && m_operation->staging == watcher)
                                  {
                                      onStagingDone(asDeps);
                                  }
                              });
                      watcher->setFuture(QtConcurrent::run(Staging::stagePackages, fds, m_config.stagingDir, dbPath()));
                  });
    return { };
}

QString HelperService::SetRepositoryEnabled(const QString& repository, bool enabled)
{
    if (!HelperCommands::isConfigurableRepository(repository))
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument),
                       QStringLiteral("only multilib, chaotic-aur, alg-repo and alg-settings can be configured"));
        return { };
    }
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    // Checked before asking for a password that would be wasted.
    const QString required = HelperCommands::requiredRepository(repository);
    if (enabled && !required.isNull() && !isRepositoryEnabled(required))
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorFailed),
                       QStringLiteral("enable [%1] before [%2]").arg(required, repository));
        return { };
    }
    authorizeThen(HelperDBus::actionConfigureRepositories,
                  [this, repository, enabled](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      if (enabled && repository == QLatin1String("chaotic-aur"))
                      {
                          // The repository is unusable without its key and
                          // mirrorlist; ALG ships both in [alg-repo].
                          startPacman(HelperCommands::installChaoticKeyring(),
                                      [this, repository, enabled]() { return rewritePacmanConf(repository, enabled); });
                          return;
                      }
                      finishOperation(rewritePacmanConf(repository, enabled));
                  });
    return { };
}

void HelperService::Cancel(const QString& operationId)
{
    if (!m_operation || m_operation->id != operationId)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorInvalidArgument),
                       QStringLiteral("no running operation with this id"));
        return;
    }
    if (message().service() != m_operation->owner)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorNotAuthorized),
                       QStringLiteral("only the caller that started an operation can cancel it"));
        return;
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this, operationId](const QDBusMessage& request)
                  {
                      if (!m_operation || m_operation->id != operationId)
                      {
                          replyError(request,
                                     HelperDBus::errorInvalidArgument,
                                     QStringLiteral("no running operation with this id"));
                          return;
                      }
                      m_operation->cancelled = true;
                      QProcess* process = m_operation->process;
                      // SIGINT only, and only to our own child: pacman then
                      // aborts cleanly, or refuses while committing.
                      if (process && process->state() == QProcess::Running && process->processId() > 0)
                      {
                          ::kill(static_cast<pid_t>(process->processId()), SIGINT);
                      }
                      m_bus.send(request.createReply());
                  });
}

bool HelperService::RemoveStaleLock()
{
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return false;
    }
    authorizeThen(HelperDBus::actionManagePackages,
                  [this](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      const QString lock = QDir(dbPath()).filePath(QStringLiteral("db.lck"));
                      bool removed = false;
                      if (QFileInfo::exists(lock) && !ProcScan::isProcessRunning(m_config.procRoot, "pacman"))
                      {
                          removed = QFile::remove(lock);
                          spdlog::info("removed stale lock {}: {}", lock.toStdString(), removed);
                      }
                      m_bus.send(request.createReply(QVariant(removed)));
                  });
    return false;
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

void HelperService::authorizeThen(const char* actionId, AuthorizedHandler handler)
{
    setDelayedReply(true);
    const QDBusMessage request = message();
    ++m_pendingAuthorizations;
    updateIdleTimer();

    m_polkit->checkAuthorization(request.service(),
                                 QString::fromLatin1(actionId),
                                 [this, request, handler = std::move(handler)](bool authorized, const QString& error)
                                 {
                                     --m_pendingAuthorizations;
                                     if (authorized)
                                     {
                                         handler(request);
                                     }
                                     else
                                     {
                                         spdlog::warn(
                                             "{} denied: {}", request.service().toStdString(), error.toStdString());
                                         replyError(request, HelperDBus::errorNotAuthorized, error);
                                     }
                                     updateIdleTimer();
                                 });
}

bool HelperService::rejectIfBusy(const QDBusMessage& request)
{
    if (!m_operation)
    {
        return false;
    }
    replyError(request, HelperDBus::errorBusy, busyText());
    return true;
}

void HelperService::replyError(const QDBusMessage& request, const char* errorName, const QString& text)
{
    m_bus.send(request.createErrorReply(QString::fromLatin1(errorName), text));
}

HelperService::Operation& HelperService::beginOperation(const QDBusMessage& request)
{
    m_operation = std::make_unique<Operation>();
    m_operation->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_operation->owner = request.service();
    spdlog::info("operation {} ({}) for {}",
                 m_operation->id.toStdString(),
                 request.member().toStdString(),
                 m_operation->owner.toStdString());
    // The reply goes out before any signal of the operation.
    m_bus.send(request.createReply(QVariant(m_operation->id)));
    updateIdleTimer();
    return *m_operation;
}

// ---------------------------------------------------------------------------
// pacman
// ---------------------------------------------------------------------------

void HelperService::startPacman(const QStringList& arguments, std::function<bool()> onSuccess)
{
    auto* process = new QProcess(this);
    process->setProgram(m_config.pacman);
    process->setArguments(arguments);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    m_operation->process = process;
    m_operation->onSuccess = std::move(onSuccess);

    connect(process,
            &QProcess::started,
            this,
            [this, process]()
            {
                // Cancel arrived while pacman was still starting.
                if (m_operation && m_operation->process == process && m_operation->cancelled)
                {
                    ::kill(static_cast<pid_t>(process->processId()), SIGINT);
                }
            });
    connect(process,
            &QProcess::readyReadStandardOutput,
            this,
            [this, process]()
            {
                if (m_operation && m_operation->process == process)
                {
                    onPacmanOutput();
                }
            });
    connect(process,
            &QProcess::finished,
            this,
            [this, process](int exitCode, QProcess::ExitStatus exitStatus)
            {
                if (m_operation && m_operation->process == process)
                {
                    onPacmanFinished(exitCode, exitStatus);
                }
            });
    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, process](QProcess::ProcessError error)
            {
                if (m_operation && m_operation->process == process)
                {
                    onPacmanError(error);
                }
            });

    spdlog::info("running {} {}", m_config.pacman.toStdString(), arguments.join(' ').toStdString());
    process->start();
}

void HelperService::onPacmanOutput()
{
    const QStringList lines = m_operation->output.feed(m_operation->process->readAllStandardOutput());
    for (const QString& line : lines)
    {
        sendOutputSignal(line);
    }
}

void HelperService::onPacmanFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    onPacmanOutput();
    for (const QString& line : m_operation->output.finish())
    {
        sendOutputSignal(line);
    }

    if (m_operation->cancelled)
    {
        m_operation->output.addLine(cancelledText());
        finishOperation(false);
        return;
    }
    if (exitStatus != QProcess::NormalExit || exitCode != 0)
    {
        m_operation->output.addLine(exitStatus == QProcess::NormalExit
                                        ? QStringLiteral("pacman exited with code %1").arg(exitCode)
                                        : QStringLiteral("pacman crashed"));
        finishOperation(false);
        return;
    }
    const std::function<bool()> onSuccess = m_operation->onSuccess;
    finishOperation(onSuccess ? onSuccess() : true);
}

void HelperService::onPacmanError(QProcess::ProcessError error)
{
    // Other errors are followed by finished(); FailedToStart is not.
    if (error == QProcess::FailedToStart)
    {
        m_operation->output.addLine(
            QStringLiteral("cannot start %1: %2").arg(m_config.pacman, m_operation->process->errorString()));
        finishOperation(false);
    }
}

void HelperService::onStagingDone(bool asDeps)
{
    const Staging::Result result = m_operation->staging->result();
    m_operation->staging = nullptr;
    m_operation->stagingDirectory = result.directory;
    m_operation->packageFiles.clear();

    if (m_operation->cancelled)
    {
        m_operation->output.addLine(cancelledText());
        finishOperation(false);
        return;
    }
    if (!result.ok)
    {
        sendOutput(result.error);
        finishOperation(false);
        return;
    }
    startPacman(HelperCommands::installFiles(result.files, asDeps));
}

// ---------------------------------------------------------------------------
// pacman.conf
// ---------------------------------------------------------------------------

bool HelperService::rewritePacmanConf(const QString& repository, bool enabled)
{
    const QString& path = m_config.pacmanConf;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        sendOutput(QStringLiteral("cannot read %1: %2").arg(path, file.errorString()));
        return false;
    }
    const QString contents = QString::fromUtf8(file.readAll());
    file.close();

    const QString updated = PacmanConfEdit::setRepositoryEnabled(
        contents, repository, enabled, HelperCommands::defaultSectionBody(repository));
    if (PacmanConf::isRepositoryEnabled(updated, repository) != enabled)
    {
        sendOutput(QStringLiteral("cannot change [%1] in %2: unexpected file layout").arg(repository, path));
        return false;
    }
    if (updated == contents)
    {
        sendOutput(QStringLiteral("[%1] is already %2").arg(repository, enabled ? "enabled" : "disabled"));
        return true;
    }

    QString error;
    if (!AtomicFile::replace(path, updated.toUtf8(), 0644, path + QStringLiteral(".bak"), &error))
    {
        sendOutput(error);
        return false;
    }
    sendOutput(QStringLiteral("%1 [%2] in %3").arg(enabled ? "Enabled" : "Disabled", repository, path));
    return true;
}

bool HelperService::isRepositoryEnabled(const QString& repository) const
{
    QFile file(m_config.pacmanConf);
    return file.open(QIODevice::ReadOnly)
        && PacmanConf::isRepositoryEnabled(QString::fromUtf8(file.readAll()), repository);
}

QString HelperService::dbPath() const
{
    if (!m_config.dbPath.isEmpty())
    {
        return m_config.dbPath;
    }
    QFile file(m_config.pacmanConf);
    return PacmanConfEdit::dbPath(file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString());
}

// ---------------------------------------------------------------------------
// Signals and lifetime
// ---------------------------------------------------------------------------

void HelperService::sendOutput(const QString& line)
{
    m_operation->output.addLine(line);
    sendOutputSignal(line);
}

void HelperService::sendOutputSignal(const QString& line)
{
    // A targeted signal: the bus delivers it to the operation's owner only,
    // so other local users never see what is being installed.
    QDBusMessage signal = QDBusMessage::createTargetedSignal(m_operation->owner,
                                                             QString::fromLatin1(HelperDBus::objectPath),
                                                             QString::fromLatin1(HelperDBus::interfaceName),
                                                             QStringLiteral("OperationOutput"));
    signal << m_operation->id << line;
    m_bus.send(signal);
}

void HelperService::finishOperation(bool success, const QString& message)
{
    const QString text = !message.isEmpty() ? message : success ? QString() : m_operation->output.tail();
    spdlog::info("operation {} finished: {}", m_operation->id.toStdString(), success ? "success" : "failure");

    QDBusMessage signal = QDBusMessage::createTargetedSignal(m_operation->owner,
                                                             QString::fromLatin1(HelperDBus::objectPath),
                                                             QString::fromLatin1(HelperDBus::interfaceName),
                                                             QStringLiteral("OperationFinished"));
    signal << m_operation->id << success << text;
    m_bus.send(signal);

    if (m_operation->process)
    {
        m_operation->process->deleteLater();
    }
    Staging::removeDirectory(m_operation->stagingDirectory);
    m_operation.reset();
    updateIdleTimer();
}

void HelperService::updateIdleTimer()
{
    if (!m_operation && m_pendingAuthorizations == 0)
    {
        m_idleTimer->start();
    }
    else
    {
        m_idleTimer->stop();
    }
}
