#include "partial_upgrade_prompt.h"
#include "../core/partial_upgrade.h"
#include <QCoreApplication>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("PartialUpgradePrompt", text);
}

}  // namespace

PartialUpgradeChoice askAboutPartialUpgrade(QWidget* parent,
                                            const QString& packageName,
                                            const QStringList& pendingUpdates,
                                            const QString& continueLabel)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("System Upgrade Recommended"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tr("Your system has %1 pending updates. Upgrade it before changing %2?")
                    .arg(pendingUpdates.size())
                    .arg(packageName));
    box.setInformativeText(
        tr("Pending: %1\n\nInstalling or updating a single package without upgrading the rest of the system is a "
           "partial upgrade. Arch Linux does not support it, and it can break programs or the whole system.\n\n"
           "\"Upgrade System First\" runs a full upgrade (pacman -Syu) first.")
            .arg(PartialUpgrade::summarizeNames(pendingUpdates)));

    auto* upgradeButton = box.addButton(tr("Upgrade System First"), QMessageBox::AcceptRole);
    auto* continueButton = box.addButton(continueLabel, QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(upgradeButton);
    box.exec();

    if (box.clickedButton() == upgradeButton)
    {
        return PartialUpgradeChoice::UpgradeSystemFirst;
    }
    if (box.clickedButton() == continueButton)
    {
        return PartialUpgradeChoice::Continue;
    }
    return PartialUpgradeChoice::Cancel;
}

bool askToUpdateBeforeInstall(QWidget* parent, const QString& packageName, const PartialUpgrade::RepoInstallPlan& plan)
{
    const int count = int(plan.pendingUpdates.size());
    QString size = count == 1 ? tr("1 package") : tr("%1 packages").arg(count);
    if (plan.downloadSize > 0)
    {
        size = QCoreApplication::translate("PartialUpgradePrompt", "%1, %2 download")
                   .arg(size, QLocale().formattedDataSize(plan.downloadSize, 1, QLocale::DataSizeIecFormat));
    }

    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(tr("Updates Pending"));
    box.setTextFormat(Qt::PlainText);
    box.setText(
        tr("Updates are pending. Installing %1 requires updating the system first (%2).").arg(packageName, size));
    box.setInformativeText(
        tr("Pending: %1\n\n\"Update and Install\" updates the system and installs %2 in one step "
           "(pacman -Syu %2). Installing %2 without the updates would be a partial upgrade, which Arch Linux does "
           "not support: it can break programs or the whole system.")
            .arg(PartialUpgrade::summarizeNames(plan.pendingUpdates), packageName));

    auto* updateButton = box.addButton(tr("Update and Install"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(updateButton);
    box.exec();
    return box.clickedButton() == updateButton;
}
