#include "../src/daemon/helper_commands.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("HelperCommands builds pacman argv with -- before targets", "[helper_commands]")
{
    REQUIRE(HelperCommands::install({ "firefox" }, false) == QStringList { "-S", "--noconfirm", "--", "firefox" });
    REQUIRE(HelperCommands::install({ "a", "b" }, true)
            == QStringList { "-S", "--noconfirm", "--asdeps", "--", "a", "b" });
    REQUIRE(HelperCommands::remove({ "vlc" }, false) == QStringList { "-Rs", "--noconfirm", "--", "vlc" });
    REQUIRE(HelperCommands::remove({ "vlc" }, true) == QStringList { "-Rdd", "--noconfirm", "--", "vlc" });
    REQUIRE(HelperCommands::upgrade() == QStringList { "-Syu", "--noconfirm" });
    REQUIRE(HelperCommands::installFiles({ "/s/package-1.pkg.tar" }, true)
            == QStringList { "-U", "--noconfirm", "--asdeps", "--", "/s/package-1.pkg.tar" });
    REQUIRE(HelperCommands::installChaoticKeyring()
            == QStringList { "-S", "--needed", "--noconfirm", "--", "chaotic-keyring", "chaotic-mirrorlist" });
}

TEST_CASE("HelperCommands::validatePackageNames rejects options and empty input", "[helper_commands]")
{
    QString error;
    REQUIRE(HelperCommands::validatePackageNames({ "firefox", "lib32-mesa", "gtk+3", "python3.12" }, error));

    for (const QStringList& names : { QStringList { },
                                      QStringList { "--config=/tmp/evil" },
                                      QStringList { "ok", "-Rdd" },
                                      QStringList { "" },
                                      QStringList { "a b" },
                                      QStringList { ".hidden" },
                                      QStringList { "x;rm" } })
    {
        error.clear();
        REQUIRE_FALSE(HelperCommands::validatePackageNames(names, error));
        REQUIRE_FALSE(error.isEmpty());
    }
}

TEST_CASE("HelperCommands accepts only multilib and chaotic-aur", "[helper_commands]")
{
    REQUIRE(HelperCommands::isConfigurableRepository("multilib"));
    REQUIRE(HelperCommands::isConfigurableRepository("chaotic-aur"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("core"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("options"));
    REQUIRE(HelperCommands::defaultSectionBody("chaotic-aur")
            == QStringList { "Include = /etc/pacman.d/chaotic-mirrorlist" });
    REQUIRE(HelperCommands::defaultSectionBody("multilib") == QStringList { "Include = /etc/pacman.d/mirrorlist" });
    REQUIRE(HelperCommands::defaultSectionBody("core").isEmpty());
}
