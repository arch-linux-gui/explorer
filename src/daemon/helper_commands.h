#ifndef HELPER_COMMANDS_H
#define HELPER_COMMANDS_H

#include <QString>
#include <QStringList>

// pacman argument lists for the helper's operations (the program is the
// configured pacman binary). Targets always follow "--"; callers validate
// names with validatePackageNames() first. Pure, so unit-tested.
namespace HelperCommands
{

// False (with a message in `error`) for an empty list or if any name fails
// PackageCommands::isValidPackageName.
[[nodiscard]] bool validatePackageNames(const QStringList& names, QString& error);

// -S --needed: a target that is installed and up to date is left alone
// (and not re-marked as a dependency by --asdeps).
[[nodiscard]] QStringList install(const QStringList& names, bool asDeps);
[[nodiscard]] QStringList remove(const QStringList& names, bool force);
[[nodiscard]] QStringList upgrade();
// -Syu --needed -- names: one transaction that brings the system up to date
// and installs the targets from the new databases.
[[nodiscard]] QStringList upgradeAndInstall(const QStringList& names);
// -D --asdeps -- names: the second run of UpgradeAndInstallDeps, after
// upgradeAndInstall(names) succeeded. Not --asdeps on the -Syu itself: pacman
// applies it to every package of the transaction, so each upgraded package
// would be marked as a dependency (and later be removable as an orphan).
[[nodiscard]] QStringList markAsDependencies(const QStringList& names);
[[nodiscard]] QStringList installFiles(const QStringList& files, bool asDeps);

// Repositories SetRepositoryEnabled accepts, and the lines written below the
// header when a section has to be created (or has no Include/Server line);
// empty for any other repository.
[[nodiscard]] bool isConfigurableRepository(const QString& repository);
//
// multilib and chaotic-aur include a mirrorlist (chaotic-aur's from
// ChaoticAur::sectionBody()); ALG's own [alg-repo] and
// [alg-settings] get fixed SigLevel and Server lines, the ones the ALG ISO
// profiles declare. Nothing the client sends ends up in pacman.conf except
// the (allow-listed) repository name.
[[nodiscard]] QStringList defaultSectionBody(const QString& repository);

}  // namespace HelperCommands

#endif  // HELPER_COMMANDS_H
