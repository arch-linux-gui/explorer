#include "../src/core/operation_progress.h"

#include <catch2/catch_test_macros.hpp>

using Phase = OperationProgress::Phase;

TEST_CASE("OperationProgress phase names round-trip, unknown names are Other", "[operation_progress]")
{
    for (const Phase phase : { Phase::Preparing,
                               Phase::Synchronizing,
                               Phase::Downloading,
                               Phase::CheckingKeys,
                               Phase::CheckingIntegrity,
                               Phase::LoadingFiles,
                               Phase::CheckingConflicts,
                               Phase::CheckingSpace,
                               Phase::PreparingChanges,
                               Phase::Installing,
                               Phase::Upgrading,
                               Phase::Reinstalling,
                               Phase::Downgrading,
                               Phase::Removing,
                               Phase::RunningHooks })
    {
        INFO(OperationProgressText::phaseName(phase).toStdString());
        REQUIRE(OperationProgressText::phaseFromName(OperationProgressText::phaseName(phase)) == phase);
    }
    REQUIRE(OperationProgressText::phaseName(Phase::Downloading) == "download");
    REQUIRE(OperationProgressText::phaseFromName("something-newer") == Phase::Other);
}

TEST_CASE("OperationProgress describes the phase, its item and the count", "[operation_progress]")
{
    OperationProgress progress;
    progress.phase = Phase::Installing;
    progress.current = 2;
    progress.total = 5;
    progress.item = "firefox";
    REQUIRE(OperationProgressText::describe(progress) == "Installing firefox (2 of 5)");

    progress.phase = Phase::Downloading;
    progress.item.clear();
    REQUIRE(OperationProgressText::describe(progress) == "Downloading packages (2 of 5)");

    progress = OperationProgress { };
    progress.phase = Phase::CheckingIntegrity;
    REQUIRE(OperationProgressText::describe(progress) == "Checking package integrity...");
    progress.phase = Phase::Other;
    REQUIRE(OperationProgressText::describe(progress) == "Working...");
}
