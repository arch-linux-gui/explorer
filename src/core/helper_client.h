#ifndef HELPER_CLIENT_H
#define HELPER_CLIENT_H

#include "operation_progress.h"

#include <QDBusConnection>
#include <QDBusUnixFileDescriptor>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

class QDBusPendingCall;
class QDBusPendingCallWatcher;

/**
 * @brief Client of explorer-helper, the root D-Bus helper (src/daemon).
 *
 * Every call is asynchronous and returns a request id at once. A call that
 * starts an operation reports operationStarted(request, operationId), then
 * operationOutput() lines, operationProgress() reports (from a 0.5 or later
 * helper) and exactly one operationFinished() for that operation. A call
 * the helper refuses (not authorized, busy, invalid argument, helper not
 * installed, ...) reports requestFailed() with a user-facing message
 * instead. Only signals for operations started by this object are
 * emitted: several HelperClients may share one bus connection.
 *
 * Talks to the system bus, or to the session bus when the environment
 * variable EXPLORER_HELPER_BUS is "session" (for tests and development
 * against `explorer-helper --session-bus`; this only selects which bus this
 * unprivileged process connects to).
 */
class HelperClient : public QObject
{
    Q_OBJECT

public:
    enum class RequestError
    {
        // polkit said no, or the authentication dialog was dismissed.
        NotAuthorized,
        // Another operation is running in the helper.
        Busy,
        InvalidArgument,
        // The helper is not installed (the bus cannot activate it).
        NotInstalled,
        // The helper could not be started, or stopped without replying.
        Unavailable,
        // Any other error, including the helper's Error.Failed.
        Failed,
    };
    Q_ENUM(RequestError)

    using RequestId = quint64;

    // Uses defaultConnection().
    explicit HelperClient(QObject* parent = nullptr);
    explicit HelperClient(const QDBusConnection& connection, QObject* parent = nullptr);
    ~HelperClient() override = default;

    // pacman -S --needed [--asdeps] -- names
    RequestId install(const QStringList& names, bool asDeps = false);
    // pacman -Rs -- names, or -Rdd when force is set.
    RequestId remove(const QStringList& names, bool force = false);
    // pacman -Syu
    RequestId upgrade();
    // pacman -Sy --needed archlinux-keyring, then pacman -Su if that
    // succeeded: one operation, the fix for an outdated keyring.
    RequestId refreshKeyring();
    // pacman -Syu --needed -- names, one transaction (helper 0.5 or later).
    RequestId upgradeAndInstall(const QStringList& names);
    // pacman -Syu --needed -- names, then pacman -D --asdeps -- names: one
    // operation (helper 0.5 or later), for dependencies while updates are
    // pending.
    RequestId upgradeAndInstallDeps(const QStringList& names);
    // Installs names, removing `conflicts`, the installed packages they
    // conflict with that the user confirmed in the transaction preview (helper
    // 0.5 or later). upgrade: pacman -Sy, then -Su --needed --ask=4 -- names;
    // otherwise -S --needed --ask=4 -- names. The helper first computes the
    // conflict removals again and fails the operation, running nothing more,
    // unless they are exactly `conflicts`.
    RequestId installRemovingConflicts(const QStringList& names, const QStringList& conflicts, bool upgrade);
    // pacman -U of packages built by the user, passed as open files.
    RequestId installBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps = false);
    // "multilib", "chaotic-aur", "alg-repo" or "alg-settings". Enabling
    // "chaotic-aur" also sets up its signing key, keyring and mirrorlist (on
    // every call). Does not sync the databases: run upgrade() afterwards to
    // fetch the new repository's package list.
    RequestId setRepositoryEnabled(const QString& repository, bool enabled);
    // Asks the helper to interrupt one of our operations. On success
    // cancelAccepted(); the operation still ends with operationFinished().
    RequestId cancel(const QString& operationId);
    // Removes pacman's db.lck if no pacman process is running; reports
    // staleLockChecked(request, removed).
    RequestId removeStaleLock();
    // pacman-key --init and --populate, for a missing pacman keyring. An
    // operation like install(); refused (requestFailed) while
    // pacman-init.service is still running or pacman's database is locked.
    RequestId initializeKeyring();

    // True while an operation started by this object has not finished.
    [[nodiscard]] bool hasActiveOperation() const { return !m_activeOperations.isEmpty(); }
    [[nodiscard]] bool ownsOperation(const QString& operationId) const
    {
        return m_activeOperations.contains(operationId);
    }

    // The system bus, or the session bus if EXPLORER_HELPER_BUS=session.
    [[nodiscard]] static QDBusConnection defaultConnection();
    [[nodiscard]] static RequestError errorFromName(const QString& dbusErrorName);
    // detail is the error text from D-Bus, shown for unexpected errors only.
    [[nodiscard]] static QString errorMessage(RequestError error, const QString& detail = QString());

signals:
    void operationStarted(HelperClient::RequestId request, const QString& operationId);
    void operationOutput(const QString& operationId, const QString& line);
    void operationProgress(const QString& operationId, const OperationProgress& progress);
    void operationFinished(const QString& operationId, bool success, const QString& message);
    void requestFailed(HelperClient::RequestId request, HelperClient::RequestError error, const QString& message);
    void cancelAccepted(HelperClient::RequestId request);
    void staleLockChecked(HelperClient::RequestId request, bool removed);

private slots:
    // Slots for QDBusConnection::connect, which takes SLOT() strings only.
    void onOperationOutputSignal(const QString& operationId, const QString& line);
    void onOperationProgressSignal(const QString& operationId,
                                   const QString& phase,
                                   int percent,
                                   int current,
                                   int total,
                                   const QString& item);
    void onOperationFinishedSignal(const QString& operationId, bool success, const QString& message);
    void onServiceUnregistered();

private:
    enum class ReplyKind
    {
        OperationId,
        Nothing,
        Bool,
    };

    struct EarlySignal
    {
        QString operationId;
        bool finished = false;
        bool success = false;
        QString text;
    };

    void subscribe();
    RequestId call(const QString& method, const QVariantList& arguments, ReplyKind kind);
    void onReply(QDBusPendingCallWatcher* watcher, RequestId request, ReplyKind kind);
    void deliverOutput(const QString& operationId, const QString& line);
    void deliverFinished(const QString& operationId, bool success, const QString& message);

    QDBusConnection m_connection;
    RequestId m_nextRequest = 1;
    // Calls that may still return an operation id.
    int m_callsAwaitingId = 0;
    QSet<QString> m_activeOperations;
    // Signals for ids not known yet, kept while a call awaits its id (the
    // helper replies first, but this does not rely on delivery order).
    QList<EarlySignal> m_earlySignals;
};

#endif  // HELPER_CLIENT_H
