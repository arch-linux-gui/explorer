#include "../src/core/partial_upgrade.h"

#include <catch2/catch_test_macros.hpp>

using PartialUpgrade::otherPendingRepoUpdates;

namespace
{

QVector<UpdateInfo> sampleUpdates()
{
    return {
        UpdateInfo("glibc", "2.40-1", "2.41-1", "core"),
        UpdateInfo("firefox", "130-1", "131-1", "extra"),
        UpdateInfo("yay-bin", "12.3-1", "12.4-1", "AUR"),
        UpdateInfo("mesa", "24.1-1", "24.2-1", "extra"),
    };
}

}  // namespace

TEST_CASE("PartialUpgrade: installing a repo package with pending repo updates is flagged", "[partial_upgrade]")
{
    CHECK(otherPendingRepoUpdates("vlc", "extra", sampleUpdates()) == QStringList { "firefox", "glibc", "mesa" });
}

TEST_CASE("PartialUpgrade: the target's own pending update does not count", "[partial_upgrade]")
{
    CHECK(otherPendingRepoUpdates("firefox", "extra", sampleUpdates()) == QStringList { "glibc", "mesa" });
    CHECK(otherPendingRepoUpdates("firefox", "extra", { UpdateInfo("firefox", "1", "2", "extra") }).isEmpty());
}

TEST_CASE("PartialUpgrade: pending AUR updates alone do not make a partial upgrade", "[partial_upgrade]")
{
    const QVector<UpdateInfo> onlyAur = { UpdateInfo("yay-bin", "1", "2", "AUR"), UpdateInfo("foo", "1", "2", "aur") };
    CHECK(otherPendingRepoUpdates("vlc", "extra", onlyAur).isEmpty());
}

TEST_CASE("PartialUpgrade: AUR targets are not guarded", "[partial_upgrade]")
{
    CHECK(otherPendingRepoUpdates("yay-bin", "AUR", sampleUpdates()).isEmpty());
    CHECK(otherPendingRepoUpdates("yay-bin", "aur", sampleUpdates()).isEmpty());
}

TEST_CASE("PartialUpgrade: an unknown (empty) repository counts as a repo package", "[partial_upgrade]")
{
    CHECK(PartialUpgrade::isRepoPackage(""));
    CHECK(PartialUpgrade::isRepoPackage("chaotic-aur"));
    CHECK_FALSE(PartialUpgrade::isRepoPackage("AUR"));
    CHECK(otherPendingRepoUpdates("vlc", "", sampleUpdates()).size() == 3);
}

TEST_CASE("PartialUpgrade: nothing pending means no warning", "[partial_upgrade]")
{
    CHECK(otherPendingRepoUpdates("vlc", "extra", { }).isEmpty());
}

TEST_CASE("PartialUpgrade: summarizeNames shortens long lists", "[partial_upgrade]")
{
    CHECK(PartialUpgrade::summarizeNames({ "a", "b" }) == "a, b");
    CHECK(PartialUpgrade::summarizeNames({ "a", "b", "c", "d" }, 2) == "a, b and 2 more");
}

TEST_CASE("PartialUpgrade: installing with nothing pending is a plain install", "[partial_upgrade]")
{
    const auto plan = PartialUpgrade::planRepoInstall("vlc", "extra", { });
    CHECK_FALSE(plan.upgradeFirst);
    CHECK(plan.pendingUpdates.isEmpty());
    CHECK(plan.downloadSize == 0);

    // Only AUR updates pending: pacman's databases and packages agree.
    const QVector<UpdateInfo> onlyAur = { UpdateInfo("yay-bin", "1", "2", "AUR", 5000) };
    CHECK_FALSE(PartialUpgrade::planRepoInstall("vlc", "extra", onlyAur).upgradeFirst);
}

TEST_CASE("PartialUpgrade: installing while repo updates are pending upgrades in the same transaction",
          "[partial_upgrade]")
{
    const QVector<UpdateInfo> pending = {
        UpdateInfo("glibc", "2.40-1", "2.41-1", "core", 10 * 1024 * 1024),
        UpdateInfo("firefox", "130-1", "131-1", "extra", 70 * 1024 * 1024),
        UpdateInfo("yay-bin", "12.3-1", "12.4-1", "AUR", 3 * 1024 * 1024),
        UpdateInfo("mesa", "24.1-1", "24.2-1", "extra"),
    };
    const auto plan = PartialUpgrade::planRepoInstall("vlc", "extra", pending);
    CHECK(plan.upgradeFirst);
    CHECK(plan.pendingUpdates == QStringList { "firefox", "glibc", "mesa" });
    // AUR updates are neither counted nor downloaded by pacman -Syu.
    CHECK(plan.downloadSize == 80 * 1024 * 1024);
}

TEST_CASE("PartialUpgrade: AUR installs get no upgrade-first plan", "[partial_upgrade]")
{
    CHECK_FALSE(PartialUpgrade::planRepoInstall("yay-bin", "AUR", sampleUpdates()).upgradeFirst);
}

TEST_CASE("PartialUpgrade: updating one repo package while others are pending asks for a system upgrade",
          "[partial_upgrade]")
{
    const QVector<UpdateInfo> pending = {
        UpdateInfo("glibc", "2.40-1", "2.41-1", "core", 10 * 1024 * 1024),
        UpdateInfo("firefox", "130-1", "131-1", "extra", 70 * 1024 * 1024),
        UpdateInfo("yay-bin", "12.3-1", "12.4-1", "AUR", 3 * 1024 * 1024),
    };
    const auto plan = PartialUpgrade::planSingleUpdate(pending[1], pending);
    CHECK(plan.action == PartialUpgrade::SingleUpdateAction::ConfirmSystemUpgrade);
    // Everything pacman -Syu updates, the target included; not the AUR one.
    CHECK(plan.systemUpdates == QStringList { "firefox", "glibc" });
    CHECK(plan.downloadSize == 80 * 1024 * 1024);
}

