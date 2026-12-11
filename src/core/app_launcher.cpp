#include "app_launcher.h"

#include <QFileInfo>

namespace AppLauncher
{

std::optional<LaunchCommand> commandFor(const QString& desktopFile, const ExecutableLookup& findExecutable)
{
    if (desktopFile.isEmpty())
    {
        return std::nullopt;
    }

    // gtk-launch takes the .desktop file's name and looks it up in the XDG
    // application directories; the others take the path.
    const QString fileName = QFileInfo(desktopFile).fileName();
    const LaunchCommand candidates[] = {
        { QStringLiteral("gtk-launch"), { fileName } },
        { QStringLiteral("gio"), { QStringLiteral("launch"), desktopFile } },
        { QStringLiteral("dex"), { desktopFile } },
        { QStringLiteral("exo-open"), { desktopFile } },
    };

    for (const LaunchCommand& candidate : candidates)
    {
        const QString path = findExecutable(candidate.program);
        if (!path.isEmpty())
        {
            return LaunchCommand { path, candidate.arguments };
        }
    }
    return std::nullopt;
}

QStringList launcherNames()
{
    return { QStringLiteral("gtk-launch"), QStringLiteral("gio"), QStringLiteral("dex"), QStringLiteral("exo-open") };
}

}  // namespace AppLauncher
