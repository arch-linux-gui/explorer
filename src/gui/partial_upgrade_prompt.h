#ifndef PARTIAL_UPGRADE_PROMPT_H
#define PARTIAL_UPGRADE_PROMPT_H

#include "../core/partial_upgrade.h"

#include <QString>
#include <QStringList>

class QWidget;

enum class PartialUpgradeChoice
{
    UpgradeSystemFirst,
    Continue,
    Cancel,
};

// Warns that installing or updating packageName on its own while
// pendingUpdates (other repo packages) are not upgraded is a partial upgrade,
// and asks what to do. continueLabel names the "do it anyway" button.
[[nodiscard]] PartialUpgradeChoice askAboutPartialUpgrade(QWidget* parent,
                                                          const QString& packageName,
                                                          const QStringList& pendingUpdates,
                                                          const QString& continueLabel);

// For installing packageName while plan.upgradeFirst: says that updates are
// pending and the system is updated in the same step, with how many and how
// big. True for "Update and Install", false for Cancel. There is no
// "install anyway": that would be a partial upgrade.
[[nodiscard]] bool
askToUpdateBeforeInstall(QWidget* parent, const QString& packageName, const PartialUpgrade::RepoInstallPlan& plan);

#endif  // PARTIAL_UPGRADE_PROMPT_H
