#include "partial_upgrade_prompt.h"
#include "../core/partial_upgrade.h"
#include <QCoreApplication>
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
