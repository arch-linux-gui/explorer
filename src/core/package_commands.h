#ifndef PACKAGE_COMMANDS_H
#define PACKAGE_COMMANDS_H

#include <QString>
#include <QStringList>

/**
 * @brief Builds the argv for package operations.
 *
 * Every command is a program plus an argument list, never a shell string:
 * package names come from the network (AUR RPC, search results) and must not
 * be able to inject shell syntax or extra pacman/yay options. Targets always
 * follow a "--" end-of-options marker, and callers must reject names that
 * fail isValidPackageName() before building a command.
 *
 * AUR operations run yay as the invoking user (makepkg refuses to run as
 * root) and let yay elevate only its own pacman calls through pkexec.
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

// Install or reinstall a single package. useAurHelper selects yay (run as the
// user); otherwise `pkexec pacman -S`.
[[nodiscard]] Command install(const QString& packageName, bool useAurHelper);

enum class RemoveMode
{
    // pacman -Rs: remove the package and dependencies nothing else needs.
    // pacman refuses (and changes nothing) if other packages depend on it.
    Normal,
    // pacman -Rdd: skip dependency checks. Can break other packages; only
    // offered as an explicit, confirmed action.
    Force,
};

// Remove a package. Always pacman as root; AUR packages are in the local DB.
[[nodiscard]] Command uninstall(const QString& packageName, RemoveMode mode = RemoveMode::Normal);

// Full system upgrade, including AUR packages when useAurHelper is set.
[[nodiscard]] Command upgradeAll(bool useAurHelper);

// Ask a root-owned process (our own pkexec'd child, which pkexec replaced
// with pacman in place, keeping the PID) to stop: `pkexec kill -s INT -- pid`.
// SIGINT, never SIGKILL: pacman ignores it during the commit phase, so it
// cannot leave a half-applied transaction. pid must be > 1.
[[nodiscard]] Command interruptAsRoot(qint64 pid);

}  // namespace PackageCommands

#endif  // PACKAGE_COMMANDS_H
