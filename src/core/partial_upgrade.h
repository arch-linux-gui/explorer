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

// How to install a repository package that is not installed yet.
struct RepoInstallPlan
{
    // Updates are pending, so installing from the (newer) sync databases
    // without upgrading would be a partial upgrade: the install has to be
    // pacman -Syu --needed -- target, one transaction. Otherwise a plain
    // pacman -S --needed -- target against the current databases.
    bool upgradeFirst = false;
    // The pending repository updates (other than the target), sorted.
    QStringList pendingUpdates;
    // Their download size in bytes (the packages' sizes in the sync
    // databases; files already in the cache are counted too).
    qint64 downloadSize = 0;

    friend bool operator==(const RepoInstallPlan&, const RepoInstallPlan&) = default;
};

// pendingUpdates as the update check computes them (AlpmWrapper::
// getAvailableUpdates: local sync databases against installed packages, no
// download). An AUR target gets the plain plan: this guard is for pacman.
[[nodiscard]] RepoInstallPlan
planRepoInstall(const QString& targetName, const QString& targetRepository, const QVector<UpdateInfo>& pendingUpdates);

// Short list for a dialog: at most maxNames names, then "and N more".
[[nodiscard]] QString summarizeNames(const QStringList& names, qsizetype maxNames = 5);

}  // namespace PartialUpgrade

#endif  // PARTIAL_UPGRADE_H
