#ifndef PARTIAL_UPGRADE_PROMPT_H
#define PARTIAL_UPGRADE_PROMPT_H

#include "../core/partial_upgrade.h"

#include <QString>
#include <QStringList>

#include <functional>

class QMessageBox;
class QObject;
class QWidget;

// For installing packageName while plan.upgradeFirst: says that updates are
// pending and the system is updated in the same step, with how many and how
// big. True for "Update and Install", false for Cancel. There is no
// "install anyway": that would be a partial upgrade.
[[nodiscard]] bool
askToUpdateBeforeInstall(QWidget* parent, const QString& packageName, const PartialUpgrade::RepoInstallPlan& plan);

// For an AUR install (aurPackages, the operation's targets) whose plan needs
// repoPackages while plan.upgradeFirst: "Updates are pending. Installing
// <aur> needs <n> packages from the repositories, which requires updating
// the system first (...)" with "Update and Install" and Cancel. Not modal
// in the blocking sense: the AUR pipeline waits for the answer, so the box
// is opened (it deletes itself when closed) and answered(true) is called
// for "Update and Install", answered(false) for Cancel or closing it. The
// connection uses `context`: disconnect the box from it before closing it
// to withdraw the question without an answer.
QMessageBox* openUpdateBeforeAurInstall(QWidget* parent,
                                        const QStringList& aurPackages,
                                        const QStringList& repoPackages,
                                        const PartialUpgrade::RepoInstallPlan& plan,
                                        QObject* context,
                                        const std::function<void(bool)>& answered);

// For "Update" on packageName while plan.action is ConfirmSystemUpgrade:
// says that updating it means updating the whole system, with how many
// packages and how big. True for "Update System" (pacman -Syu), false for
// Cancel. There is no "update only this package": that would be a partial
// upgrade.
[[nodiscard]] bool
askToUpdateSystemFor(QWidget* parent, const QString& packageName, const PartialUpgrade::SingleUpdatePlan& plan);

#endif  // PARTIAL_UPGRADE_PROMPT_H
