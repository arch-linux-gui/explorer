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

// The same for several repository packages installed in one transaction
// (an install request: explorer --install). The targets themselves don't
// count as pending updates.
[[nodiscard]] RepoInstallPlan planRepoInstall(const QStringList& targets, const QVector<UpdateInfo>& pendingUpdates);

// What "Update" on one package of the Updates page does. A repository
// package is never updated on its own (pacman -S against databases newer
// than the rest of the system): pacman -Syu updates it with everything else.
enum class SingleUpdateAction
{
    // An AUR package: rebuilt by the AUR backend, without the sync
    // databases (its repository dependencies: planAurDependencies).
    UpdateAurPackage,
    // It is the only pending repository update, so pacman -Syu updates
    // exactly this package: no need to ask.
    UpgradeSystem,
    // Other repository updates are pending too: updating it means updating
    // the whole system with pacman -Syu; ask first.
    ConfirmSystemUpgrade,
};

struct SingleUpdatePlan
{
    SingleUpdateAction action = SingleUpdateAction::UpgradeSystem;
    // ConfirmSystemUpgrade: every pending repository update, the target
    // included (what pacman -Syu will update), sorted; and their download
    // size in bytes.
    QStringList systemUpdates;
    qint64 downloadSize = 0;

    friend bool operator==(const SingleUpdatePlan&, const SingleUpdatePlan&) = default;
};

[[nodiscard]] SingleUpdatePlan planSingleUpdate(const UpdateInfo& target, const QVector<UpdateInfo>& pendingUpdates);

// How the AUR pipeline installs the repository packages its plan needs
// (repoDependencies; the planner picked them from the sync databases).
// upgradeFirst: repository updates are pending, so installing them with
// pacman -S would be a partial upgrade; they are installed with a -Syu
// (the helper's UpgradeAndInstallDeps) after the user agreed. Not when
// nothing is needed from the repositories, nor when systemJustUpgraded
// (Update All: the same operation has just run pacman -Syu, so the
// databases and the system agree, even if pendingUpdates still lists
// packages that -Syu leaves alone, such as IgnorePkg ones).
[[nodiscard]] RepoInstallPlan planAurDependencies(const QStringList& repoDependencies,
                                                  const QVector<UpdateInfo>& pendingUpdates,
                                                  bool systemJustUpgraded);

// Short list for a dialog: at most maxNames names, then "and N more".
[[nodiscard]] QString summarizeNames(const QStringList& names, qsizetype maxNames = 5);

}  // namespace PartialUpgrade

#endif  // PARTIAL_UPGRADE_H
