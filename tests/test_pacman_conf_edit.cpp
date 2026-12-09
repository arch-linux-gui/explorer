#include "../src/core/pacman_conf.h"
#include "../src/core/pacman_conf_edit.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

const QString stockConf = R"([options]
Architecture = auto

[core]
Include = /etc/pacman.d/mirrorlist

#[multilib-testing]
#Include = /etc/pacman.d/mirrorlist

#[multilib]
#Include = /etc/pacman.d/mirrorlist

# An example of a custom package repository.
#[custom]
#SigLevel = Optional TrustAll
#Server = file:///home/custompkgs
)";

const QStringList mirrorlist { "Include = /etc/pacman.d/mirrorlist" };
const QStringList chaoticInclude { "Include = /etc/pacman.d/chaotic-mirrorlist" };

}  // namespace

TEST_CASE("PacmanConfEdit enables a commented multilib section only", "[pacman_conf_edit]")
{
    const QString result = PacmanConfEdit::setRepositoryEnabled(stockConf, "multilib", true, mirrorlist);

    REQUIRE(PacmanConf::isMultilibEnabled(result));
    REQUIRE(result.contains("#[multilib-testing]\n#Include = /etc/pacman.d/mirrorlist\n"));
    REQUIRE(result.contains("\n[multilib]\nInclude = /etc/pacman.d/mirrorlist\n"));
    REQUIRE(result.contains("#[custom]\n#SigLevel = Optional TrustAll\n#Server = file:///home/custompkgs\n"));
    REQUIRE(result.endsWith('\n'));
}

TEST_CASE("PacmanConfEdit round-trips enable then disable", "[pacman_conf_edit]")
{
    const QString enabled = PacmanConfEdit::setRepositoryEnabled(stockConf, "multilib", true, mirrorlist);
    const QString disabled = PacmanConfEdit::setRepositoryEnabled(enabled, "multilib", false, mirrorlist);

    REQUIRE_FALSE(PacmanConf::isMultilibEnabled(disabled));
    REQUIRE(disabled == stockConf);
}

TEST_CASE("PacmanConfEdit leaves an enabled section unchanged", "[pacman_conf_edit]")
{
    const QString enabled = PacmanConfEdit::setRepositoryEnabled(stockConf, "multilib", true, mirrorlist);
    REQUIRE(PacmanConfEdit::setRepositoryEnabled(enabled, "multilib", true, mirrorlist) == enabled);
    REQUIRE(PacmanConfEdit::setRepositoryEnabled(stockConf, "multilib", false, mirrorlist) == stockConf);
}

TEST_CASE("PacmanConfEdit appends a missing section when enabling", "[pacman_conf_edit]")
{
    const QString noNewline = "[options]\nArchitecture = auto";
    const QString result = PacmanConfEdit::setRepositoryEnabled(noNewline, "chaotic-aur", true, chaoticInclude);

    REQUIRE(PacmanConf::isChaoticAurEnabled(result));
    REQUIRE(result == "[options]\nArchitecture = auto\n\n[chaotic-aur]\nInclude = /etc/pacman.d/chaotic-mirrorlist\n");
}

TEST_CASE("PacmanConfEdit fixes an active header with a commented body", "[pacman_conf_edit]")
{
    const QString conf = "[chaotic-aur]\n#Include = /etc/pacman.d/chaotic-mirrorlist\n\n[extra]\nInclude = x\n";
    const QString result = PacmanConfEdit::setRepositoryEnabled(conf, "chaotic-aur", true, chaoticInclude);

    REQUIRE(PacmanConf::isChaoticAurEnabled(result));
    REQUIRE(result == "[chaotic-aur]\nInclude = /etc/pacman.d/chaotic-mirrorlist\n\n[extra]\nInclude = x\n");
}