TEST_CASE("PartialUpgrade: the only pending repo update is updated by a plain system upgrade", "[partial_upgrade]")
{
    const UpdateInfo firefox("firefox", "130-1", "131-1", "extra", 1000);
    CHECK(PartialUpgrade::planSingleUpdate(firefox, { firefox })
          == PartialUpgrade::SingleUpdatePlan { PartialUpgrade::SingleUpdateAction::UpgradeSystem, { }, 0 });
    // Pending AUR updates are not part of pacman -Syu.
    const QVector<UpdateInfo> withAur = { firefox, UpdateInfo("yay-bin", "1", "2", "AUR") };
    CHECK(PartialUpgrade::planSingleUpdate(firefox, withAur).action
          == PartialUpgrade::SingleUpdateAction::UpgradeSystem);
    // A list without the target (or an empty one) is no reason to ask.
    CHECK(PartialUpgrade::planSingleUpdate(firefox, { }).action == PartialUpgrade::SingleUpdateAction::UpgradeSystem);
}

TEST_CASE("PartialUpgrade: a stale list still counts the target among the system updates", "[partial_upgrade]")
{
    const UpdateInfo firefox("firefox", "130-1", "131-1", "extra", 5);
    const auto plan = PartialUpgrade::planSingleUpdate(firefox, { UpdateInfo("glibc", "1", "2", "core", 7) });
    CHECK(plan.action == PartialUpgrade::SingleUpdateAction::ConfirmSystemUpgrade);
    CHECK(plan.systemUpdates == QStringList { "firefox", "glibc" });
    CHECK(plan.downloadSize == 12);
}

TEST_CASE("PartialUpgrade: updating an AUR package is left to the AUR backend", "[partial_upgrade]")
{
    const UpdateInfo yay("yay-bin", "12.3-1", "12.4-1", "AUR");
    CHECK(PartialUpgrade::planSingleUpdate(yay, sampleUpdates()).action
          == PartialUpgrade::SingleUpdateAction::UpdateAurPackage);
    CHECK(PartialUpgrade::planSingleUpdate(yay, sampleUpdates()).systemUpdates.isEmpty());
}

TEST_CASE("PartialUpgrade: AUR repo dependencies while updates are pending need a system upgrade", "[partial_upgrade]")
{
    const auto plan = PartialUpgrade::planAurDependencies({ "cmake", "vim" }, sampleUpdates(), false);
    CHECK(plan.upgradeFirst);
    CHECK(plan.pendingUpdates == QStringList { "firefox", "glibc", "mesa" });

    const QVector<UpdateInfo> sized
        = { UpdateInfo("glibc", "1", "2", "core", 10), UpdateInfo("yay-bin", "1", "2", "AUR", 100) };
    CHECK(PartialUpgrade::planAurDependencies({ "cmake" }, sized, false)
          == PartialUpgrade::RepoInstallPlan { true, { "glibc" }, 10 });
}

TEST_CASE("PartialUpgrade: AUR repo dependencies with nothing pending are a plain install", "[partial_upgrade]")
{
    CHECK_FALSE(PartialUpgrade::planAurDependencies({ "cmake" }, { }, false).upgradeFirst);
    // Only AUR updates pending: the sync databases match the system.
    const QVector<UpdateInfo> onlyAur = { UpdateInfo("yay-bin", "1", "2", "AUR") };
    CHECK_FALSE(PartialUpgrade::planAurDependencies({ "cmake" }, onlyAur, false).upgradeFirst);
}

TEST_CASE("PartialUpgrade: an AUR plan without repo dependencies never asks", "[partial_upgrade]")
{
    CHECK(PartialUpgrade::planAurDependencies({ }, sampleUpdates(), false) == PartialUpgrade::RepoInstallPlan { });
}

TEST_CASE("PartialUpgrade: Update All has just upgraded the system, so its AUR dependencies don't ask",
          "[partial_upgrade]")
{
    // E.g. an IgnorePkg package still listed as pending after the -Syu.
    CHECK(PartialUpgrade::planAurDependencies({ "cmake" }, sampleUpdates(), true)
          == PartialUpgrade::RepoInstallPlan { });
}

TEST_CASE("PartialUpgrade: several targets of an install request", "[partial_upgrade]")
{
    const auto plan = PartialUpgrade::planRepoInstall(QStringList { "nvidia-580xx-dkms", "firefox" }, sampleUpdates());
    CHECK(plan.upgradeFirst);
    CHECK(plan.pendingUpdates == QStringList { "glibc", "mesa" });

    // Only the targets themselves are pending: a plain install updates them.
    CHECK_FALSE(PartialUpgrade::planRepoInstall(QStringList { "firefox", "mesa" },
                                                { UpdateInfo("firefox", "1", "2", "extra"),
                                                  UpdateInfo("mesa", "1", "2", "extra"),
                                                  UpdateInfo("yay-bin", "1", "2", "AUR") })
                    .upgradeFirst);
    CHECK(PartialUpgrade::planRepoInstall(QStringList { "vim" }, { }) == PartialUpgrade::RepoInstallPlan { });
    CHECK(PartialUpgrade::planRepoInstall(QStringList { }, sampleUpdates()) == PartialUpgrade::RepoInstallPlan { });
}
