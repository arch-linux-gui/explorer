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

[[nodiscard]] QStringList install(const QStringList& names, bool asDeps);
[[nodiscard]] QStringList remove(const QStringList& names, bool force);
[[nodiscard]] QStringList upgrade();
[[nodiscard]] QStringList installFiles(const QStringList& files, bool asDeps);
// Installs chaotic-keyring and chaotic-mirrorlist (ALG ships both in
// [alg-repo]) unless they are already present.
[[nodiscard]] QStringList installChaoticKeyring();

// Repositories SetRepositoryEnabled accepts, and the lines written below the
// header when a section has to be created (or has no Include/Server line);
// empty for any other repository.
[[nodiscard]] bool isConfigurableRepository(const QString& repository);
[[nodiscard]] QStringList defaultSectionBody(const QString& repository);

}  // namespace HelperCommands

#endif  // HELPER_COMMANDS_H
