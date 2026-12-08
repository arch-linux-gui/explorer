#include "aur_rpc.h"

#include "utils/version.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <alpm.h>

namespace AurRpc
{

namespace
{

const QString RpcBase = QStringLiteral("https://aur.archlinux.org/rpc/");

QString stringField(const QJsonObject& obj, const char* key)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isString() ? value.toString() : QString();
}

QStringList stringArray(const QJsonObject& obj, const char* key)
{
    QStringList list;
    const QJsonArray array = obj.value(QLatin1String(key)).toArray();
    for (const auto& item : array)
    {
        if (item.isString())
        {
            list.append(item.toString());
        }
    }
    return list;
}

}  // namespace

Reply parseReply(const QByteArray& json)
{
    Reply reply;

    QJsonParseError parseError { };
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
    {
        reply.error = QCoreApplication::translate("AurRpc", "Invalid response from the AUR");
        return reply;
    }

    const QJsonObject root = doc.object();
    if (root.value(QLatin1String("type")).toString() == QLatin1String("error"))
    {
        reply.error = stringField(root, "error");
        if (reply.error.isEmpty())
        {
            reply.error = QCoreApplication::translate("AurRpc", "The AUR returned an error");
        }
        return reply;
    }

    const QJsonValue results = root.value(QLatin1String("results"));
    if (!results.isArray())
    {
        reply.error = QCoreApplication::translate("AurRpc", "Invalid response from the AUR");
        return reply;
    }

    const QJsonArray array = results.toArray();
    for (const auto& item : array)
    {
        PackageInfo info = parsePackage(item.toObject());
        if (!info.name.isEmpty())
        {
            reply.packages.push_back(std::move(info));
        }
    }

    reply.ok = true;
    return reply;
}

PackageInfo parsePackage(const QJsonObject& obj)
{
    PackageInfo info;
    info.name = stringField(obj, "Name");
    info.version = stringField(obj, "Version");
    info.description = stringField(obj, "Description");
    info.repository = QStringLiteral("AUR");
    info.maintainer = stringField(obj, "Maintainer");
    info.upstreamUrl = stringField(obj, "URL");
    info.packageBase = stringField(obj, "PackageBase");

    const QJsonValue lastModified = obj.value(QLatin1String("LastModified"));
    if (lastModified.isDouble())
    {
        info.lastUpdated = QDateTime::fromSecsSinceEpoch(lastModified.toInteger());
    }

    info.dependList = stringArray(obj, "Depends");
    const QStringList makeDepends = stringArray(obj, "MakeDepends");
    for (const auto& dep : makeDepends)
    {
        info.dependList.append(dep + QStringLiteral(" (make)"));
    }

    return info;
}

QUrl searchUrl(const QString& query)
{
    QUrl url(RpcBase);
    url.setQuery(QStringLiteral("v=5&type=search&arg=") + QString::fromLatin1(QUrl::toPercentEncoding(query)));
    return url;
}

QList<QUrl> infoUrls(const QStringList& names, int maxLength)
{
    const QString prefix = RpcBase + QStringLiteral("?v=5&type=info");
    QList<QUrl> urls;
    QString current;
    QStringList seen;

    for (const auto& name : names)
    {
        if (name.isEmpty() || seen.contains(name))
        {
            continue;
        }
        seen.append(name);

        const QString arg = QStringLiteral("&arg%5B%5D=") + QString::fromLatin1(QUrl::toPercentEncoding(name));
        if (!current.isEmpty() && current.size() + arg.size() > maxLength)
        {
            urls.append(QUrl(current, QUrl::StrictMode));
            current.clear();
        }
        if (current.isEmpty())
        {
            current = prefix;
        }
        current += arg;
    }

    if (!current.isEmpty())
    {
        urls.append(QUrl(current, QUrl::StrictMode));
    }
    return urls;
}

QNetworkRequest makeRequest(const QUrl& url)
{
    QNetworkRequest request(url);
    request.setTransferTimeout(TransferTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("explorer/" APP_VERSION));
    return request;
}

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
