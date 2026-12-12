#include "helper_service.h"

#include "conflict_check.h"
#include "core/alpm_wrapper.h"
#include "core/atomic_file.h"
#include "core/helper_dbus.h"
#include "core/pacman_conf.h"
#include "core/pacman_conf_edit.h"
#include "helper_commands.h"
#include "keyring_refresh.h"
#include "polkit_authority.h"
#include "pseudo_terminal.h"
#include "staging.h"
#include "stale_lock.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSocketNotifier>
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
    std::function<void()> onSuccess;  // runs after the process exits with 0
    QString failure;  // last output line if the process fails
    QStringList processOutput;  // the current process's lines
    QPointer<QFutureWatcher<Staging::Result>> staging;
    // InstallRemovingConflicts' check of the conflict removals.
    QPointer<QFutureWatcher<TransactionPreview>> conflictCheck;
    QList<QDBusUnixFileDescriptor> packageFiles;  // kept open while staging
    QString stagingDirectory;
    // pacman's output, while it runs on a pseudo-terminal.
    std::unique_ptr<PseudoTerminal> terminal;
    QPointer<QSocketNotifier> terminalNotifier;
    PacmanOutput pacmanOutput;
    // For the timings in the log: since beginOperation().
    QElapsedTimer elapsed;
    bool sawOutput = false;
    OperationProgress::Phase loggedPhase = OperationProgress::Phase::Preparing;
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

QString HelperService::RefreshKeyring()
{
    if (m_operation)
    {
        sendErrorReply(QString::fromLatin1(HelperDBus::errorBusy), busyText());
        return { };
    }
    // It installs and upgrades packages, like Upgrade.
    authorizeThen(HelperDBus::actionManagePackages,
                  [this](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      // The -Su follows the -Sy in the same operation, so the
                      // newer databases never stay behind with only the keyring
                      // upgraded: no partial upgrade is left.
                      startProcess(m_config.pacman,
                                   KeyringRefresh::updateKeyring(),
                                   [this]() { startPacman(KeyringRefresh::upgradeSystem()); });
                  });
    return { };
}

QString HelperService::UpgradeAndInstall(const QStringList& names)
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
                  [this, names](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      startPacman(HelperCommands::upgradeAndInstall(names));
                  });
    return { };
}

QString HelperService::UpgradeAndInstallDeps(const QStringList& names)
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
                  [this, names](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      startProcess(m_config.pacman,
                                   HelperCommands::upgradeAndInstall(names),
                                   [this, names]() { startPacman(HelperCommands::markAsDependencies(names)); });
                  });
    return { };
}

QString HelperService::InstallRemovingConflicts(const QStringList& names, const QStringList& conflicts, bool upgrade)
{
    QString error;
    if (!ConflictCheck::validate(names, conflicts, error))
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
                  [this, names, conflicts, upgrade](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      if (!upgrade)
                      {
                          checkConflictsThenInstall(names, conflicts, false);
                          return;
                      }
                      // The check must see the databases -Su installs from;
                      // the -Su follows in the same operation, so no partial
                      // upgrade is left (as in RefreshKeyring).
                      startProcess(m_config.pacman,
                                   HelperCommands::syncDatabases(),
                                   [this, names, conflicts]() { checkConflictsThenInstall(names, conflicts, true); });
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
    authorizeThen(HelperDBus::actionConfigureRepositories,
                  [this, repository, enabled](const QDBusMessage& request)
                  {
                      if (rejectIfBusy(request))
                      {
                          return;
                      }
                      beginOperation(request);
                      if (enabled && repository == QLatin1String(ChaoticAur::repository))
                      {
                          // The repository is unusable without its key and
                          // mirrorlist. The key is set up on every run: the
                          // keyring may be new (the live ISO makes one per boot).
                          runChaoticAurSetup(ChaoticAur::setupSteps());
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
                      QString error;
                      const StaleLock::Result result = StaleLock::removeIfStale(lock, m_config.procRoot, &error);
                      if (result != StaleLock::Result::NoLock)
                      {
                          spdlog::info("stale lock {}: {} {}",
                                       lock.toStdString(),
                                       StaleLock::resultName(result),
                                       error.toStdString());
                      }
                      m_bus.send(request.createReply(QVariant(result == StaleLock::Result::Removed)));
                  });
    return false;
}

QString HelperService::InitializeKeyring()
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
                      // Counted like an authorization: the helper must not
                      // exit while systemd is being asked.
                      ++m_pendingAuthorizations;
                      updateIdleTimer();
                      SystemdUnit::queryState(
                          m_bus,
                          QString::fromLatin1(SystemdUnit::pacmanInit),
                          this,
                          [this, request](SystemdUnit::State pacmanInit)
                          {
                              --m_pendingAuthorizations;
                              updateIdleTimer();
                              if (rejectIfBusy(request))
                              {
                                  return;
                              }
                              const QString lock = QDir(dbPath()).filePath(QStringLiteral("db.lck"));
                              const QString refusal = KeyringSetup::refusal(
                                  QFileInfo(lock).exists() || QFileInfo(lock).isSymLink(), pacmanInit);
                              if (!refusal.isEmpty())
                              {
                                  spdlog::info("InitializeKeyring refused: {}", refusal.toStdString());
                                  replyError(request, HelperDBus::errorFailed, refusal);
                                  return;
                              }
                              beginOperation(request);
                              runKeyringSetup(KeyringSetup::steps());
                          });
                  });
    return { };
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
    m_operation->elapsed.start();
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

