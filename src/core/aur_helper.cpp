#include "aur_helper.h"
#include "../utils/logging.h"
#include "alpm_wrapper.h"
#include "aur_rpc.h"
#include <QDateTime>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>

AurHelper::AurHelper(QObject* parent)
    : QObject(parent)
    , m_networkManager(new QNetworkAccessManager(this))
{
}

AurHelper::AurHelper(QNetworkAccessManager* networkManager, QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
{
}

AurHelper::~AurHelper() = default;

void AurHelper::searchPackages(const QString& query)
{
    spdlog::debug("Searching AUR for: {}", query.toStdString());

    auto* reply = m_networkManager->get(AurRpc::makeRequest(AurRpc::searchUrl(query)));
    connect(reply, &QNetworkReply::finished, this, &AurHelper::onSearchFinished);
}

void AurHelper::onSearchFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply)
    {
        return;
    }

    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError)
    {
        spdlog::error("AUR search error: {}", reply->errorString().toStdString());
        emit error(reply->errorString());
        return;
    }

    const AurRpc::Reply parsed = AurRpc::parseReply(reply->readAll());
    if (!parsed.ok)
    {
        spdlog::error("AUR search failed: {}", parsed.error.toStdString());
        emit error(parsed.error);
        return;
    }

    spdlog::info("Found {} AUR packages", parsed.packages.size());
    emit searchCompleted(parsed.packages);
}

void AurHelper::getPackageInfo(const QString& packageName)
{
    spdlog::debug("Getting AUR package info for: {}", packageName.toStdString());

    const QList<QUrl> urls = AurRpc::infoUrls({ packageName });
    auto* reply = m_networkManager->get(AurRpc::makeRequest(urls.value(0)));
    connect(reply, &QNetworkReply::finished, this, &AurHelper::onPackageInfoFinished);
}

void AurHelper::onPackageInfoFinished()
{
    auto* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply)
    {
        return;
    }

    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError)
    {
        spdlog::error("{}", (QString("AUR package info error: %1").arg(reply->errorString())).toStdString());
        emit error(reply->errorString());
        return;
    }

    const AurRpc::Reply parsed = AurRpc::parseReply(reply->readAll());
    if (!parsed.ok)
    {
        emit error(parsed.error);
        return;
    }

    if (parsed.packages.isEmpty())
    {
        emit error(tr("Package not found in AUR"));
        return;
    }

    emit packageInfoReceived(parsed.packages.first());
}

PackageInfo AurHelper::parseAurPackage(const QJsonObject& obj)
{
    return AurRpc::parsePackage(obj);
}

quint64 AurHelper::requestInfo(const QStringList& names)
{
    return startBatch(AurRpc::infoUrls(names), { }, BatchKind::Info);
}

quint64 AurHelper::requestSearch(const QString& query)
{
    spdlog::debug("Searching AUR for: {}", query.toStdString());
    return startBatch({ AurRpc::searchUrl(query) }, { }, BatchKind::Search);
}

quint64 AurHelper::checkUpdates()
{
    return checkUpdates(AlpmWrapper::instance().getForeignPackages());
}

quint64 AurHelper::checkUpdates(const QVector<PackageInfo>& foreignPackages)
{
    QStringList names;
    names.reserve(foreignPackages.size());
    for (const auto& pkg : foreignPackages)
    {
        names.append(pkg.name);
    }
    return startBatch(AurRpc::infoUrls(names), foreignPackages, BatchKind::Updates);
}

void AurHelper::cancel(quint64 requestId)
{
    auto it = m_batches.find(requestId);
    if (it == m_batches.end())
    {
        return;
    }

    const QList<QNetworkReply*> replies = it->replies;
    m_batches.erase(it);
    for (auto* reply : replies)
    {
        reply->abort();
    }
}

quint64 AurHelper::startBatch(const QList<QUrl>& urls, const QVector<PackageInfo>& installed, BatchKind kind)
{
    const quint64 id = m_nextRequestId++;
    Batch& batch = m_batches[id];
    batch.installed = installed;
    batch.kind = kind;

    spdlog::debug("AUR request {} in {} parts", id, urls.size());

    for (const auto& url : urls)
    {
        auto* reply = m_networkManager->get(AurRpc::makeRequest(url));
        batch.replies.append(reply);
        connect(reply, &QNetworkReply::finished, this, [this, id, reply]() { onBatchReplyFinished(id, reply); });
    }

    if (urls.isEmpty())
    {
        // Nothing to ask; still answer asynchronously like a real request.
        QMetaObject::invokeMethod(this, [this, id]() { finishBatch(id); }, Qt::QueuedConnection);
    }

    return id;
}

void AurHelper::onBatchReplyFinished(quint64 requestId, QNetworkReply* reply)
{
    reply->deleteLater();

    auto it = m_batches.find(requestId);
    if (it == m_batches.end())
    {
        return;  // cancelled, or an earlier part already failed
    }
    it->replies.removeOne(reply);

    QString failure;
    if (reply->error() != QNetworkReply::NoError)
    {
        failure = reply->errorString();
    }
    else
    {
        AurRpc::Reply parsed = AurRpc::parseReply(reply->readAll());
        if (parsed.ok)
        {
            it->packages.append(std::move(parsed.packages));
        }
        else
        {
            failure = parsed.error;
        }
    }

    if (!failure.isEmpty())
    {
        const BatchKind kind = it->kind;
        cancel(requestId);
        spdlog::error("AUR request failed: {}", failure.toStdString());
        switch (kind)
        {
        case BatchKind::Info:
            emit infoFailed(requestId, failure);
            break;
        case BatchKind::Updates:
            emit updatesCheckFailed(requestId, failure);
            break;
        case BatchKind::Search:
            emit searchFailed(requestId, failure);
            break;
        }
        return;
    }

    if (it->replies.isEmpty())
    {
        finishBatch(requestId);
    }
}

void AurHelper::finishBatch(quint64 requestId)
{
    auto it = m_batches.find(requestId);
    if (it == m_batches.end())
    {
        return;
    }

    const Batch batch = std::move(*it);
    m_batches.erase(it);

    switch (batch.kind)
    {
    case BatchKind::Info:
        emit infoReceived(requestId, batch.packages);
        break;
    case BatchKind::Updates:
        emit updatesChecked(requestId, AurRpc::findUpdates(batch.installed, batch.packages));
        break;
    case BatchKind::Search:
        spdlog::info("Found {} AUR packages", batch.packages.size());
        emit searchReceived(requestId, batch.packages);
        break;
    }
}

QVector<UpdateInfo> AurHelper::checkAurUpdates(std::stop_token stopToken)
{
    QVector<UpdateInfo> updates;
    QEventLoop loop;
    quint64 id = 0;

    connect(this,
            &AurHelper::updatesChecked,
            &loop,
            [&](quint64 requestId, const QVector<UpdateInfo>& result)
            {
                if (requestId == id)
                {
                    updates = result;
                    loop.quit();
                }
            });
    connect(this,
            &AurHelper::updatesCheckFailed,
            &loop,
            [&](quint64 requestId, const QString&)
            {
                if (requestId == id)
                {
                    loop.quit();
                }
            });

    id = checkUpdates();

    // Interrupts the request that's in flight, so cancellation is prompt even
    // if the AUR RPC is slow or unreachable. request_stop() may come from
    // another thread, hence the queued quit.
    std::stop_callback stopCallback(
        stopToken, [&loop]() { QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection); });

    loop.exec();

    if (stopToken.stop_requested())
    {
        cancel(id);
        spdlog::info("AUR update check cancelled");
        return { };
    }

    return updates;
}
