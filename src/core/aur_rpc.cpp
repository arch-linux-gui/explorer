#include "aur_rpc.h"

#include <QHash>
#include <alpm.h>

namespace AurRpc
{

bool isNewerVersion(const QString& candidate, const QString& installed)
{
    if (candidate.isEmpty())
    {
        return false;
    }
    return alpm_pkg_vercmp(candidate.toUtf8().constData(), installed.toUtf8().constData()) > 0;
}

QVector<UpdateInfo> findUpdates(const QVector<PackageInfo>& installed, const QVector<PackageInfo>& aur)
{
    QHash<QString, QString> aurVersions;
    for (const auto& pkg : aur)
    {
        aurVersions.insert(pkg.name, pkg.version);
    }

    QVector<UpdateInfo> updates;
    for (const auto& pkg : installed)
    {
        const auto it = aurVersions.constFind(pkg.name);
        if (it == aurVersions.constEnd() || !isNewerVersion(*it, pkg.version))
        {
            continue;
        }

        UpdateInfo update;
        update.name = pkg.name;
        update.oldVersion = pkg.version;
        update.newVersion = *it;
        update.repository = QStringLiteral("AUR");
        updates.push_back(std::move(update));
    }
    return updates;
}

}  // namespace AurRpc
