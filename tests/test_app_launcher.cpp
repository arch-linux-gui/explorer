#include "../src/core/app_launcher.h"

#include <catch2/catch_test_macros.hpp>

#include <QSet>

namespace
{

AppLauncher::ExecutableLookup installed(const QSet<QString>& names)
{
    return [names](const QString& name)
    { return names.contains(name) ? QStringLiteral("/usr/bin/") + name : QString(); };
}

const QString blender = QStringLiteral("/usr/share/applications/blender.desktop");

}  // namespace

TEST_CASE("AppLauncher prefers gtk-launch with the desktop file's name", "[app_launcher]")
{
    const auto command = AppLauncher::commandFor(blender, installed({ "gtk-launch", "gio", "dex", "exo-open" }));
    REQUIRE(command.has_value());
    CHECK(command->program == QStringLiteral("/usr/bin/gtk-launch"));
    CHECK(command->arguments == QStringList { QStringLiteral("blender.desktop") });
}

TEST_CASE("AppLauncher falls back to gio launch, dex, then exo-open with the path", "[app_launcher]")
{
    auto command = AppLauncher::commandFor(blender, installed({ "gio", "dex", "exo-open" }));
    REQUIRE(command.has_value());
    CHECK(command->program == QStringLiteral("/usr/bin/gio"));
    CHECK(command->arguments == QStringList { QStringLiteral("launch"), blender });

    command = AppLauncher::commandFor(blender, installed({ "dex", "exo-open" }));
    REQUIRE(command.has_value());
    CHECK(command->program == QStringLiteral("/usr/bin/dex"));
    CHECK(command->arguments == QStringList { blender });

    command = AppLauncher::commandFor(blender, installed({ "exo-open" }));
    REQUIRE(command.has_value());
    CHECK(command->program == QStringLiteral("/usr/bin/exo-open"));
    CHECK(command->arguments == QStringList { blender });
}

TEST_CASE("AppLauncher has no command without a launcher or a desktop file", "[app_launcher]")
{
    CHECK_FALSE(AppLauncher::commandFor(blender, installed({ })).has_value());
    CHECK_FALSE(AppLauncher::commandFor(QString(), installed({ "gtk-launch" })).has_value());
}

TEST_CASE("AppLauncher names every launcher it tries", "[app_launcher]")
{
    CHECK(AppLauncher::launcherNames()
          == QStringList {
              QStringLiteral("gtk-launch"), QStringLiteral("gio"), QStringLiteral("dex"), QStringLiteral("exo-open") });
}
