#include "../src/core/pacman_conf.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("PacmanConf::isMultilibEnabled detects an active Include line", "[pacman_conf]")
{
    const QString contents = R"(
[options]
Architecture = auto

[multilib]
Include = /etc/pacman.d/mirrorlist

[extra]
Include = /etc/pacman.d/mirrorlist
)";

    REQUIRE(PacmanConf::isMultilibEnabled(contents));
}

TEST_CASE("PacmanConf::isMultilibEnabled ignores a commented-out section", "[pacman_conf]")
{
    const QString contents = R"(
[options]
Architecture = auto

#[multilib]
#Include = /etc/pacman.d/mirrorlist
)";

    REQUIRE_FALSE(PacmanConf::isMultilibEnabled(contents));
}

TEST_CASE("PacmanConf::isMultilibEnabled is false when section header present but body commented", "[pacman_conf]")
{
    const QString contents = R"(
[multilib]
#Include = /etc/pacman.d/mirrorlist

[extra]
Include = /etc/pacman.d/mirrorlist
)";

    REQUIRE_FALSE(PacmanConf::isMultilibEnabled(contents));
}

TEST_CASE("PacmanConf::isMultilibEnabled is false when section is absent", "[pacman_conf]")
{
    const QString contents = R"(
[options]
Architecture = auto

[extra]
Include = /etc/pacman.d/mirrorlist
)";

    REQUIRE_FALSE(PacmanConf::isMultilibEnabled(contents));
}

TEST_CASE("PacmanConf::isChaoticAurEnabled detects Server directive", "[pacman_conf]")
{
    const QString contents = R"(
[options]
Architecture = auto

[chaotic-aur]
Include = /etc/pacman.d/chaotic-mirrorlist
)";

    REQUIRE(PacmanConf::isChaoticAurEnabled(contents));
}

TEST_CASE("PacmanConf::isChaoticAurEnabled detects direct Server line", "[pacman_conf]")
{
    const QString contents = R"(
[chaotic-aur]
Server = https://geo-mirror.chaotic.cx/$repo/$arch
)";

    REQUIRE(PacmanConf::isChaoticAurEnabled(contents));
}

TEST_CASE("PacmanConf::isChaoticAurEnabled is false when section is absent", "[pacman_conf]")
{
    const QString contents = R"(
[options]
Architecture = auto
)";

    REQUIRE_FALSE(PacmanConf::isChaoticAurEnabled(contents));
}

TEST_CASE("PacmanConf::isRepositoryEnabled scans only the named section", "[pacman_conf]")
{
    const QString contents = R"(
[alg-repo]
SigLevel = Optional TrustedOnly
# Server = https://example.org
#[alg-settings]
Server = https://arch-linux-gui.github.io/$repo/$arch

[alg-settings-extra]
Server = https://example.org

#[alg-settings]
#Server = https://arch-linux-gui.github.io/$repo/$arch
)";

    // A commented header does not end the active section above it.
    REQUIRE(PacmanConf::isRepositoryEnabled(contents, "alg-repo"));
    REQUIRE_FALSE(PacmanConf::isRepositoryEnabled(contents, "alg-settings"));
    REQUIRE(PacmanConf::isRepositoryEnabled(contents, "alg-settings-extra"));
    REQUIRE_FALSE(PacmanConf::isRepositoryEnabled(contents, "alg"));
}

TEST_CASE("PacmanConf::isRepositoryEnabled finds a repeated section header", "[pacman_conf]")
{
    const QString contents = "[multilib]\nSigLevel = Never\n[core]\nInclude = x\n[multilib]\nInclude = y\n";

    REQUIRE(PacmanConf::isRepositoryEnabled(contents, "multilib"));
    REQUIRE(PacmanConf::isMultilibEnabled(contents));
}