void HelperService::startPacman(const QStringList& arguments)
{
    startProcess(m_config.pacman, arguments);
}

void HelperService::startProcess(const QString& program,
                                 const QStringList& arguments,
                                 std::function<void()> onSuccess,
                                 const QString& failure)
{
    if (m_operation->process)
    {
        m_operation->process->deleteLater();  // a finished earlier step
    }
    // An earlier step's terminal: stop watching it before closing it.
    if (m_operation->terminalNotifier)
    {
        m_operation->terminalNotifier->setEnabled(false);
        m_operation->terminalNotifier->deleteLater();
    }
    m_operation->terminal.reset();
    m_operation->pacmanOutput = PacmanOutput();

    auto* process = new QProcess(this);
    process->setProgram(program);
    process->setArguments(arguments);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    m_operation->process = process;

    // pacman on a terminal: progress bars, and output as it happens.
    // pacman-key's short output is read from a pipe as before.
    if (program == m_config.pacman)
    {
        auto terminal = std::make_unique<PseudoTerminal>();
        QString error;
        if (terminal->open(error))
        {
            terminal->attach(*process);
            // The parser reads pacman's English messages; UTF-8 for the rest.
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
            environment.remove(QStringLiteral("LANGUAGE"));
            environment.remove(QStringLiteral("COLUMNS"));
            process->setProcessEnvironment(environment);

            auto* notifier = new QSocketNotifier(terminal->masterFd(), QSocketNotifier::Read, this);
            connect(notifier,
                    &QSocketNotifier::activated,
                    this,
                    [this, notifier]()
                    {
                        if (m_operation && m_operation->terminalNotifier == notifier)
                        {
                            onTerminalOutput();
                        }
                    });
            m_operation->terminal = std::move(terminal);
            m_operation->terminalNotifier = notifier;
        }
        else
        {
            spdlog::warn("{}; reading pacman's output from a pipe, without progress", error.toStdString());
        }
    }
    m_operation->onSuccess = std::move(onSuccess);
    m_operation->failure = failure;
    m_operation->processOutput.clear();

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

    spdlog::info("running {} {} ({} ms into operation {})",
                 program.toStdString(),
                 arguments.join(' ').toStdString(),
                 m_operation->elapsed.elapsed(),
                 m_operation->id.toStdString());
    process->start();
    if (m_operation->terminal)
    {
        // The child has its copies (or failed to start); keeping ours would
        // keep the terminal open after pacman exits.
        m_operation->terminal->closeSlave();
    }
}

void HelperService::runChaoticAurSetup(QList<ChaoticAur::Step> steps)
{
    if (steps.isEmpty())
    {
        finishOperation(rewritePacmanConf(QString::fromLatin1(ChaoticAur::repository), true));
        return;
    }
    const ChaoticAur::Step step = steps.takeFirst();
    const QString& program = step.program == ChaoticAur::Program::PacmanKey ? m_config.pacmanKey : m_config.pacman;
    startProcess(
        program,
        step.arguments,
        [this, step, steps = std::move(steps)]()
        {
            if (step.checkFingerprint && !ChaoticAur::listsPinnedKey(m_operation->processOutput.join('\n')))
            {
                sendOutput(step.failure);
                finishOperation(false);
                return;
            }
            runChaoticAurSetup(steps);
        },
        step.failure);
}

