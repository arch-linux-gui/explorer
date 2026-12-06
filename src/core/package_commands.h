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

// Remove a package. Always pacman as root; AUR packages are in the local DB.
[[nodiscard]] Command uninstall(const QString& packageName);

// Full system upgrade, including AUR packages when useAurHelper is set.
[[nodiscard]] Command upgradeAll(bool useAurHelper);

}  // namespace PackageCommands

#endif  // PACKAGE_COMMANDS_H
