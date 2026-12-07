#include "package_manager.h"
#include "../utils/logging.h"
#include "package_commands.h"
#include <QFile>
#include <QStandardPaths>
#include <stop_token>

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
    connect(m_process.get(), &QProcess::errorOccurred, this, &PackageManager::onProcessError);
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

void PackageManager::uninstallPackage(const QString& packageName, const QString& repository)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!PackageCommands::isValidPackageName(packageName))
    {
        rejectInvalidName(packageName);
        return;
    }

    spdlog::info(
        "{}",
        (QString("Uninstalling package: %1 from %2").arg(packageName, repository.isEmpty() ? "default" : repository))
            .toStdString());
    emit operationStarted(QString("Uninstalling %1...").arg(packageName));

    // Uninstall always needs root (even for AUR packages, they're in the system db once installed)
    const auto command = PackageCommands::uninstall(packageName);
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

void PackageManager::updateAllPackages()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    spdlog::info("Updating all packages");
    emit operationStarted("Updating all packages...");

    const auto command = PackageCommands::upgradeAll(m_helper == Helper::Yay);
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

    spdlog::debug("{}", (QString("Executing: %1 %2").arg(command, args.join(" "))).toStdString());

    // Emit the actual command being executed to the UI for visibility
    QString fullCommand = command + " " + args.join(" ");
    emit operationOutput(QString(">> Executing: %1\n").arg(fullCommand));

    m_process->start(command, args);

    // Check if process started successfully
    if (!m_process->waitForStarted(3000))
    {
        QString error = QString("Failed to start process: %1").arg(m_process->errorString());
        spdlog::error("{}", (error).toStdString());
        emit operationError(error);
    }
}

void PackageManager::onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    // Channels are merged, so anything still buffered is in stdout.
    onProcessOutput();
    const QString error = m_outputTail.text();

    if (exitStatus == QProcess::NormalExit && exitCode == 0)
    {
        spdlog::info("Operation completed successfully");
        emit operationCompleted(true, "Operation completed successfully");
    }
    else
    {
        spdlog::error("{}", (QString("Operation failed with exit code %1").arg(exitCode)).toStdString());
        spdlog::error("{}", (QString("Error output: %1").arg(error)).toStdString());
        emit operationCompleted(false,
                                error.isEmpty() ? QString("Operation failed with exit code %1").arg(exitCode)
                                                : QString("Operation failed:\n%1").arg(error));
    }
}

void PackageManager::onProcessError(QProcess::ProcessError /*error*/)
{
    QString errorString = m_process->errorString();
    spdlog::error("{}", (QString("Process error: %1").arg(errorString)).toStdString());
    emit operationError(errorString);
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

void PackageManager::spawnKillHelper(const QStringList& pkillArgs)
{
    // Reassigning m_killHelperThread auto-requests-stop and joins whatever
    // was previously running here first (std::jthread destructor/move-assign
    // semantics), so a second cancel click interrupts an in-flight wait
    // instead of stacking up behind it.
    m_killHelperThread = std::jthread(
        [pkillArgs](std::stop_token stopToken)
        {
            QProcess killProcess;
            killProcess.start("pkexec", pkillArgs);

            // Cuts the wait short if request_stop() is called (second cancel
            // click, or PackageManager being destroyed) instead of always
            // riding out the full 2s.
            std::stop_callback stopCallback(stopToken, [&killProcess]() { killProcess.kill(); });

            killProcess.waitForFinished(2000);
        });
}

void PackageManager::cancelRunningOperation()
{
    if (!m_process || m_process->state() == QProcess::NotRunning)
    {
        spdlog::warn("No operation is currently running");
        return;
    }

    spdlog::warn("Killing running operation...");
    emit operationOutput("\n>>> Operation cancelled by user <<<\n");

    // When using pkexec, we need to kill the actual pacman/yay/paru process,
    // not just the pkexec wrapper - terminate()/kill() below only reach the
    // local wrapper. That pkexec call has to wait on a polkit prompt, which
    // is exactly the kind of blocking work that shouldn't run on the GUI
    // thread, so it runs on a std::jthread (see spawnKillHelper) instead of
    // blocking here; it runs concurrently with the waitForFinished() below
    // rather than before it.
    spawnKillHelper(QStringList() << "bash" << "-c" << "pkill -TERM pacman; pkill -TERM yay; pkill -TERM paru");

    // Also terminate the QProcess wrapper
    m_process->terminate();

    // Wait up to 3 seconds for graceful termination
    if (!m_process->waitForFinished(3000))
    {
        // Force kill if still running
        spdlog::warn("Process did not terminate gracefully, forcing kill...");
        spawnKillHelper(QStringList() << "bash" << "-c" << "pkill -KILL pacman; pkill -KILL yay; pkill -KILL paru");

        m_process->kill();
        m_process->waitForFinished(1000);
    }

    emit operationCompleted(false, "Operation cancelled by user");
    spdlog::info("Operation cancelled successfully");
}

bool PackageManager::isOperationRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}
