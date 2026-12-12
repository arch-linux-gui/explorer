#include "helper_client.h"

#include "../utils/logging.h"
#include "helper_dbus.h"

#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QMetaObject>

#include <algorithm>
#include <limits>
#include <utility>

namespace
{

// The helper answers only after polkit, and the user may sit at the
// authentication dialog for as long as they like. libdbus treats INT_MAX as
// "no timeout"; if the helper goes away, the bus replies NoReply.
constexpr int noTimeout = std::numeric_limits<int>::max();

// Bounds the signals kept for ids not known yet.
constexpr qsizetype maxEarlySignals = 1000;

}  // namespace

HelperClient::HelperClient(QObject* parent)
    : HelperClient(defaultConnection(), parent)
{
}

HelperClient::HelperClient(const QDBusConnection& connection, QObject* parent)
    : QObject(parent)
    , m_connection(connection)
{
    qDBusRegisterMetaType<QList<QDBusUnixFileDescriptor>>();
    subscribe();
}

QDBusConnection HelperClient::defaultConnection()
{
    if (qEnvironmentVariable("EXPLORER_HELPER_BUS") == QLatin1String("session"))
    {
        return QDBusConnection::sessionBus();
    }
    return QDBusConnection::systemBus();
}

void HelperClient::subscribe()
{
    if (!m_connection.isConnected())
    {
        spdlog::error("{}",
                      QString("Not connected to D-Bus, explorer-helper unavailable: %1")
                          .arg(m_connection.lastError().message())
                          .toStdString());
        return;
    }

    // With the well-known name as sender, QtDBus delivers only signals sent by
    // the name's current owner, so other bus clients cannot fake results.
    const QString service = QString::fromLatin1(HelperDBus::serviceName);
    const QString path = QString::fromLatin1(HelperDBus::objectPath);
    const QString interface = QString::fromLatin1(HelperDBus::interfaceName);
    if (!m_connection.connect(service,
                              path,
                              interface,
                              QStringLiteral("OperationOutput"),
                              this,
                              SLOT(onOperationOutputSignal(QString, QString)))
        || !m_connection.connect(service,
                                 path,
                                 interface,
                                 QStringLiteral("OperationFinished"),
                                 this,
                                 SLOT(onOperationFinishedSignal(QString, bool, QString)))
        || !m_connection.connect(service,
                                 path,
                                 interface,
                                 QStringLiteral("OperationProgress"),
                                 this,
                                 SLOT(onOperationProgressSignal(QString, QString, int, int, int, QString))))
    {
        spdlog::error("Could not subscribe to explorer-helper signals");
    }

    // The helper exits only when idle; if it disappears mid-operation (crash,
    // killed), no OperationFinished will come.
    auto* watcher = new QDBusServiceWatcher(service, m_connection, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, &HelperClient::onServiceUnregistered);
}

