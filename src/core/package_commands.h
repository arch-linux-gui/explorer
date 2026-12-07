#ifndef PACKAGE_COMMANDS_H
#define PACKAGE_COMMANDS_H

#include <QString>
#include <QStringList>

/**
 * @brief Package name validation and the argv of AUR helper (yay) commands.
 *
 * Repository operations go through explorer-helper (HelperClient), which
 * builds its own pacman argv. Commands here are a program plus an argument
 * list, never a shell string: package names come from the network (AUR RPC,
 * search results) and must not be able to inject shell syntax or extra
 * options. Targets always follow a "--" end-of-options marker, and callers
 * must reject names that fail isValidPackageName() before building one.
 *
 * yay runs as the invoking user (makepkg refuses to run as root) and
 * elevates only its own pacman calls, through `--sudo pkexec`. That is the
 * last pkexec use in explorer, until AUR builds move into the app.
 *
 * Pure functions: no process is started here, so this is unit-testable.
 */
namespace PackageCommands
{

struct Command
{
    QString program;
    QStringList arguments;
};

// Arch package name rules (makepkg/AUR): alphanumerics and @ . _ + -,
// not starting with '-' or '.'.
[[nodiscard]] bool isValidPackageName(const QString& name);

enum class RemoveMode
{
    // pacman -Rs: remove the package and dependencies nothing else needs.
    // pacman refuses (and changes nothing) if other packages depend on it.
    Normal,
    // pacman -Rdd: skip dependency checks. Can break other packages; only
    // offered as an explicit, confirmed action.
    Force,
};

// yay -S of a single AUR package (install, or update to the newest version).
[[nodiscard]] Command yayInstall(const QString& packageName);

// yay -Syu: full upgrade of repository and AUR packages.
[[nodiscard]] Command yayUpgradeAll();

}  // namespace PackageCommands

#endif  // PACKAGE_COMMANDS_H
