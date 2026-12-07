#include "package_manager.h"
#include "../utils/logging.h"
#include "operation_outcome.h"
#include "package_commands.h"
#include <QFile>
#include <QStandardPaths>
#include <cerrno>
#include <csignal>

PackageManager& PackageManager::instance()
{
    static PackageManager instance;
    return instance;
}

PackageManager::PackageManager()
    : QObject(nullptr)
    , m_process(std::make_unique<QProcess>())
{

    detectHelper();

    connect(m_process.get(), &QProcess::finished, this, &PackageManager::onProcessFinished);
    // Queued: FailedToStart can be emitted from inside start(), while the
    // caller still holds m_mutex, and the GUI reacts with a modal dialog.
    connect(m_process.get(), &QProcess::errorOccurred, this, &PackageManager::onProcessError, Qt::QueuedConnection);
    connect(m_process.get(), &QProcess::readyReadStandardOutput, this, &PackageManager::onProcessOutput);
    connect(m_process.get(), &QProcess::readyReadStandardError, this, &PackageManager::onProcessOutput);
}

PackageManager::~PackageManager()
{
    if (m_process && m_process->state() != QProcess::NotRunning)
    {
        m_process->terminate();
        m_process->waitForFinished(3000);
    }
}

void PackageManager::detectHelper()
{
    // Check for yay first
    QString yayPath = QStandardPaths::findExecutable("yay");
    if (!yayPath.isEmpty())
    {
        m_helper = Helper::Yay;
        spdlog::info("Using yay as package helper");
        return;
    }

    // Check for paru - deprecate because paru doesn't allow running with pkexec
    // QString paruPath = QStandardPaths::findExecutable("paru");
    // if (!paruPath.isEmpty()) {
    //     m_helper = Helper::Paru;
    //     spdlog::info("Using paru as package helper");
    //     return;
    // }

    // Default to pacman
    m_helper = Helper::Pacman;
    spdlog::info("Using pacman as package helper");
}

QString PackageManager::getHelperName() const
{
    switch (m_helper)
    {
    case Helper::Yay:
        return "yay";
    case Helper::Pacman:
        return "pacman";
    default:
        return "pacman";
    }
}

void PackageManager::installPackage(const QString& packageName, const QString& repository)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!PackageCommands::isValidPackageName(packageName))
    {
        rejectInvalidName(packageName);
        return;
    }

    spdlog::info(
        "{}",
        (QString("Installing package: %1 from %2").arg(packageName, repository.isEmpty() ? "default" : repository))
            .toStdString());
    emit operationStarted(QString("Installing %1...").arg(packageName));

    // AUR packages go through yay (as the user); official repos and
    // chaotic-aur go straight to pacman.
    const auto command = PackageCommands::install(packageName, isAurViaHelper(repository));
    executeCommand(command.program, command.arguments);
}

void PackageManager::uninstallPackage(const QString& packageName,
                                      const QString& repository,
                                      PackageCommands::RemoveMode mode)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!PackageCommands::isValidPackageName(packageName))
    {
        rejectInvalidName(packageName);
        return;
    }

    spdlog::info("{}",
                 (QString("Uninstalling package: %1 from %2%3")
                      .arg(packageName,
                           repository.isEmpty() ? "default" : repository,
                           mode == PackageCommands::RemoveMode::Force ? " (force, skipping dependency checks)" : ""))
                     .toStdString());
    emit operationStarted(QString("Uninstalling %1...").arg(packageName));

    // Uninstall always needs root (even for AUR packages, they're in the system db once installed)
    const auto command = PackageCommands::uninstall(packageName, mode);
    executeCommand(command.program, command.arguments);
}

void PackageManager::updatePackage(const QString& packageName, const QString& repository)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!PackageCommands::isValidPackageName(packageName))
    {
        rejectInvalidName(packageName);
        return;
    }

    spdlog::info(
        "{}",
        (QString("Updating package: %1 from %2").arg(packageName, repository.isEmpty() ? "default" : repository))
            .toStdString());
    emit operationStarted(QString("Updating %1...").arg(packageName));

    // Updating one package is a reinstall of the newer version.
    const auto command = PackageCommands::install(packageName, isAurViaHelper(repository));
    executeCommand(command.program, command.arguments);
}

void PackageManager::updateAllPackages(UpgradeScope scope)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    const bool includeAur = (scope == UpgradeScope::IncludingAur) && m_helper == Helper::Yay;
    spdlog::info("Updating all packages{}", includeAur ? " (including AUR)" : "");
    emit operationStarted(includeAur ? QString("Updating all packages...") : tr("Upgrading the system..."));

    const auto command = PackageCommands::upgradeAll(includeAur);
    executeCommand(command.program, command.arguments);
}

bool PackageManager::isAurViaHelper(const QString& repository) const
{
    return repository.toLower() == "aur" && m_helper == Helper::Yay;
}

void PackageManager::rejectInvalidName(const QString& packageName)
{
    spdlog::error("{}", QString("Refusing invalid package name: %1").arg(packageName).toStdString());
    emit operationError(QString("Invalid package name: %1").arg(packageName));
}

