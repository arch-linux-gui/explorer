#ifndef AUR_RPC_H
#define AUR_RPC_H

#include "../utils/types.h"
#include <QString>
#include <QVector>

/**
 * @brief Pure helpers for the AUR RPC (no network, no event loop), so the
 * request building, reply parsing and version logic are unit-testable.
 */
namespace AurRpc
{

// True only if `candidate` is newer than `installed` by pacman's rules
// (alpm_pkg_vercmp: epochs, pkgrel, alphanumeric segments). Equal versions
// and downgrades are not updates.
[[nodiscard]] bool isNewerVersion(const QString& candidate, const QString& installed);

// Updates for `installed` (name + version of each foreign package) given the
// AUR's current packages. Packages missing from `aur` are skipped.
QVector<UpdateInfo> findUpdates(const QVector<PackageInfo>& installed, const QVector<PackageInfo>& aur);

}  // namespace AurRpc

#endif  // AUR_RPC_H
