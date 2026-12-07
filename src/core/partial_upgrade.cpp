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
