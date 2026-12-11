#ifndef APP_LAUNCHER_H
#define APP_LAUNCHER_H

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// Choosing the program that starts an installed application from its .desktop
// file. The Launch button starts it with QProcess::startDetached, so the
// application never gets a pipe to Explorer as its stdout or stderr: when that
// pipe closed, the next write killed the application with SIGPIPE (Blender) or
// failed with EPIPE (Discord).
namespace AppLauncher
{

struct LaunchCommand
{
    QString program;
    QStringList arguments;
};

// Returns the full path of an executable on PATH, or an empty string.
// QStandardPaths::findExecutable in Explorer, a fake in tests.
using ExecutableLookup = std::function<QString(const QString& name)>;

// The first installed launcher for desktopFile (an absolute path to a .desktop
// file), in this order: gtk-launch (by the file's name), gio launch, dex,
// exo-open. std::nullopt when desktopFile is empty or none is installed.
[[nodiscard]] std::optional<LaunchCommand> commandFor(const QString& desktopFile,
                                                      const ExecutableLookup& findExecutable);

// The launchers commandFor tries, for the "none installed" message.
[[nodiscard]] QStringList launcherNames();

}  // namespace AppLauncher

#endif  // APP_LAUNCHER_H
