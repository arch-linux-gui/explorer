#ifndef HELPER_OPERATIONS_H
#define HELPER_OPERATIONS_H

#include "operation_progress.h"

#include <QDBusUnixFileDescriptor>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class HelperClient;
class QDBusConnection;

/**
 * @brief The explorer-helper operations the AUR pipeline needs, as an
 * interface so the pipeline can be tested against a fake.
 *
 * Same contract as HelperClient: every call returns a request id at once and
 * is answered later (never from inside the call) by operationStarted(request, operationId), then output lines
 * and progress reports and exactly one operationFinished() for that operation, or by
 * requestFailed(request, message) if the helper refused it.
 */
class HelperOperations : public QObject
{
    Q_OBJECT

public:
    using RequestId = quint64;

    explicit HelperOperations(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
    ~HelperOperations() override = default;

    // pacman -S [--asdeps] -- names
    virtual RequestId install(const QStringList& names, bool asDeps) = 0;
    // pacman -Syu --needed -- names, then pacman -D --asdeps -- names
    virtual RequestId upgradeAndInstallDeps(const QStringList& names) = 0;
    // pacman -U [--asdeps] of the given open package files
    virtual RequestId installBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps) = 0;
    // pacman -Syu
    virtual RequestId upgrade() = 0;
    // Interrupts one of our operations; it still ends with operationFinished().
    virtual RequestId cancel(const QString& operationId) = 0;

signals:
    void operationStarted(quint64 request, const QString& operationId);
    void operationOutput(const QString& operationId, const QString& line);
    void operationProgress(const QString& operationId, const OperationProgress& progress);
    void operationFinished(const QString& operationId, bool success, const QString& message);
    void requestFailed(quint64 request, const QString& message);
};

/**
 * @brief HelperOperations backed by a HelperClient (the real helper).
 */
class HelperClientOperations : public HelperOperations
{
    Q_OBJECT

public:
    // Uses HelperClient::defaultConnection().
    explicit HelperClientOperations(QObject* parent = nullptr);
    explicit HelperClientOperations(const QDBusConnection& connection, QObject* parent = nullptr);
    ~HelperClientOperations() override = default;

    RequestId install(const QStringList& names, bool asDeps) override;
    RequestId upgradeAndInstallDeps(const QStringList& names) override;
    RequestId installBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps) override;
    RequestId upgrade() override;
    RequestId cancel(const QString& operationId) override;

private:
    void connectClient();

    HelperClient* m_client;
};

#endif  // HELPER_OPERATIONS_H
