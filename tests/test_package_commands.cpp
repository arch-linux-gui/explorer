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
