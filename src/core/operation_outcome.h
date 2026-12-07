#ifndef OPERATION_OUTCOME_H
#define OPERATION_OUTCOME_H

#include <QString>

// How a package operation's process ended, and the message shown for it.
// Pure functions so the exit-code rules are unit tested without a process.

enum class OperationOutcome
{
    Succeeded,
    Failed,
    Crashed,
    Cancelled,
    // pkexec exit 126: the user dismissed the authentication dialog.
    AuthorizationDismissed,
    // pkexec exit 127: not authorized, no authentication agent, or an error.
    NotAuthorized,
};

struct OperationExit
{
    bool ranUnderPkexec = false;
    bool normalExit = true;
    int exitCode = 0;
    bool cancelRequested = false;
};

[[nodiscard]] OperationOutcome classifyOperationExit(const OperationExit& exit);

// A short explanation of a well-known pacman failure found in the output
// (dependency would break, database locked, ...), or an empty string.
[[nodiscard]] QString operationFailureHint(const QString& output);

// User-visible completion message. outputTail is the last lines of the
// process output; it is appended for failures, after any failure hint.
[[nodiscard]] QString
operationOutcomeMessage(OperationOutcome outcome, const OperationExit& exit, const QString& outputTail);

#endif  // OPERATION_OUTCOME_H
