#include "operation_outcome.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("PackageManager", text);
}

QString withOutput(const QString& message, const QString& outputTail)
{
    if (outputTail.trimmed().isEmpty())
    {
        return message;
    }
    return message + QStringLiteral("\n\n") + outputTail;
}

}  // namespace

QString operationFailureHint(const QString& output)
{
    // pacman -R: ":: removing foo breaks dependency 'foo' required by bar"
    static const QRegularExpression removeBreaksDependency(QStringLiteral("removing \\S+ breaks dependency"));
    if (removeBreaksDependency.match(output).hasMatch())
    {
        return tr("Other installed packages depend on this package (listed below), so nothing was removed. "
                  "Remove those packages first, or choose \"Force remove\" when uninstalling if you are sure.");
    }
    if (output.contains(QLatin1String("unable to lock database")))
    {
        return tr("Another package manager (pacman, an AUR helper or an update tool) is running. Wait for it to "
                  "finish and try again. If none is running, remove the stale lock in Settings.");
    }
    if (output.contains(QLatin1String("could not satisfy dependencies")))
    {
        return tr("Some dependencies could not be satisfied. The package databases may be out of date: "
                  "upgrade the whole system first, then try again.");
    }
    if (output.contains(QLatin1String("target not found")))
    {
        return tr("The package was not found in the enabled repositories. Upgrade the whole system to refresh "
                  "the package databases, then try again.");
    }
    return QString();
}

OperationOutcome classifyOperationExit(const OperationExit& exit)
{
    if (exit.normalExit && exit.exitCode == 0)
    {
        return OperationOutcome::Succeeded;
    }
    if (exit.cancelRequested)
    {
        return OperationOutcome::Cancelled;
    }
    if (!exit.normalExit)
    {
        return OperationOutcome::Crashed;
    }
    return OperationOutcome::Failed;
}

QString operationOutcomeMessage(OperationOutcome outcome, const OperationExit& exit, const QString& outputTail)
{
    switch (outcome)
    {
    case OperationOutcome::Succeeded:
        if (exit.cancelRequested)
        {
            return tr("The operation was too far along to cancel safely and completed successfully.");
        }
        return tr("Operation completed successfully");
    case OperationOutcome::Cancelled:
        return withOutput(tr("Operation cancelled by user"), outputTail);
    case OperationOutcome::Crashed:
        return withOutput(tr("The operation was terminated unexpectedly."), outputTail);
    case OperationOutcome::Failed:
        break;
    }
    QString message = tr("Operation failed (exit code %1).").arg(exit.exitCode);
    const QString hint = operationFailureHint(outputTail);
    if (!hint.isEmpty())
    {
        message += QStringLiteral("\n\n") + hint;
    }
    return withOutput(message, outputTail);
}

QString helperOperationMessage(bool success, bool cancelRequested, const QString& helperMessage)
{
    if (success)
    {
        return cancelRequested ? tr("The operation was too far along to cancel safely and completed successfully.")
                               : tr("Operation completed successfully");
    }
    if (cancelRequested)
    {
        return withOutput(tr("Operation cancelled by user"), helperMessage);
    }
    QString message = tr("Operation failed.");
    const QString hint = operationFailureHint(helperMessage);
    if (!hint.isEmpty())
    {
        message += QStringLiteral("\n\n") + hint;
    }
    return withOutput(message, helperMessage);
}
