#include "aur_helper.h"
#include "../utils/logging.h"
#include "aur_rpc.h"
#include <QDateTime>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QProcess>

AurHelper::AurHelper(QObject* parent)
    : QObject(parent)
    , m_networkManager(std::make_unique<QNetworkAccessManager>(this))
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

QVector<UpdateInfo> AurHelper::checkAurUpdates(std::stop_token stopToken)
{
    QVector<UpdateInfo> updates;

    // Get list of foreign (AUR) packages
    QProcess process;
    process.start("pacman", QStringList() << "-Qm");
    process.waitForFinished();

    if (process.exitCode() != 0)
    {
        spdlog::warn("Failed to get list of foreign packages");
        return updates;
    }

    QString output = process.readAllStandardOutput();
    QStringList lines = output.split('\n', Qt::SkipEmptyParts);

    for (const auto& line : lines)
    {
        if (stopToken.stop_requested())
        {
            spdlog::info("AUR update check cancelled");
            break;
        }

        QStringList parts = line.split(' ', Qt::SkipEmptyParts);
        if (parts.size() < 2)
        {
            continue;
        }

        QString name = parts[0];
        QString version = parts[1];

        // Query AUR for latest version
        auto* reply = m_networkManager->get(AurRpc::makeRequest(AurRpc::infoUrls({ name }).value(0)));

        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

        // Interrupts a request that's already in flight (not just the gap
        // between packages), so cancellation is prompt even if the AUR RPC
        // is slow or unreachable.
        std::stop_callback stopCallback(stopToken, [&loop]() { loop.quit(); });

        loop.exec();

        if (stopToken.stop_requested())
        {
            reply->abort();
            reply->deleteLater();
            spdlog::info("AUR update check cancelled");
            break;
        }

        if (reply->error() == QNetworkReply::NoError)
        {
            const AurRpc::Reply parsed = AurRpc::parseReply(reply->readAll());

            if (!parsed.packages.isEmpty())
            {
                QString newVersion = parsed.packages.first().version;
                if (AurRpc::isNewerVersion(newVersion, version))
                {
                    UpdateInfo update;
                    update.name = name;
                    update.oldVersion = version;
                    update.newVersion = newVersion;
                    update.repository = "AUR";
                    update.downloadSize = 0;
                    updates.push_back(std::move(update));
                }
            }
        }

        reply->deleteLater();
    }

    return updates;
}
