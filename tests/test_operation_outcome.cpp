#include "../src/core/operation_outcome.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

OperationExit pkexecExit(int code)
{
    return OperationExit { .ranUnderPkexec = true, .normalExit = true, .exitCode = code, .cancelRequested = false };
}

}  // namespace

TEST_CASE("classifyOperationExit: exit 0 is success, even after a cancel request", "[operation_outcome]")
{
    CHECK(classifyOperationExit(pkexecExit(0)) == OperationOutcome::Succeeded);

    OperationExit exit = pkexecExit(0);
    exit.cancelRequested = true;
    CHECK(classifyOperationExit(exit) == OperationOutcome::Succeeded);
    CHECK(operationOutcomeMessage(OperationOutcome::Succeeded, exit, { }).contains("too far along"));
}

TEST_CASE("classifyOperationExit: pkexec 126 and 127 are authorization failures", "[operation_outcome]")
{
    CHECK(classifyOperationExit(pkexecExit(126)) == OperationOutcome::AuthorizationDismissed);
    CHECK(classifyOperationExit(pkexecExit(127)) == OperationOutcome::NotAuthorized);
    CHECK(operationOutcomeMessage(OperationOutcome::AuthorizationDismissed, pkexecExit(126), "x")
              .startsWith("Authorization was cancelled"));
}

TEST_CASE("classifyOperationExit: 126/127 from a non-pkexec program are plain failures", "[operation_outcome]")
{
    OperationExit exit { .ranUnderPkexec = false, .normalExit = true, .exitCode = 127, .cancelRequested = false };
    CHECK(classifyOperationExit(exit) == OperationOutcome::Failed);
}

TEST_CASE("classifyOperationExit: a crash is not a success even with exit code 0", "[operation_outcome]")
{
    // QProcess reports exitCode 0 for a crashed process.
    OperationExit exit { .ranUnderPkexec = true, .normalExit = false, .exitCode = 0, .cancelRequested = false };
    CHECK(classifyOperationExit(exit) == OperationOutcome::Crashed);
}

TEST_CASE("classifyOperationExit: a cancelled operation reports cancelled", "[operation_outcome]")
{
    OperationExit exit { .ranUnderPkexec = true, .normalExit = false, .exitCode = 0, .cancelRequested = true };
    CHECK(classifyOperationExit(exit) == OperationOutcome::Cancelled);

    exit.normalExit = true;
    exit.exitCode = 1;
    CHECK(classifyOperationExit(exit) == OperationOutcome::Cancelled);
    CHECK(operationOutcomeMessage(OperationOutcome::Cancelled, exit, { }) == "Operation cancelled by user");
}

TEST_CASE("operationOutcomeMessage includes exit code and output for failures", "[operation_outcome]")
{
    const auto exit = pkexecExit(1);
    REQUIRE(classifyOperationExit(exit) == OperationOutcome::Failed);

    const QString message
        = operationOutcomeMessage(OperationOutcome::Failed, exit, "error: failed to init transaction");
    CHECK(message.contains("exit code 1"));
    CHECK(message.endsWith("error: failed to init transaction"));
    CHECK(operationOutcomeMessage(OperationOutcome::Failed, exit, "  ") == "Operation failed (exit code 1).");
}
