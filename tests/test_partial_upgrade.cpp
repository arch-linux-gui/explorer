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
