#ifndef PACKAGE_COMMANDS_H
#define PACKAGE_COMMANDS_H

#include <QString>

/**
 * @brief Package name validation and operation options shared by the app
 * and explorer-helper.
 *
 * Package names come from the network (AUR RPC, search results) and end up
 * in argv lists (pacman in the helper, git and makepkg for AUR builds),
 * always after a "--" end-of-options marker. Callers reject names that fail
 * isValidPackageName() before building any command. Pure functions, so this
 * is unit-testable.
 */
namespace PackageCommands
{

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

}  // namespace PackageCommands

#endif  // PACKAGE_COMMANDS_H
