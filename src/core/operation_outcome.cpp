#include "operation_outcome.h"

#include <QCoreApplication>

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
    // pkexec's own exit codes; pacman itself only exits 0 or 1.
    if (exit.ranUnderPkexec && exit.exitCode == 126)
    {
        return OperationOutcome::AuthorizationDismissed;
    }
    if (exit.ranUnderPkexec && exit.exitCode == 127)
    {
        return OperationOutcome::NotAuthorized;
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
    case OperationOutcome::AuthorizationDismissed:
        return tr("Authorization was cancelled. Nothing was changed.");
    case OperationOutcome::NotAuthorized:
        return tr("Authorization failed: you are not allowed to perform this action, or no polkit "
                  "authentication agent is running. Nothing was changed.");
    case OperationOutcome::Crashed:
        return withOutput(tr("The operation was terminated unexpectedly."), outputTail);
    case OperationOutcome::Failed:
        break;
    }
    return withOutput(tr("Operation failed (exit code %1).").arg(exit.exitCode), outputTail);
}
