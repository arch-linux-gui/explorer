#include "partial_upgrade.h"

#include <QCoreApplication>

#include <algorithm>
#include <tuple>
#include <utility>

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

namespace
{

// The repository updates among pendingUpdates, except `excluded`: sorted
// names without duplicates, and their download size.
std::pair<QStringList, qint64> repoUpdatesExcept(const QStringList& excluded, const QVector<UpdateInfo>& pendingUpdates)
{
    QStringList names;
    qint64 size = 0;
    for (const auto& update : pendingUpdates)
    {
        if (!isRepoPackage(update.repository) || excluded.contains(update.name) || names.contains(update.name))
        {
            continue;
        }
        names.append(update.name);
        size += std::max<qint64>(update.downloadSize, 0);
    }
    names.sort();
    return { names, size };
}

}  // namespace

RepoInstallPlan
planRepoInstall(const QString& targetName, const QString& targetRepository, const QVector<UpdateInfo>& pendingUpdates)
{
    RepoInstallPlan plan;
    if (!isRepoPackage(targetRepository))
    {
        return plan;
    }
    std::tie(plan.pendingUpdates, plan.downloadSize) = repoUpdatesExcept({ targetName }, pendingUpdates);
    plan.upgradeFirst = !plan.pendingUpdates.isEmpty();
    return plan;
}

RepoInstallPlan planRepoInstall(const QStringList& targets, const QVector<UpdateInfo>& pendingUpdates)
{
    RepoInstallPlan plan;
    if (targets.isEmpty())
    {
        return plan;
    }
    std::tie(plan.pendingUpdates, plan.downloadSize) = repoUpdatesExcept(targets, pendingUpdates);
    plan.upgradeFirst = !plan.pendingUpdates.isEmpty();
    return plan;
}

SingleUpdatePlan planSingleUpdate(const UpdateInfo& target, const QVector<UpdateInfo>& pendingUpdates)
{
    SingleUpdatePlan plan;
    if (!isRepoPackage(target.repository))
    {
        plan.action = SingleUpdateAction::UpdateAurPackage;
        return plan;
    }
    if (otherPendingRepoUpdates(target.name, target.repository, pendingUpdates).isEmpty())
    {
        plan.action = SingleUpdateAction::UpgradeSystem;
        return plan;
    }
    plan.action = SingleUpdateAction::ConfirmSystemUpgrade;
    // The target may be missing from a stale list; it is updated all the same.
    QVector<UpdateInfo> all = pendingUpdates;
    all.append(target);
    std::tie(plan.systemUpdates, plan.downloadSize) = repoUpdatesExcept({ }, all);
    return plan;
}

RepoInstallPlan planAurDependencies(const QStringList& repoDependencies,
                                    const QVector<UpdateInfo>& pendingUpdates,
                                    bool systemJustUpgraded)
{
    RepoInstallPlan plan;
    if (repoDependencies.isEmpty() || systemJustUpgraded)
    {
        return plan;
    }
    std::tie(plan.pendingUpdates, plan.downloadSize) = repoUpdatesExcept(repoDependencies, pendingUpdates);
    plan.upgradeFirst = !plan.pendingUpdates.isEmpty();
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
