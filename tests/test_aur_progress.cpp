#include "../src/core/aur_progress.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

OperationProgress helperReport(OperationProgress::Phase phase, int percent, const QString& item = QString())
{
    OperationProgress progress;
    progress.phase = phase;
    progress.percent = percent;
    progress.item = item;
    if (!item.isEmpty())
    {
        progress.current = 1;
        progress.total = 1;
    }
    return progress;
}

}  // namespace

TEST_CASE("AurProgress: makepkg stage lines", "[aur_progress]")
{
    CHECK(AurProgress::makepkgStage("==> Starting build()...") == "Starting build()...");
    CHECK(AurProgress::makepkgStage("  ==> Making package: yay 12.0-1 (Thu 10 Dec 2026)")
          == "Making package: yay 12.0-1 (Thu 10 Dec 2026)");
    CHECK(AurProgress::makepkgStage("\x1b[1m\x1b[32m==>\x1b[m\x1b[1m Extracting sources...\x1b[m")
          == "Extracting sources...");
    CHECK(AurProgress::makepkgStage("  -> Extracting yay-12.0.tar.gz with bsdtar").isEmpty());
    CHECK(AurProgress::makepkgStage("==> WARNING: Using existing $srcdir/ tree").isEmpty());
    CHECK(AurProgress::makepkgStage("==> ERROR: A failure occurred in build().").isEmpty());
    CHECK(AurProgress::makepkgStage("gcc -O2 -c main.c").isEmpty());
}

TEST_CASE("AurProgress: a single-package install goes through weighted phases", "[aur_progress]")
{
    using Phase = OperationProgress::Phase;
    AurProgress progress;
    progress.startInstall();
    progress.resolving({ "yay" });
    CHECK(progress.state() == AurProgress::State { "Resolving the dependencies of yay", -1 });
    progress.fetching("yay");
    CHECK(progress.state() == AurProgress::State { "Fetching yay from the AUR", -1 });

    progress.planned(true, { "yay" });
    progress.reviewing(0);
    // Resolve 1 of 1 + 2 + 6 + 1 = 10 weights done.
    CHECK(progress.state() == AurProgress::State { "Waiting for you to review the PKGBUILD of yay", 10 });

    progress.installingRepoDependencies();
    CHECK(progress.state() == AurProgress::State { "Installing dependencies from the repositories", 10 });
    progress.helperProgress(helperReport(Phase::Downloading, 50));
    CHECK(progress.state().value == 20);
    CHECK(progress.state().text == "Installing dependencies from the repositories: Downloading packages");
    progress.helperProgress(helperReport(Phase::RunningHooks, 100));
    CHECK(progress.state().value == 30);

    // makepkg: indeterminate, with its stage as the detail. No "step" for one package.
    progress.building(0);
    CHECK(progress.state() == AurProgress::State { "Building yay", -1 });
    progress.buildOutput("==> Starting build()...");
    CHECK(progress.state() == AurProgress::State { "Building yay: Starting build()...", -1 });
    progress.buildOutput("go build -o yay");
    CHECK(progress.state().text == "Building yay: Starting build()...");

    progress.installingBuilt(0);
    CHECK(progress.state() == AurProgress::State { "Installing yay", 90 });
    progress.helperProgress(helperReport(Phase::Installing, 60, "yay"));
    CHECK(progress.state().value == 96);
    CHECK(progress.state().text.startsWith("Installing yay: "));
    // Never 100 before the operation has finished.
    progress.helperProgress(helperReport(Phase::RunningHooks, 100));
    CHECK(progress.state().value == 99);
}

TEST_CASE("AurProgress: multi-package installs say step i of n and only move forward", "[aur_progress]")
{
    using Phase = OperationProgress::Phase;
    AurProgress progress;
    progress.startInstall();
    progress.resolving({ "app" });
    progress.planned(false, { "lib", "app" });
    // Resolve 1, then (6 + 1) per base: total 15.
    progress.reviewing(1);
    CHECK(progress.state() == AurProgress::State { "Waiting for you to review the PKGBUILD of app (step 2 of 2)", 6 });

    progress.building(0);
    CHECK(progress.state().text == "Building lib (step 1 of 2)");
    progress.installingBuilt(0);
    CHECK(progress.state().value == 100 * 7 / 15);
    progress.helperProgress(helperReport(Phase::Installing, 100));
    CHECK(progress.state().value == 100 * 8 / 15);

    progress.building(1);
    CHECK(progress.state() == AurProgress::State { "Building app (step 2 of 2)", -1 });
    progress.installingBuilt(1);
    CHECK(progress.state().text == "Installing app (step 2 of 2)");
    CHECK(progress.state().value == 100 * 14 / 15);

    // A helper report lower than before (a new operation's) does not move it back.
    progress.helperProgress(helperReport(Phase::Downloading, 0));
    CHECK(progress.state().value == 100 * 14 / 15);
}

TEST_CASE("AurProgress: upgradeAll gives pacman -Syu the first half", "[aur_progress]")
{
    using Phase = OperationProgress::Phase;
    AurProgress progress;
    progress.startUpgrade();
    progress.upgradingRepositories();
    CHECK(progress.state() == AurProgress::State { "Upgrading the repository packages", 0 });
    progress.helperProgress(helperReport(Phase::Downloading, 40));
    CHECK(progress.state() == AurProgress::State { "Upgrading the repository packages: Downloading packages", 20 });

    progress.checkingUpdates();
    CHECK(progress.state() == AurProgress::State { "Checking the AUR for updates", AurProgress::RepoUpgradeShare });
    progress.resolving({ "yay" });
    CHECK(progress.state().value == -1);

    progress.planned(false, { "yay" });
    progress.building(0);
    progress.installingBuilt(0);
    // 50 + 50 * (1 + 6) / 8.
    CHECK(progress.state().value == 50 + 50 * 7 / 8);
}

TEST_CASE("AurProgress: helper reports outside helper steps are ignored", "[aur_progress]")
{
    AurProgress progress;
    progress.startInstall();
    progress.resolving({ "yay" });
    progress.helperProgress(helperReport(OperationProgress::Phase::Downloading, 50));
    CHECK(progress.state() == AurProgress::State { "Resolving the dependencies of yay", -1 });

    progress.startInstall();
    CHECK(progress.state() == AurProgress::State { });
}