HelperClient::RequestId HelperClient::install(const QStringList& names, bool asDeps)
{
    return call(QStringLiteral("Install"), { names, asDeps }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::remove(const QStringList& names, bool force)
{
    return call(QStringLiteral("Remove"), { names, force }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::upgrade()
{
    return call(QStringLiteral("Upgrade"), { }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::refreshKeyring()
{
    return call(QStringLiteral("RefreshKeyring"), { }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::upgradeAndInstall(const QStringList& names)
{
    return call(QStringLiteral("UpgradeAndInstall"), { names }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::upgradeAndInstallDeps(const QStringList& names)
{
    return call(QStringLiteral("UpgradeAndInstallDeps"), { names }, ReplyKind::OperationId);
}

HelperClient::RequestId
HelperClient::installRemovingConflicts(const QStringList& names, const QStringList& conflicts, bool upgrade)
{
    return call(QStringLiteral("InstallRemovingConflicts"), { names, conflicts, upgrade }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::installBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps)
{
    return call(QStringLiteral("InstallBuilt"), { QVariant::fromValue(packageFiles), asDeps }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::setRepositoryEnabled(const QString& repository, bool enabled)
{
    return call(QStringLiteral("SetRepositoryEnabled"), { repository, enabled }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::cancel(const QString& operationId)
{
    return call(QStringLiteral("Cancel"), { operationId }, ReplyKind::Nothing);
}

HelperClient::RequestId HelperClient::removeStaleLock()
{
    return call(QStringLiteral("RemoveStaleLock"), { }, ReplyKind::Bool);
}

HelperClient::RequestId HelperClient::initializeKeyring()
{
    return call(QStringLiteral("InitializeKeyring"), { }, ReplyKind::OperationId);
}

HelperClient::RequestId HelperClient::call(const QString& method, const QVariantList& arguments, ReplyKind kind)
{
    const RequestId request = m_nextRequest++;

    if (!m_connection.isConnected())
    {
        // Reported from the event loop, after the caller has the request id.
        const QString message = tr("Cannot connect to the system message bus (D-Bus), so explorer-helper cannot "
                                   "be reached.");
        QMetaObject::invokeMethod(
            this,
            [this, request, message]() { emit requestFailed(request, RequestError::Unavailable, message); },
            Qt::QueuedConnection);
        return request;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(QString::fromLatin1(HelperDBus::serviceName),
                                                          QString::fromLatin1(HelperDBus::objectPath),
                                                          QString::fromLatin1(HelperDBus::interfaceName),
                                                          method);
    message.setArguments(arguments);
    // Allows polkit to show an authentication dialog for this call.
    message.setInteractiveAuthorizationAllowed(true);

    if (kind == ReplyKind::OperationId)
    {
        ++m_callsAwaitingId;
    }
    spdlog::debug("{}", QString("explorer-helper: calling %1 (request %2)").arg(method).arg(request).toStdString());

    auto* watcher = new QDBusPendingCallWatcher(m_connection.asyncCall(message, noTimeout), this);
    connect(watcher,
            &QDBusPendingCallWatcher::finished,
            this,
            [this, request, kind](QDBusPendingCallWatcher* finished) { onReply(finished, request, kind); });
    return request;
}

void HelperClient::onReply(QDBusPendingCallWatcher* watcher, RequestId request, ReplyKind kind)
{
    watcher->deleteLater();
    const QDBusMessage reply = watcher->reply();

    QString operationId;
    if (kind == ReplyKind::OperationId)
    {
        --m_callsAwaitingId;
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
        {
            operationId = reply.arguments().constFirst().toString();
        }
    }

    if (reply.type() != QDBusMessage::ReplyMessage || (kind == ReplyKind::OperationId && operationId.isEmpty()))
    {
        const RequestError error
            = reply.type() == QDBusMessage::ErrorMessage ? errorFromName(reply.errorName()) : RequestError::Failed;
        spdlog::warn("{}",
                     QString("explorer-helper: request %1 failed: %2: %3")
                         .arg(request)
                         .arg(reply.errorName(), reply.errorMessage())
                         .toStdString());
        if (m_callsAwaitingId == 0)
        {
            m_earlySignals.clear();
        }
        emit requestFailed(request, error, errorMessage(error, reply.errorMessage()));
        return;
    }

    switch (kind)
    {
    case ReplyKind::Nothing:
        emit cancelAccepted(request);
        return;
    case ReplyKind::Bool:
        emit staleLockChecked(request, !reply.arguments().isEmpty() && reply.arguments().constFirst().toBool());
        return;
    case ReplyKind::OperationId:
        break;
    }

    m_activeOperations.insert(operationId);
    emit operationStarted(request, operationId);

    // Replay anything that arrived before the id, in order.
    const QList<EarlySignal> early = std::exchange(m_earlySignals, { });
    for (const EarlySignal& signal : early)
    {
        if (signal.operationId != operationId)
        {
            if (m_callsAwaitingId > 0)
            {
                m_earlySignals << signal;
            }
            continue;
        }
        if (signal.finished)
        {
            deliverFinished(signal.operationId, signal.success, signal.text);
        }
        else
        {
            deliverOutput(signal.operationId, signal.text);
        }
    }
}

void HelperClient::onOperationOutputSignal(const QString& operationId, const QString& line)
{
    if (m_activeOperations.contains(operationId))
    {
        deliverOutput(operationId, line);
    }
    else if (m_callsAwaitingId > 0 && m_earlySignals.size() < maxEarlySignals)
    {
        m_earlySignals << EarlySignal { .operationId = operationId, .finished = false, .success = false, .text = line };
    }
}

void HelperClient::onOperationProgressSignal(const QString& operationId,
                                             const QString& phase,
                                             int percent,
                                             int current,
                                             int total,
                                             const QString& item)
{
    // A report replaces the one before it, so one that arrives before the
    // operation id is known can be dropped.
    if (!m_activeOperations.contains(operationId))
    {
        return;
    }
    OperationProgress progress;
    progress.phase = OperationProgressText::phaseFromName(phase);
    progress.percent = std::clamp(percent, -1, 100);
    progress.current = std::max(current, 0);
    progress.total = std::max(total, 0);
    progress.item = item;
    emit operationProgress(operationId, progress);
}

void HelperClient::onOperationFinishedSignal(const QString& operationId, bool success, const QString& message)
{
    if (m_activeOperations.contains(operationId))
    {
        deliverFinished(operationId, success, message);
    }
    else if (m_callsAwaitingId > 0 && m_earlySignals.size() < maxEarlySignals)
    {
        m_earlySignals << EarlySignal {
            .operationId = operationId, .finished = true, .success = success, .text = message
        };
    }
}

void HelperClient::deliverOutput(const QString& operationId, const QString& line)
{
    emit operationOutput(operationId, line);
}

void HelperClient::deliverFinished(const QString& operationId, bool success, const QString& message)
{
    if (m_activeOperations.remove(operationId))
    {
        emit operationFinished(operationId, success, message);
    }
}

void HelperClient::onServiceUnregistered()
{
    if (m_activeOperations.isEmpty())
    {
        return;
    }
    spdlog::error("explorer-helper left the bus while an operation was running");
    const QStringList ids(m_activeOperations.cbegin(), m_activeOperations.cend());
    for (const QString& id : ids)
    {
        deliverFinished(id,
                        false,
                        tr("explorer-helper stopped unexpectedly. The operation may not have completed; check "
                           "the system journal (journalctl -u explorer-helper) for details."));
    }
}

HelperClient::RequestError HelperClient::errorFromName(const QString& dbusErrorName)
{
    if (dbusErrorName == QLatin1String(HelperDBus::errorNotAuthorized)
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.AccessDenied")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.InteractiveAuthorizationRequired"))
    {
        return RequestError::NotAuthorized;
    }
    if (dbusErrorName == QLatin1String(HelperDBus::errorBusy))
    {
        return RequestError::Busy;
    }
    if (dbusErrorName == QLatin1String(HelperDBus::errorInvalidArgument)
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.InvalidArgs"))
    {
        return RequestError::InvalidArgument;
    }
    if (dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.ServiceUnknown")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.Spawn.ServiceNotFound"))
    {
        return RequestError::NotInstalled;
    }
    if (dbusErrorName.startsWith(QLatin1String("org.freedesktop.DBus.Error.Spawn."))
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.NoReply")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.Disconnected")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.NameHasNoOwner")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.UnknownObject")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.UnknownMethod")
        || dbusErrorName == QLatin1String("org.freedesktop.DBus.Error.UnknownInterface"))
    {
        return RequestError::Unavailable;
    }
    return RequestError::Failed;
}

QString HelperClient::errorMessage(RequestError error, const QString& detail)
{
    switch (error)
    {
    case RequestError::NotAuthorized:
        return tr("Authorization was denied or cancelled. Nothing was changed.");
    case RequestError::Busy:
        return tr("Another package operation is already running. Wait for it to finish and try again.");
    case RequestError::InvalidArgument:
        return detail.isEmpty() ? tr("The request was rejected as invalid. Nothing was changed.")
                                : tr("The request was rejected as invalid: %1").arg(detail);
    case RequestError::NotInstalled:
        return tr("explorer-helper is not installed, so Explorer cannot install, remove or upgrade packages. "
                  "Reinstall Explorer to restore it.");
    case RequestError::Unavailable:
        return detail.isEmpty() ? tr("explorer-helper could not be started or stopped responding.")
                                : tr("explorer-helper could not be started or stopped responding: %1").arg(detail);
    case RequestError::Failed:
        break;
    }
    return detail.isEmpty() ? tr("explorer-helper reported an error.")
                            : tr("explorer-helper reported an error: %1").arg(detail);
}
