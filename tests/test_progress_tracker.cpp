#include "../src/core/progress_tracker.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

OperationProgress report(OperationProgress::Phase phase, int percent)
{
    OperationProgress progress;
    progress.phase = phase;
    progress.percent = percent;
    return progress;
}

}  // namespace

TEST_CASE("ProgressTracker starts indeterminate with the operation's text", "[progress_tracker]")
{
    ProgressTracker tracker;
    tracker.start("Installing firefox...");
    REQUIRE(tracker.state() == ProgressTracker::State { "Installing firefox...", -1 });
    // Plain pacman output changes nothing.
    REQUIRE_FALSE(tracker.onOutput("(5/5) checking package integrity 100%\n"));
    REQUIRE(tracker.state().value == -1);
}

TEST_CASE("ProgressTracker shows the helper's reports and only moves forward", "[progress_tracker]")
{
    using Phase = OperationProgress::Phase;
    ProgressTracker tracker;
    tracker.start("Installing firefox...");

    // Synchronizing: total unknown, stays indeterminate.
    REQUIRE(tracker.onProgress(report(Phase::Synchronizing, -1)));
    REQUIRE(tracker.state().value == -1);
    REQUIRE(tracker.state().text == "Synchronizing package databases");

    REQUIRE(tracker.onProgress(report(Phase::Downloading, 40)));
    REQUIRE(tracker.state() == ProgressTracker::State { "Downloading packages", 40 });
    // An older report, or one without a percentage, never moves it back.
    REQUIRE(tracker.onProgress(report(Phase::CheckingKeys, 30)));
    REQUIRE(tracker.state() == ProgressTracker::State { "Checking keys...", 40 });
    REQUIRE(tracker.onProgress(report(Phase::CheckingIntegrity, -1)));
    REQUIRE(tracker.state().value == 40);
    // The same report again is no change.
    REQUIRE_FALSE(tracker.onProgress(report(Phase::CheckingIntegrity, -1)));
    // 100% is for a finished operation.
    REQUIRE(tracker.onProgress(report(Phase::RunningHooks, 100)));
    REQUIRE(tracker.state().value == 99);

    tracker.start("Removing vlc...");
    REQUIRE(tracker.state().value == -1);
}

TEST_CASE("ProgressTracker shows AUR pipeline stages as they are", "[progress_tracker]")
{
    ProgressTracker tracker;
    tracker.start("Installing yay...");
    REQUIRE(tracker.onOutput(">> Building yay 12.0-1 (1 of 2)\n"));
    REQUIRE(tracker.state() == ProgressTracker::State { "Building yay 12.0-1 (1 of 2)", -1 });
    REQUIRE_FALSE(tracker.onOutput(">> Executing: pacman -S --noconfirm -- go (explorer-helper)\n"));
    REQUIRE(tracker.state().text == "Building yay 12.0-1 (1 of 2)");
}

TEST_CASE("ProgressTracker takes AUR status reports whole and then ignores stage lines", "[progress_tracker]")
{
    ProgressTracker tracker;
    tracker.start("Installing yay...");
    REQUIRE(tracker.onStatus("Installing dependencies from the repositories", 20));
    REQUIRE(tracker.state() == ProgressTracker::State { "Installing dependencies from the repositories", 20 });
    // Indeterminate while makepkg runs, then never below where it was.
    REQUIRE(tracker.onStatus("Building yay: Starting build()...", -1));
    REQUIRE(tracker.state().value == -1);
    REQUIRE(tracker.onStatus("Installing yay", 10));
    REQUIRE(tracker.state() == ProgressTracker::State { "Installing yay", 20 });
    REQUIRE(tracker.onStatus("Installing yay", 100));
    REQUIRE(tracker.state().value == 99);
    REQUIRE_FALSE(tracker.onOutput(">> Building yay 12.0-1 (1 of 2)\n"));
    REQUIRE(tracker.state().text == "Installing yay");

    // A new operation starts over and reads stage lines again.
    tracker.start("Installing paru...");
    REQUIRE(tracker.onOutput(">> Fetching paru from the AUR\n"));
    REQUIRE(tracker.onStatus("Installing paru", 5));
    REQUIRE(tracker.state().value == 5);
}