TEST_CASE("PacmanConfEdit adds an Include to a commented section without one", "[pacman_conf_edit]")
{
    const QString conf = "#[chaotic-aur]\n\n[extra]\nInclude = x\n";
    const QString result = PacmanConfEdit::setRepositoryEnabled(conf, "chaotic-aur", true, chaoticInclude);

    REQUIRE(result == "[chaotic-aur]\nInclude = /etc/pacman.d/chaotic-mirrorlist\n\n[extra]\nInclude = x\n");
}

TEST_CASE("PacmanConfEdit disable comments the whole active section up to the next header", "[pacman_conf_edit]")
{
    const QString conf = "[chaotic-aur]\nSigLevel = Required\n\nInclude = /etc/pacman.d/chaotic-mirrorlist\n# note\n"
                         "[extra]\nInclude = x\n";
    const QString result = PacmanConfEdit::setRepositoryEnabled(conf, "chaotic-aur", false, chaoticInclude);

    REQUIRE_FALSE(PacmanConf::isChaoticAurEnabled(result));
    REQUIRE(result
            == "#[chaotic-aur]\n#SigLevel = Required\n\n#Include = /etc/pacman.d/chaotic-mirrorlist\n# note\n"
               "[extra]\nInclude = x\n");
}

TEST_CASE("PacmanConfEdit appends a section with a multi-line body", "[pacman_conf_edit]")
{
    const QStringList body { "SigLevel = Optional TrustedOnly", "Server = https://example.org/$repo/$arch" };
    const QString result = PacmanConfEdit::setRepositoryEnabled(stockConf, "example", true, body);

    REQUIRE(PacmanConf::isRepositoryEnabled(result, "example"));
    REQUIRE(result
            == stockConf + "\n[example]\nSigLevel = Optional TrustedOnly\nServer = https://example.org/$repo/$arch\n");
    // Comments and the other sections are untouched.
    REQUIRE(result.startsWith(stockConf));

    // Idempotent, and disabling then enabling again restores the same text.
    REQUIRE(PacmanConfEdit::setRepositoryEnabled(result, "example", true, body) == result);
    const QString disabled = PacmanConfEdit::setRepositoryEnabled(result, "example", false, body);
    REQUIRE_FALSE(PacmanConf::isRepositoryEnabled(disabled, "example"));
    REQUIRE(disabled
            == stockConf
                + "\n#[example]\n#SigLevel = Optional TrustedOnly\n#Server = https://example.org/$repo/$arch\n");
    REQUIRE(PacmanConfEdit::setRepositoryEnabled(disabled, "example", false, body) == disabled);
    REQUIRE(PacmanConfEdit::setRepositoryEnabled(disabled, "example", true, body) == result);
}

TEST_CASE("PacmanConfEdit adds only the body directives a section is missing", "[pacman_conf_edit]")
{
    const QStringList body { "SigLevel = Optional TrustedOnly", "Server = https://example.org/$repo/$arch" };
    const QString conf = "#[example]\n#SigLevel = Never\n\n[extra]\nInclude = x\n";
    const QString result = PacmanConfEdit::setRepositoryEnabled(conf, "example", true, body);

    REQUIRE(result
            == "[example]\nServer = https://example.org/$repo/$arch\nSigLevel = Never\n\n[extra]\nInclude = x\n");
}

TEST_CASE("PacmanConfEdit::dbPath reads [options] and falls back to the default", "[pacman_conf_edit]")
{
    REQUIRE(PacmanConfEdit::dbPath(stockConf) == "/var/lib/pacman/");
    REQUIRE(PacmanConfEdit::dbPath("[options]\n#DBPath = /nope/\n") == "/var/lib/pacman/");
    REQUIRE(PacmanConfEdit::dbPath("[options]\nDBPath   = /srv/pacman/db/  \n[core]\n") == "/srv/pacman/db/");
    REQUIRE(PacmanConfEdit::dbPath("[core]\nDBPath = /wrong/\n") == "/var/lib/pacman/");
}