void HelperService::runKeyringSetup(QList<KeyringSetup::Step> steps)
{
    if (steps.isEmpty())
    {
        finishOperation(true);
        return;
    }
    const KeyringSetup::Step step = steps.takeFirst();
    startProcess(
        m_config.pacmanKey,
        step.arguments,
        [this, steps = std::move(steps)]() { runKeyringSetup(steps); },
        step.failure);
}

void HelperService::onPacmanOutput()
{
    const QStringList lines = m_operation->output.feed(m_operation->process->readAllStandardOutput());
    for (const QString& line : lines)
    {
        sendOutputSignal(line);
    }
    // Bounded like the tail: only short outputs (pacman-key --finger) are read.
    m_operation->processOutput << lines;
    if (m_operation->processOutput.size() > OutputBuffer::defaultTailLines)
    {
        m_operation->processOutput.remove(0, m_operation->processOutput.size() - OutputBuffer::defaultTailLines);
    }
}

void HelperService::onTerminalOutput()
{
    PseudoTerminal& terminal = *m_operation->terminal;
    const QByteArray data = terminal.readAvailable();
    if (!data.isEmpty() && !m_operation->sawOutput)
    {
        m_operation->sawOutput = true;
        spdlog::info("first output after {} ms", m_operation->elapsed.elapsed());
    }
    handleTerminalUpdate(m_operation->pacmanOutput.feed(data));
    if (terminal.atEnd() && m_operation->terminalNotifier)
    {
        // Readable for good (EIO) once pacman is gone.
        m_operation->terminalNotifier->setEnabled(false);
    }
}

void HelperService::handleTerminalUpdate(const PacmanOutput::Update& update)
{
    for (const QString& line : update.lines)
    {
        sendOutput(line);
    }
    m_operation->processOutput << update.lines;
    if (m_operation->processOutput.size() > OutputBuffer::defaultTailLines)
    {
        m_operation->processOutput.remove(0, m_operation->processOutput.size() - OutputBuffer::defaultTailLines);
    }
    if (!update.progressChanged)
    {
        return;
    }
    const OperationProgress& progress = m_operation->pacmanOutput.progress();
    if (progress.phase != m_operation->loggedPhase)
    {
        m_operation->loggedPhase = progress.phase;
        spdlog::info("phase {} at {}% after {} ms",
                     OperationProgressText::phaseName(progress.phase).toStdString(),
                     progress.percent,
                     m_operation->elapsed.elapsed());
    }
    sendProgressSignal(progress);
}

void HelperService::onPacmanFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    spdlog::info(
        "{} exited after {} ms", m_operation->process->program().toStdString(), m_operation->elapsed.elapsed());
    if (m_operation->terminal)
    {
        // What pacman wrote before it exited is still in the terminal.
        onTerminalOutput();
        handleTerminalUpdate(m_operation->pacmanOutput.finish());
        if (m_operation->terminalNotifier)
        {
            m_operation->terminalNotifier->setEnabled(false);
        }
    }
    onPacmanOutput();
    for (const QString& line : m_operation->output.finish())
    {
        sendOutputSignal(line);
        m_operation->processOutput << line;
    }

    if (m_operation->cancelled)
    {
        m_operation->output.addLine(cancelledText());
        finishOperation(false);
        return;
    }
    if (exitStatus != QProcess::NormalExit || exitCode != 0)
    {
        const QString name = m_operation->process->program() == m_config.pacmanKey ? QStringLiteral("pacman-key")
                                                                                   : QStringLiteral("pacman");
        m_operation->output.addLine(exitStatus == QProcess::NormalExit
                                        ? QStringLiteral("%1 exited with code %2").arg(name).arg(exitCode)
                                        : QStringLiteral("%1 crashed").arg(name));
        if (!m_operation->failure.isEmpty())
        {
            m_operation->output.addLine(m_operation->failure);
        }
        finishOperation(false);
        return;
    }
    const std::function<void()> onSuccess = std::move(m_operation->onSuccess);
    if (onSuccess)
    {
        onSuccess();
        return;
    }
    finishOperation(true);
}

