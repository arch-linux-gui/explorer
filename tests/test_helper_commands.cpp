#include "../src/daemon/helper_commands.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("HelperCommands builds pacman argv with -- before targets", "[helper_commands]")
{
    REQUIRE(HelperCommands::install({ "firefox" }, false)
            == QStringList { "-S", "--noconfirm", "--needed", "--", "firefox" });
    REQUIRE(HelperCommands::install({ "a", "b" }, true)
            == QStringList { "-S", "--noconfirm", "--needed", "--asdeps", "--", "a", "b" });
    REQUIRE(HelperCommands::remove({ "vlc" }, false) == QStringList { "-Rs", "--noconfirm", "--", "vlc" });
    REQUIRE(HelperCommands::remove({ "vlc" }, true) == QStringList { "-Rdd", "--noconfirm", "--", "vlc" });
    REQUIRE(HelperCommands::upgrade() == QStringList { "-Syu", "--noconfirm" });
    REQUIRE(HelperCommands::upgradeAndInstall({ "firefox" })
            == QStringList { "-Syu", "--noconfirm", "--needed", "--", "firefox" });
    REQUIRE(HelperCommands::markAsDependencies({ "a", "b" }) == QStringList { "-D", "--asdeps", "--", "a", "b" });
    REQUIRE(HelperCommands::installFiles({ "/s/package-1.pkg.tar" }, true)
            == QStringList { "-U", "--noconfirm", "--asdeps", "--", "/s/package-1.pkg.tar" });
    REQUIRE(HelperCommands::syncDatabases() == QStringList { "-Sy", "--noconfirm" });
    REQUIRE(HelperCommands::finishUpgrade() == QStringList { "-Su", "--noconfirm" });
    // --ask=4: ALPM_QUESTION_CONFLICT_PKG only.
    REQUIRE(HelperCommands::installRemovingConflicts({ "a", "b" }, false)
            == QStringList { "-S", "--noconfirm", "--needed", "--ask=4", "--", "a", "b" });
    REQUIRE(HelperCommands::installRemovingConflicts({ "a" }, true)
            == QStringList { "-Su", "--noconfirm", "--needed", "--ask=4", "--", "a" });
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

TEST_CASE("HelperCommands accepts only the allow-listed repositories", "[helper_commands]")
{
    REQUIRE(HelperCommands::isConfigurableRepository("multilib"));
    REQUIRE(HelperCommands::isConfigurableRepository("chaotic-aur"));
    REQUIRE(HelperCommands::isConfigurableRepository("alg-repo"));
    REQUIRE(HelperCommands::isConfigurableRepository("alg-settings"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("extra"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("alg"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("ALG-REPO"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("alg-repo]\nServer = x"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository(""));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("core"));
    REQUIRE_FALSE(HelperCommands::isConfigurableRepository("options"));
    REQUIRE(HelperCommands::defaultSectionBody("chaotic-aur")
            == QStringList { "Include = /etc/pacman.d/chaotic-mirrorlist" });
    REQUIRE(HelperCommands::defaultSectionBody("multilib") == QStringList { "Include = /etc/pacman.d/mirrorlist" });
    REQUIRE(HelperCommands::defaultSectionBody("core").isEmpty());
}

TEST_CASE("HelperCommands writes fixed ALG repository sections", "[helper_commands]")
{
    const QStringList algBody { "SigLevel = Optional TrustedOnly",
                                "Server = https://arch-linux-gui.github.io/$repo/$arch" };
    REQUIRE(HelperCommands::defaultSectionBody("alg-repo") == algBody);
    REQUIRE(HelperCommands::defaultSectionBody("alg-settings") == algBody);
}
