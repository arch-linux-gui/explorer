#include "../src/core/package_commands.h"

#include <catch2/catch_test_macros.hpp>

using PackageCommands::isValidPackageName;

TEST_CASE("PackageCommands::isValidPackageName accepts real package names", "[package_commands]")
{
    for (const char* name : { "firefox",
                              "linux-zen",
                              "lib32-mesa",
                              "gtk2+",
                              "python-pyqt6",
                              "ttf-ms-fonts",
                              "lib32-libc++",
                              "r8168-dkms",
                              "visual-studio-code-bin",
                              "nvidia-470xx-utils",
                              "@kde",
                              "_test",
                              "chaotic-keyring",
                              "qt6-base" })
    {
        INFO(name);
        CHECK(isValidPackageName(QString::fromUtf8(name)));
    }
}

TEST_CASE("PackageCommands::isValidPackageName rejects option and shell injection", "[package_commands]")
{
    for (const char* name : { "",
                              "-Syu",
                              "--config=/tmp/evil.conf",
                              "--overwrite=*",
                              ".hidden",
                              "foo bar",
                              "foo;reboot",
                              "foo$(id)",
                              "foo`id`",
                              "foo|sh",
                              "foo&&id",
                              "foo\nbar",
                              "../etc/passwd",
                              "foo/bar",
                              "foo'bar",
                              "foo\"bar",
                              "foo>out" })
    {
        INFO(name);
        CHECK_FALSE(isValidPackageName(QString::fromUtf8(name)));
    }
}

TEST_CASE("PackageCommands yay commands never go through a shell", "[package_commands]")
{
    for (const auto& command : { PackageCommands::yayInstall("yay-bin"), PackageCommands::yayUpgradeAll() })
    {
        INFO(command.program.toStdString());
        CHECK(command.program == "yay");
        CHECK_FALSE(command.arguments.contains("-c"));
    }
}

TEST_CASE("PackageCommands yayInstall puts the target after an end-of-options marker", "[package_commands]")
{
    const auto command = PackageCommands::yayInstall("yay-bin");
    REQUIRE(command.arguments.size() >= 3);
    CHECK(command.arguments.first() == "-S");
    CHECK(command.arguments.at(command.arguments.size() - 2) == "--");
    CHECK(command.arguments.last() == "yay-bin");
}

TEST_CASE("PackageCommands AUR operations run yay as the user", "[package_commands]")
{
    // makepkg refuses to run as root, so yay must not be started elevated;
    // it elevates only its own pacman calls via --sudo pkexec.
    for (const auto& command : { PackageCommands::yayInstall("yay-bin"), PackageCommands::yayUpgradeAll() })
    {
        CHECK(command.program == "yay");
        const int sudoIndex = command.arguments.indexOf("--sudo");
        REQUIRE(sudoIndex >= 0);
        CHECK(command.arguments.value(sudoIndex + 1) == "pkexec");
        CHECK(command.arguments.contains("--noconfirm"));
    }
    CHECK(PackageCommands::yayUpgradeAll().arguments.first() == "-Syu");
}
