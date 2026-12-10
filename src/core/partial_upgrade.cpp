#include "partial_upgrade.h"

#include <QCoreApplication>

namespace PartialUpgrade
{

bool isRepoPackage(const QString& repository)
{
    return repository.compare(QLatin1String("aur"), Qt::CaseInsensitive) != 0;
}

QStringList otherPendingRepoUpdates(const QString& targetName,
                                    const QString& targetRepository,
                                    const QVector<UpdateInfo>& pendingUpdates)
{
    if (!isRepoPackage(targetRepository))
    {
        return { };
    }

    QStringList names;
    for (const auto& update : pendingUpdates)
    {
        if (update.name != targetName && isRepoPackage(update.repository))
        {
            names.append(update.name);
        }
    }
    names.sort();
    names.removeDuplicates();
    return names;
}

RepoInstallPlan
planRepoInstall(const QString& targetName, const QString& targetRepository, const QVector<UpdateInfo>& pendingUpdates)
{
    RepoInstallPlan plan;
    plan.pendingUpdates = otherPendingRepoUpdates(targetName, targetRepository, pendingUpdates);
    if (plan.pendingUpdates.isEmpty())
    {
        return plan;
    }
    plan.upgradeFirst = true;
    QStringList counted;
    for (const auto& update : pendingUpdates)
    {
        if (update.downloadSize > 0 && plan.pendingUpdates.contains(update.name) && !counted.contains(update.name))
        {
            plan.downloadSize += update.downloadSize;
            counted.append(update.name);
        }
    }
    return plan;
}

QString summarizeNames(const QStringList& names, qsizetype maxNames)
{
    if (names.size() <= maxNames)
    {
        return names.join(QStringLiteral(", "));
    }
    return QCoreApplication::translate("PartialUpgrade", "%1 and %n more", nullptr, int(names.size() - maxNames))
        .arg(names.first(maxNames).join(QStringLiteral(", ")));
}

}  // namespace PartialUpgrade