void HelperService::onPacmanError(QProcess::ProcessError error)
{
    // Other errors are followed by finished(); FailedToStart is not.
    if (error == QProcess::FailedToStart)
    {
        m_operation->output.addLine(QStringLiteral("cannot start %1: %2")
                                        .arg(m_operation->process->program(), m_operation->process->errorString()));
        if (!m_operation->failure.isEmpty())
        {
            m_operation->output.addLine(m_operation->failure);
        }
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

void HelperService::checkConflictsThenInstall(const QStringList& names, const QStringList& conflicts, bool upgrade)
{
    sendOutput(QStringLiteral("Checking which installed packages the installation removes..."));
    InstallPreviewRequest preview;
    preview.targets = names;
    preview.upgradeSystem = upgrade;
    preview.needed = true;
    preview.removeConflicts = true;
    const AlpmConfig config = alpmConfig();

    // Loading the databases takes a moment: keep the bus responsive. The
    // worker has its own alpm handle and touches nothing else.
    auto* watcher = new QFutureWatcher<TransactionPreview>(this);
    m_operation->conflictCheck = watcher;
    connect(watcher,
            &QFutureWatcher<TransactionPreview>::finished,
            this,
            [this, watcher, names, conflicts, upgrade]()
            {
                watcher->deleteLater();
                if (!m_operation || m_operation->conflictCheck != watcher)
                {
                    return;
                }
                m_operation->conflictCheck = nullptr;
                if (m_operation->cancelled)
                {
                    m_operation->output.addLine(cancelledText());
                    finishOperation(false);
                    return;
                }
                const ConflictCheck::Result check = ConflictCheck::evaluate(watcher->result(), conflicts);
                for (const QString& line : check.lines)
                {
                    sendOutput(line);
                }
                if (!check.ok)
                {
                    spdlog::warn("InstallRemovingConflicts refused: {}", check.lines.join(' ').toStdString());
                    if (upgrade)
                    {
                        finishUpgradeThenFail(check.lines.join(' '));
                        return;
                    }
                    finishOperation(false);
                    return;
                }
                startPacman(HelperCommands::installRemovingConflicts(names, upgrade));
            });
    watcher->setFuture(
        QtConcurrent::run([config, preview]() { return AlpmWrapper::previewInstallFor(config, preview); }));
}

void HelperService::finishUpgradeThenFail(const QString& reason)
{
    // The -Sy already ran: stopping here would leave sync databases newer
    // than the installed packages, and the next -S of anything would be a
    // partial upgrade. Upgrade what is installed, then report the refusal.
    sendOutput(QStringLiteral("The requested packages are not installed. Finishing the system upgrade the package list "
                              "refresh started, so the system is not left partly upgraded..."));
    const QString refused = QStringLiteral("The installation was not started: %1 The system was upgraded.").arg(reason);
    startProcess(
        m_config.pacman,
        HelperCommands::finishUpgrade(),
        [this, refused]() { finishOperation(false, refused); },
        QStringLiteral("The installation was not started, and the system upgrade that followed the package "
                       "list refresh failed. Run Update System before installing anything else."));
}

AlpmConfig HelperService::alpmConfig() const
{
    QFile file(m_config.pacmanConf);
    AlpmConfig config = parseAlpmConfig(file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString());
    if (!m_config.dbPath.isEmpty())
    {
        config.dbPath = m_config.dbPath;
    }
    return config;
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

void HelperService::sendProgressSignal(const OperationProgress& progress)
{
    QDBusMessage signal = QDBusMessage::createTargetedSignal(m_operation->owner,
                                                             QString::fromLatin1(HelperDBus::objectPath),
                                                             QString::fromLatin1(HelperDBus::interfaceName),
                                                             QStringLiteral("OperationProgress"));
    signal << m_operation->id << OperationProgressText::phaseName(progress.phase) << progress.percent
           << progress.current << progress.total << progress.item;
    m_bus.send(signal);
}

void HelperService::finishOperation(bool success, const QString& message)
{
    const QString text = !message.isEmpty() ? message : success ? QString() : m_operation->output.tail();
    spdlog::info("operation {} finished after {} ms: {}",
                 m_operation->id.toStdString(),
                 m_operation->elapsed.elapsed(),
                 success ? "success" : "failure");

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
    if (m_operation->terminalNotifier)
    {
        // Before the terminal is closed with the operation.
        m_operation->terminalNotifier->setEnabled(false);
        m_operation->terminalNotifier->deleteLater();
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
