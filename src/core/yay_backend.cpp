#include "yay_backend.h"

#include "../utils/logging.h"
#include "operation_outcome.h"
#include "package_commands.h"

#include <QStandardPaths>

YayBackend::YayBackend(QObject* parent)
    : AurBackend(parent)
    , m_process(new QProcess(this))
{
    // Merge stdout and stderr so we capture all output.
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process, &QProcess::finished, this, &YayBackend::onFinished);
    // Queued: FailedToStart can be emitted from inside start(), and the GUI
    // reacts with a modal dialog.
    connect(m_process, &QProcess::errorOccurred, this, &YayBackend::onErrorOccurred, Qt::QueuedConnection);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &YayBackend::onReadyRead);
}

YayBackend::~YayBackend()
{
    // Only reached at exit; give yay a moment to stop its pacman cleanly.
    if (m_process->state() != QProcess::NotRunning)
    {
        m_process->terminate();
        m_process->waitForFinished(3000);
    }
}

bool YayBackend::isAvailable()
{
    return !QStandardPaths::findExecutable(QStringLiteral("yay")).isEmpty();
}

QString YayBackend::name() const
{
    return QStringLiteral("yay");
}

void YayBackend::install(const QString& packageName)
{
    const auto command = PackageCommands::yayInstall(packageName);
    start(command.program, command.arguments);
}

void YayBackend::upgradeAll()
{
    const auto command = PackageCommands::yayUpgradeAll();
    start(command.program, command.arguments);
}

bool YayBackend::isRunning() const
{
    return m_process->state() != QProcess::NotRunning;
}

void YayBackend::start(const QString& program, const QStringList& arguments)
{
    m_outputTail.clear();
    m_cancelRequested = false;
    spdlog::debug("{}", QString("Executing: %1 %2").arg(program, arguments.join(' ')).toStdString());
    emit output(QString(">> Executing: %1 %2\n").arg(program, arguments.join(' ')));
    m_process->start(program, arguments);
}

void YayBackend::cancel()
{
    if (!isRunning() || m_cancelRequested)
    {
        return;
    }
    // Our own child only, never pkill by name. yay forwards the signal to
    // its pacman; pacman does not abort during the commit phase.
    m_cancelRequested = true;
    spdlog::warn("Sending SIGTERM to yay");
    m_process->terminate();
}

void YayBackend::onReadyRead()
{
    const QString text = QString::fromLocal8Bit(m_process->readAllStandardOutput());
    if (!text.isEmpty())
    {
        m_outputTail.append(text);
        spdlog::debug("{}", QString("Process output: %1").arg(text.trimmed()).toStdString());
        emit output(text);
    }
}

void YayBackend::onFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    onReadyRead();

    const OperationExit exit { .normalExit = exitStatus == QProcess::NormalExit,
                               .exitCode = exitCode,
                               .cancelRequested = m_cancelRequested };
    const OperationOutcome outcome = classifyOperationExit(exit);
    const QString message = operationOutcomeMessage(outcome, exit, m_outputTail.text());
    m_cancelRequested = false;
    if (outcome != OperationOutcome::Succeeded)
    {
        spdlog::error("{}",
                      QString("yay failed (exit status %1, exit code %2): %3")
                          .arg(exitStatus == QProcess::NormalExit ? "normal" : "crash")
                          .arg(exitCode)
                          .arg(m_outputTail.text())
                          .toStdString());
    }
    emit finished(outcome == OperationOutcome::Succeeded, message);
}

void YayBackend::onErrorOccurred(QProcess::ProcessError error)
{
    // Crashes also emit finished(), which reports them; only a process that
    // never started needs reporting here (finished() is not emitted then).
    if (error == QProcess::FailedToStart)
    {
        m_cancelRequested = false;
        spdlog::error("{}", QString("Could not start yay: %1").arg(m_process->errorString()).toStdString());
        emit failedToStart(tr("Could not start yay: %1. Is it installed?").arg(m_process->errorString()));
    }
}