void PackageManager::executeCommand(const QString& command, const QStringList& args)
{
    if (m_process->state() != QProcess::NotRunning)
    {
        spdlog::warn("Another operation is already running");
        emit operationError("Another operation is already in progress");
        return;
    }

    // Merge stdout and stderr so we capture all output
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_outputTail.clear();
    m_cancelRequested = false;
    m_runningUnderPkexec = (command == QLatin1String("pkexec"));

    spdlog::debug("{}", (QString("Executing: %1 %2").arg(command, args.join(" "))).toStdString());

    // Emit the actual command being executed to the UI for visibility
    QString fullCommand = command + " " + args.join(" ");
    emit operationOutput(QString(">> Executing: %1\n").arg(fullCommand));

    // A program that cannot be started (e.g. yay or pkexec not installed)
    // is reported through errorOccurred(FailedToStart) -> onProcessError().
    m_process->start(command, args);
}

void PackageManager::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    // Channels are merged, so anything still buffered is in stdout.
    onProcessOutput();

    const OperationExit exit { .ranUnderPkexec = m_runningUnderPkexec,
                               .normalExit = exitStatus == QProcess::NormalExit,
                               .exitCode = exitCode,
                               .cancelRequested = m_cancelRequested };
    const OperationOutcome outcome = classifyOperationExit(exit);
    const QString message = operationOutcomeMessage(outcome, exit, m_outputTail.text());
    m_cancelRequested = false;

    if (outcome == OperationOutcome::Succeeded)
    {
        spdlog::info("Operation completed successfully");
    }
    else
    {
        spdlog::error("{}",
                      QString("Operation failed (exit status %1, exit code %2): %3")
                          .arg(exitStatus == QProcess::NormalExit ? "normal" : "crash")
                          .arg(exitCode)
                          .arg(m_outputTail.text())
                          .toStdString());
    }
    emit operationCompleted(outcome == OperationOutcome::Succeeded, message);
}

void PackageManager::onProcessError(QProcess::ProcessError error)
{
    const QString errorString = m_process->errorString();
    spdlog::error("{}", (QString("Process error: %1").arg(errorString)).toStdString());

    // Crashes also emit finished(), which reports them; only a process that
    // never started needs reporting here (finished() is not emitted then).
    if (error == QProcess::FailedToStart)
    {
        m_cancelRequested = false;
        emit operationError(tr("Could not start %1: %2. Is it installed?").arg(m_process->program(), errorString));
    }
}

void PackageManager::onProcessOutput()
{
    // Since we merged channels, only read stdout (which includes stderr)
    QString output = m_process->readAll();
    if (!output.isEmpty())
    {
        m_outputTail.append(output);
        spdlog::debug("{}", (QString("Process output: %1").arg(output.trimmed())).toStdString());
        emit operationOutput(output);
    }
}

void PackageManager::cancelRunningOperation()
{
    if (!m_process || m_process->state() == QProcess::NotRunning)
    {
        spdlog::warn("No operation is currently running");
        return;
    }
    if (m_cancelRequested)
    {
        spdlog::info("Cancellation already requested");
        return;
    }

    m_cancelRequested = true;
    emit operationOutput(tr("\n>>> Cancelling operation... <<<\n"));

    // Only ever signal our own child, never pkill by name: that would hit a
    // pacman the user runs in a terminal. operationCompleted is emitted once,
    // from onProcessFinished(), when the child actually exits.
    const qint64 pid = m_process->processId();
    if (pid <= 1)
    {
        return;
    }

    // Probe whether we may signal the child ourselves: yay runs as the user,
    // and pkexec is still signalable by us while it waits for authorization.
    // Once pkexec has exec'd pacman as root the probe fails with EPERM.
    if (!m_runningUnderPkexec || ::kill(static_cast<pid_t>(pid), 0) == 0)
    {
        spdlog::warn("Sending SIGTERM to the running operation");
        m_process->terminate();
        return;
    }
    if (errno != EPERM)
    {
        return;  // already gone; finished() follows
    }

    // pacman runs as root in our child's PID. SIGINT makes it release the
    // transaction and its lock; it is ignored during the commit phase, so a
    // running commit finishes instead of being torn apart. Never SIGKILL.
    spdlog::warn("Asking pacman (pid {}) to stop with SIGINT via pkexec", pid);
    const auto command = PackageCommands::interruptAsRoot(pid);
    auto* interrupter = new QProcess(this);
    connect(interrupter,
            &QProcess::finished,
            this,
            [this, interrupter](int exitCode, QProcess::ExitStatus exitStatus)
            {
                if (exitStatus != QProcess::NormalExit || exitCode != 0)
                {
                    // e.g. authorization dismissed (126): allow another try.
                    spdlog::warn("Interrupting the operation failed (exit code {})", exitCode);
                    m_cancelRequested = false;
                }
                interrupter->deleteLater();
            });
    connect(interrupter,
            &QProcess::errorOccurred,
            this,
            [this, interrupter](QProcess::ProcessError error)
            {
                if (error == QProcess::FailedToStart)
                {
                    m_cancelRequested = false;
                    spdlog::error(
                        "{}",
                        QString("Could not run pkexec to cancel: %1").arg(interrupter->errorString()).toStdString());
                    interrupter->deleteLater();
                }
            });
    interrupter->start(command.program, command.arguments);
}

bool PackageManager::isOperationRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}
