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

// "3 packages, 12.5 MiB download"
QString describeSize(qsizetype count, qint64 downloadSize)
{
    QString size = count == 1 ? tr("1 package") : tr("%1 packages").arg(count);
    if (downloadSize > 0)
    {
        size = QCoreApplication::translate("PartialUpgradePrompt", "%1, %2 download")
                   .arg(size, QLocale().formattedDataSize(downloadSize, 1, QLocale::DataSizeIecFormat));
    }
    return size;
}

}  // namespace

bool askToUpdateBeforeInstall(QWidget* parent, const QString& packageName, const PartialUpgrade::RepoInstallPlan& plan)
{
    const QString size = describeSize(plan.pendingUpdates.size(), plan.downloadSize);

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

bool askToUpdateSystemFor(QWidget* parent, const QString& packageName, const PartialUpgrade::SingleUpdatePlan& plan)
{
    const QString size = describeSize(plan.systemUpdates.size(), plan.downloadSize);

    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(tr("Update the System"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tr("Updating %1 requires updating the whole system (%2).").arg(packageName, size));
    box.setInformativeText(
        tr("Updates: %1\n\n\"Update System\" updates all of them, %2 included (pacman -Syu). Updating %2 on its "
           "own while other updates are pending would be a partial upgrade, which Arch Linux does not support: it "
           "can break programs or the whole system.")
            .arg(PartialUpgrade::summarizeNames(plan.systemUpdates), packageName));

    auto* updateButton = box.addButton(tr("Update System"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(updateButton);
    box.exec();
    return box.clickedButton() == updateButton;
}

QMessageBox* openUpdateBeforeAurInstall(QWidget* parent,
                                        const QStringList& aurPackages,
                                        const QStringList& repoPackages,
                                        const PartialUpgrade::RepoInstallPlan& plan,
                                        QObject* context,
                                        const std::function<void(bool)>& answered)
{
    const QString size = describeSize(plan.pendingUpdates.size(), plan.downloadSize);
    const QString aur = aurPackages.join(QStringLiteral(", "));
    const QString needed = repoPackages.size() == 1
        ? tr("1 package")
        : QCoreApplication::translate("PartialUpgradePrompt", "%1 packages").arg(repoPackages.size());

    auto* box = new QMessageBox(parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setIcon(QMessageBox::Information);
    box->setWindowTitle(tr("Updates Pending"));
    box->setTextFormat(Qt::PlainText);
    box->setText(tr("Updates are pending. Installing %1 needs %2 from the repositories, which requires updating the "
                    "system first (%3).")
                     .arg(aur, needed, size));
    box->setInformativeText(
        tr("From the repositories: %1\nPending: %2\n\n\"Update and Install\" updates the system and installs "
           "these packages in one step (pacman -Syu), then builds %3. Installing them without the updates would be a "
           "partial upgrade, which Arch Linux does not support: it can break programs or the whole system.")
            .arg(PartialUpgrade::summarizeNames(repoPackages),
                 PartialUpgrade::summarizeNames(plan.pendingUpdates),
                 aur));

    auto* updateButton = box->addButton(tr("Update and Install"), QMessageBox::AcceptRole);
    box->addButton(QMessageBox::Cancel);
    box->setDefaultButton(updateButton);
    QObject::connect(box,
                     &QMessageBox::finished,
                     context,
                     [box, updateButton, answered](int) { answered(box->clickedButton() == updateButton); });
    box->open();
    return box;
}
