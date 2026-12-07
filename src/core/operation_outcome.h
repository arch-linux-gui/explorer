#ifndef OPERATION_OUTCOME_H
#define OPERATION_OUTCOME_H

#include <QString>

// How a package operation ended, and the message shown for it. Pure
// functions so the rules are unit tested without a process or the helper.

enum class OperationOutcome
{
    Succeeded,
    Failed,
    Crashed,
    Cancelled,
};

// How a process explorer runs itself (the AUR helper) ended.
struct OperationExit
{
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

// User-visible completion message for an operation run by explorer-helper.
// helperMessage is the helper's OperationFinished text: on failure the last
// output lines and the reason (pacman's exit code, "Operation cancelled").
[[nodiscard]] QString helperOperationMessage(bool success, bool cancelRequested, const QString& helperMessage);

#endif  // OPERATION_OUTCOME_H
