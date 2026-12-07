#include "../src/core/operation_outcome.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

OperationExit processExit(int code)
{
    return OperationExit { .normalExit = true, .exitCode = code, .cancelRequested = false };
}

}  // namespace

TEST_CASE("classifyOperationExit: exit 0 is success, even after a cancel request", "[operation_outcome]")
{
    CHECK(classifyOperationExit(processExit(0)) == OperationOutcome::Succeeded);

    OperationExit exit = processExit(0);
    exit.cancelRequested = true;
    CHECK(classifyOperationExit(exit) == OperationOutcome::Succeeded);
    CHECK(operationOutcomeMessage(OperationOutcome::Succeeded, exit, { }).contains("too far along"));
}

TEST_CASE("classifyOperationExit: 126/127 are plain failures", "[operation_outcome]")
{
    CHECK(classifyOperationExit(processExit(126)) == OperationOutcome::Failed);
    CHECK(classifyOperationExit(processExit(127)) == OperationOutcome::Failed);
}

TEST_CASE("classifyOperationExit: a crash is not a success even with exit code 0", "[operation_outcome]")
{
    // QProcess reports exitCode 0 for a crashed process.
    OperationExit exit { .normalExit = false, .exitCode = 0, .cancelRequested = false };
    CHECK(classifyOperationExit(exit) == OperationOutcome::Crashed);
}

TEST_CASE("classifyOperationExit: a cancelled operation reports cancelled", "[operation_outcome]")
{
    OperationExit exit { .normalExit = false, .exitCode = 0, .cancelRequested = true };
    CHECK(classifyOperationExit(exit) == OperationOutcome::Cancelled);

    exit.normalExit = true;
    exit.exitCode = 1;
    CHECK(classifyOperationExit(exit) == OperationOutcome::Cancelled);
    CHECK(operationOutcomeMessage(OperationOutcome::Cancelled, exit, { }) == "Operation cancelled by user");
}

TEST_CASE("operationOutcomeMessage includes exit code and output for failures", "[operation_outcome]")
{
    const auto exit = processExit(1);
    REQUIRE(classifyOperationExit(exit) == OperationOutcome::Failed);

    const QString message
        = operationOutcomeMessage(OperationOutcome::Failed, exit, "error: failed to init transaction");
    CHECK(message.contains("exit code 1"));
    CHECK(message.endsWith("error: failed to init transaction"));
    CHECK(operationOutcomeMessage(OperationOutcome::Failed, exit, "  ") == "Operation failed (exit code 1).");
}

TEST_CASE("operationFailureHint explains a remove that would break dependencies", "[operation_outcome]")
{
    const QString output = "checking dependencies...\n"
                           "error: failed to prepare transaction (could not satisfy dependencies)\n"
                           ":: removing qt6-base breaks dependency 'qt6-base' required by explorer";
    const QString hint = operationFailureHint(output);
    CHECK(hint.contains("depend on this package"));
    CHECK(hint.contains("Force remove"));

    const QString message = operationOutcomeMessage(OperationOutcome::Failed, processExit(1), output);
    CHECK(message.contains(hint));
    CHECK(message.endsWith("required by explorer"));
}

TEST_CASE("operationFailureHint recognises a locked database and missing targets", "[operation_outcome]")
{
    CHECK(operationFailureHint("error: failed to init transaction (unable to lock database)").contains("running"));
    CHECK(operationFailureHint("error: target not found: foo").contains("not found"));
    CHECK(operationFailureHint("error: failed to prepare transaction (could not satisfy dependencies)\n"
                               ":: unable to satisfy dependency 'libfoo.so=2' required by bar")
              .contains("upgrade the whole system"));
    CHECK(operationFailureHint("error: something else").isEmpty());

    // An upgrade that breaks a dependency is not a remove: no force-remove advice.
    const QString installHint
        = operationFailureHint("error: failed to prepare transaction (could not satisfy dependencies)\n"
                               ":: installing foo (2-1) breaks dependency 'foo=1' required by bar");
    CHECK_FALSE(installHint.contains("Force remove"));
    CHECK(installHint.contains("upgrade the whole system"));
}

TEST_CASE("helperOperationMessage: success, cancel and failure", "[operation_outcome]")
{
    CHECK(helperOperationMessage(true, false, { }) == "Operation completed successfully");
    CHECK(helperOperationMessage(true, true, { }).contains("too far along"));

    const QString cancelled = helperOperationMessage(false, true, "interrupted\nOperation cancelled");
    CHECK(cancelled.startsWith("Operation cancelled by user"));
    CHECK(cancelled.endsWith("Operation cancelled"));

    const QString failed = helperOperationMessage(
        false, false, "error: failed to init transaction (unable to lock database)\npacman exited with code 1");
    CHECK(failed.startsWith("Operation failed."));
    CHECK(failed.contains(operationFailureHint("unable to lock database")));
    CHECK(failed.endsWith("pacman exited with code 1"));
    CHECK(helperOperationMessage(false, false, " ") == "Operation failed.");
}
