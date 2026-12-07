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

TEST_CASE("PackageCommands never go through a shell", "[package_commands]")
{
    const QList<PackageCommands::Command> commands = {
        PackageCommands::install("firefox", false),
        PackageCommands::install("yay-bin", true),
        PackageCommands::uninstall("firefox"),
        PackageCommands::uninstall("firefox", PackageCommands::RemoveMode::Force),
        PackageCommands::upgradeAll(false),
        PackageCommands::upgradeAll(true),
        PackageCommands::interruptAsRoot(1234),
    };

    for (const auto& command : commands)
    {
        INFO(command.program.toStdString());
        CHECK(command.program != "sh");
        CHECK(command.program != "bash");
        CHECK_FALSE(command.arguments.contains("-c"));
    }
}

TEST_CASE("PackageCommands put the target after an end-of-options marker", "[package_commands]")
{
    for (const auto& command : { PackageCommands::install("firefox", false),
                                 PackageCommands::install("yay-bin", true),
                                 PackageCommands::uninstall("firefox"),
                                 PackageCommands::uninstall("firefox", PackageCommands::RemoveMode::Force) })
    {
        REQUIRE(command.arguments.size() >= 2);
        CHECK(command.arguments.at(command.arguments.size() - 2) == "--");
    }
    CHECK(PackageCommands::install("firefox", false).arguments.last() == "firefox");
}

TEST_CASE("PackageCommands repo installs use pkexec pacman", "[package_commands]")
{
    const auto command = PackageCommands::install("firefox", false);
    CHECK(command.program == "pkexec");
    CHECK(command.arguments.value(0) == "pacman");
    CHECK(command.arguments.contains("-S"));
}

TEST_CASE("PackageCommands AUR operations run yay as the user", "[package_commands]")
{
    // makepkg refuses to run as root, so yay must not be started under pkexec;
    // it elevates only its own pacman calls via --sudo pkexec.
    for (const auto& command : { PackageCommands::install("yay-bin", true), PackageCommands::upgradeAll(true) })
    {
        CHECK(command.program == "yay");
        const int sudoIndex = command.arguments.indexOf("--sudo");
        REQUIRE(sudoIndex >= 0);
        CHECK(command.arguments.value(sudoIndex + 1) == "pkexec");
        CHECK(command.arguments.contains("--noconfirm"));
    }
}

TEST_CASE("PackageCommands upgradeAll without a helper is a full pacman upgrade", "[package_commands]")
{
    const auto command = PackageCommands::upgradeAll(false);
    CHECK(command.program == "pkexec");
    CHECK(command.arguments == QStringList { "pacman", "-Syu", "--noconfirm" });
}

TEST_CASE("PackageCommands interruptAsRoot sends SIGINT to one PID", "[package_commands]")
{
    const auto command = PackageCommands::interruptAsRoot(4242);
    CHECK(command.program == "pkexec");
    CHECK(command.arguments == QStringList { "kill", "-s", "INT", "--", "4242" });
    CHECK_FALSE(command.arguments.contains("KILL"));
    CHECK_FALSE(command.arguments.contains("-9"));
}

TEST_CASE("PackageCommands uninstall keeps dependency checks by default", "[package_commands]")
{
    const auto command = PackageCommands::uninstall("firefox");
    CHECK(command.program == "pkexec");
    CHECK(command.arguments == QStringList { "pacman", "-Rs", "--noconfirm", "--", "firefox" });
    CHECK(PackageCommands::uninstall("firefox", PackageCommands::RemoveMode::Normal).arguments == command.arguments);
}

TEST_CASE("PackageCommands force uninstall skips dependency checks only when asked", "[package_commands]")
{
    const auto command = PackageCommands::uninstall("firefox", PackageCommands::RemoveMode::Force);
    CHECK(command.program == "pkexec");
    CHECK(command.arguments == QStringList { "pacman", "-Rdd", "--noconfirm", "--", "firefox" });
}
