#include "../src/core/aur_rpc.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("AurRpc::isNewerVersion follows pacman's vercmp", "[aur_rpc]")
{
    SECTION("plain upgrades and downgrades")
    {
        REQUIRE(AurRpc::isNewerVersion("1.1-1", "1.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.1-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.0-1"));
        REQUIRE(AurRpc::isNewerVersion("1.10-1", "1.9-1"));
    }
    SECTION("pkgrel")
    {
        REQUIRE(AurRpc::isNewerVersion("1.0-2", "1.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.0-2"));
    }
    SECTION("epochs beat version numbers")
    {
        REQUIRE(AurRpc::isNewerVersion("1:1.0-1", "2.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("2.0-1", "1:1.0-1"));
        REQUIRE(AurRpc::isNewerVersion("2:0.1-1", "1:9.9-1"));
    }
    SECTION("VCS (-git) style versions")
    {
        REQUIRE(AurRpc::isNewerVersion("r1234.abcdef0-1", "r1200.1234567-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("r1200.1234567-1", "r1234.abcdef0-1"));
        REQUIRE(AurRpc::isNewerVersion("1.2.3.r10.gabc1234-1", "1.2.3.r9.gfff0000-1"));
        // The AUR often lags behind a locally rebuilt VCS package: not an update.
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.2.3.r5.g0000000-1", "1.2.3.r9.gfff0000-1"));
    }
    SECTION("alpha/pre-release segments")
    {
        REQUIRE(AurRpc::isNewerVersion("1.0-1", "1.0rc1-1"));
        REQUIRE(AurRpc::isNewerVersion("1.0rc2-1", "1.0rc1-1"));
    }
    SECTION("empty candidate is never newer")
    {
        REQUIRE_FALSE(AurRpc::isNewerVersion("", "1.0-1"));
    }
}

TEST_CASE("AurRpc::findUpdates reports only real upgrades", "[aur_rpc]")
{
    const QVector<PackageInfo> installed = {
        { "up", "1.0-1", "", "local" },    { "same", "2.0-1", "", "local" }, { "down", "3.0-1", "", "local" },
        { "epoch", "5.0-1", "", "local" }, { "gone", "1.0-1", "", "local" },
    };
    const QVector<PackageInfo> aur = {
        { "up", "1.0-2", "", "AUR" },
        { "same", "2.0-1", "", "AUR" },
        { "down", "2.9-1", "", "AUR" },
        { "epoch", "1:1.0-1", "", "AUR" },
    };

    const QVector<UpdateInfo> updates = AurRpc::findUpdates(installed, aur);

    REQUIRE(updates.size() == 2);
    REQUIRE(updates[0].name == "up");
    REQUIRE(updates[0].oldVersion == "1.0-1");
    REQUIRE(updates[0].newVersion == "1.0-2");
    REQUIRE(updates[0].repository == "AUR");
    REQUIRE(updates[1].name == "epoch");
    REQUIRE(updates[1].newVersion == "1:1.0-1");
}
