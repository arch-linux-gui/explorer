#ifndef AUR_HELPER_H
#define AUR_HELPER_H

#include "../utils/types.h"
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QString>
#include <QVector>
#include <stop_token>

/**
 * @brief Asynchronous client for the AUR RPC (v5).
 *
 * Every request has a transfer timeout and RPC error replies are reported
 * through the error signals. Info lookups are batched: one request per
 * ~4000-character URL instead of one per package.
 *
 * Memory: the QNetworkAccessManager is a Qt child; replies are deleted with
 * deleteLater() once they finish or are aborted.
 */
class AurHelper : public QObject
{
    Q_OBJECT

public:
    explicit AurHelper(QObject* parent = nullptr);
    // Uses `networkManager` (not owned; must outlive this) instead of its own.
    // Test seam: a fake manager can answer requests with canned replies.
    AurHelper(QNetworkAccessManager* networkManager, QObject* parent);
    ~AurHelper() override;

    // Results: searchCompleted or error.
    void searchPackages(const QString& query);
    // Like searchPackages(), but answered with this request's id, so a caller
    // can drop answers to searches it has since replaced (or cancel() them).
    // Results: searchReceived(id, ...) or searchFailed(id, ...).
    quint64 requestSearch(const QString& query);
    // Single-package info. Results: packageInfoReceived or error.
    void getPackageInfo(const QString& packageName);

    // Batched type=info lookup for `names`. Results: infoReceived(id, ...)
    // with the packages the AUR knows (unknown names are simply absent), or
    // infoFailed(id, ...). Always answers asynchronously, even for no names.
    quint64 requestInfo(const QStringList& names);

    // AUR update check for installed foreign packages (name + version), by
    // alpm_pkg_vercmp. Results: updatesChecked(id, ...) or
    // updatesCheckFailed(id, ...). The overload without arguments uses
    // AlpmWrapper::getForeignPackages().
    quint64 checkUpdates();
    quint64 checkUpdates(const QVector<PackageInfo>& foreignPackages);

    // Aborts a requestInfo/requestSearch/checkUpdates request; no signal is emitted for it.
    void cancel(quint64 requestId);

    // Deprecated: blocking wrapper around checkUpdates() for UpdatesWidget,
    // which calls it on a std::jthread. Runs a local event loop until the
    // answer arrives (failures give an empty list). stopToken aborts the
    // in-flight request. New code should use checkUpdates() and the signals.
    QVector<UpdateInfo> checkAurUpdates(std::stop_token stopToken = { });

    // Pure JSON -> PackageInfo mapping, exposed as a static so it can be unit
    // tested without a QNetworkAccessManager or a live AUR request.
    static PackageInfo parseAurPackage(const QJsonObject& obj);

signals:
    void searchCompleted(const QVector<PackageInfo>& results);
    void packageInfoReceived(const PackageInfo& info);
    void error(const QString& message);

    void infoReceived(quint64 requestId, const QVector<PackageInfo>& packages);
    void infoFailed(quint64 requestId, const QString& message);
    void updatesChecked(quint64 requestId, const QVector<UpdateInfo>& updates);
    void updatesCheckFailed(quint64 requestId, const QString& message);
    void searchReceived(quint64 requestId, const QVector<PackageInfo>& results);
    void searchFailed(quint64 requestId, const QString& message);

private slots:
    void onSearchFinished();
    void onPackageInfoFinished();

private:
    enum class BatchKind
    {
        Info,
        Updates,
        Search
    };

    struct Batch
    {
        QList<QNetworkReply*> replies;  // still in flight
        QVector<PackageInfo> packages;
        QVector<PackageInfo> installed;  // for update checks
        BatchKind kind = BatchKind::Info;
    };

    quint64 startBatch(const QList<QUrl>& urls, const QVector<PackageInfo>& installed, BatchKind kind);
    void onBatchReplyFinished(quint64 requestId, QNetworkReply* reply);
    void finishBatch(quint64 requestId);

    QNetworkAccessManager* m_networkManager = nullptr;
    QHash<quint64, Batch> m_batches;
    quint64 m_nextRequestId = 1;
};

#endif  // AUR_HELPER_H
