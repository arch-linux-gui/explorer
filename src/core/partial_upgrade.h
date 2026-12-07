#ifndef PARTIAL_UPGRADE_H
#define PARTIAL_UPGRADE_H

#include "../utils/types.h"
#include <QString>
#include <QStringList>
#include <QVector>

// Arch does not support partial upgrades: installing or updating one repo
// package while other repo packages have pending updates can pull in a
// library newer than what the rest of the system was built against.
// Pure decision logic for the "upgrade the system first?" guardrail.
namespace PartialUpgrade
{

// True for packages that pacman installs from a sync repository, i.e. not
// AUR packages (which go through the AUR helper).
[[nodiscard]] bool isRepoPackage(const QString& repository);

// Names of the pending repo updates, other than targetName itself, that
// installing targetName on its own would leave behind. Empty means the
// single-package operation is not a partial upgrade (or the target is an AUR
// package, which this guard does not cover). Sorted, without duplicates.
[[nodiscard]] QStringList otherPendingRepoUpdates(const QString& targetName,
                                                  const QString& targetRepository,
                                                  const QVector<UpdateInfo>& pendingUpdates);

// Short list for a dialog: at most maxNames names, then "and N more".
[[nodiscard]] QString summarizeNames(const QStringList& names, qsizetype maxNames = 5);

}  // namespace PartialUpgrade

#endif  // PARTIAL_UPGRADE_H
