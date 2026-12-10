#ifndef PARTIAL_UPGRADE_PROMPT_H
#define PARTIAL_UPGRADE_PROMPT_H

#include "../core/partial_upgrade.h"

#include <QString>
#include <QStringList>

class QWidget;

// For installing packageName while plan.upgradeFirst: says that updates are
// pending and the system is updated in the same step, with how many and how
// big. True for "Update and Install", false for Cancel. There is no
// "install anyway": that would be a partial upgrade.
[[nodiscard]] bool
askToUpdateBeforeInstall(QWidget* parent, const QString& packageName, const PartialUpgrade::RepoInstallPlan& plan);

// For "Update" on packageName while plan.action is ConfirmSystemUpgrade:
// says that updating it means updating the whole system, with how many
// packages and how big. True for "Update System" (pacman -Syu), false for
// Cancel. There is no "update only this package": that would be a partial
// upgrade.
[[nodiscard]] bool
askToUpdateSystemFor(QWidget* parent, const QString& packageName, const PartialUpgrade::SingleUpdatePlan& plan);

#endif  // PARTIAL_UPGRADE_PROMPT_H
