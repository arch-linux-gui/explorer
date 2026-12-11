#include "systemd_unit.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QObject>
#include <QVariantMap>

namespace
{

const QString systemdService = QStringLiteral("org.freedesktop.systemd1");
// Short: systemd answers at once or not at all (then the unit is skipped).
constexpr int callTimeoutMs = 5000;

using Callback = std::function<void(SystemdUnit::State state)>;

void callAsync(const QDBusConnection& bus,
               const QDBusMessage& message,
               QObject* context,
               std::function<void(const QDBusMessage& reply)> onReply)
{
    QDBusConnection connection = bus;
    auto* watcher = new QDBusPendingCallWatcher(connection.asyncCall(message, callTimeoutMs), context);
    QObject::connect(watcher,
                     &QDBusPendingCallWatcher::finished,
                     context,
                     [onReply = std::move(onReply)](QDBusPendingCallWatcher* finished)
                     {
                         finished->deleteLater();
                         onReply(finished->reply());
                     });
}

uint jobIdFrom(const QVariant& job)
{
    // Job is a (uo) struct: the queued job's id (0 if none) and its path.
    if (!job.canConvert<QDBusArgument>())
    {
        return 0;
    }
    const QDBusArgument argument = job.value<QDBusArgument>();
    uint id = 0;
    QDBusObjectPath path;
    argument.beginStructure();
    argument >> id >> path;
    argument.endStructure();
    return id;
}

void queryProperties(const QDBusConnection& bus, const QString& unitPath, QObject* context, Callback callback)
{
    QDBusMessage message = QDBusMessage::createMethodCall(
        systemdService, unitPath, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"));
    message << QStringLiteral("org.freedesktop.systemd1.Unit");
    callAsync(bus,
              message,
              context,
              [callback = std::move(callback)](const QDBusMessage& reply)
              {
                  if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
                  {
                      callback(SystemdUnit::State::NotFound);
                      return;
                  }
                  QVariantMap properties;
                  reply.arguments().constFirst().value<QDBusArgument>() >> properties;
                  callback(SystemdUnit::stateFrom(properties.value(QStringLiteral("ActiveState")).toString(),
                                                  jobIdFrom(properties.value(QStringLiteral("Job")))));
              });
}

}  // namespace

namespace SystemdUnit
{

State stateFrom(const QString& activeState, uint jobId)
{
    if (activeState == QLatin1String("activating") || activeState == QLatin1String("reloading")
        || activeState == QLatin1String("refreshing"))
    {
        return State::Busy;
    }
    // A start job queued for a unit that has not started yet (during boot).
    if (jobId != 0 && activeState != QLatin1String("active"))
    {
        return State::Busy;
    }
    if (activeState == QLatin1String("active"))
    {
        return State::Active;
    }
    if (activeState == QLatin1String("failed"))
    {
        return State::Failed;
    }
    if (activeState == QLatin1String("inactive") || activeState == QLatin1String("deactivating")
        || activeState == QLatin1String("maintenance"))
    {
        return State::Inactive;
    }
    return State::NotFound;
}

QString stateName(State state)
{
    switch (state)
    {
    case State::NotFound:
        return QStringLiteral("not found");
    case State::Inactive:
        return QStringLiteral("inactive");
    case State::Busy:
        return QStringLiteral("busy");
    case State::Active:
        return QStringLiteral("active");
    case State::Failed:
        break;
    }
    return QStringLiteral("failed");
}

void queryState(const QDBusConnection& bus,
                const QString& unit,
                QObject* context,
                std::function<void(State state)> callback)
{
    if (!bus.isConnected())
    {
        QMetaObject::invokeMethod(context, [callback]() { callback(State::NotFound); }, Qt::QueuedConnection);
        return;
    }
    // GetUnit only knows loaded units; one that is not loaded is not running
    // or queued either.
    QDBusMessage message = QDBusMessage::createMethodCall(systemdService,
                                                          QStringLiteral("/org/freedesktop/systemd1"),
                                                          QStringLiteral("org.freedesktop.systemd1.Manager"),
                                                          QStringLiteral("GetUnit"));
    message << unit;
    callAsync(bus,
              message,
              context,
              [bus, context, callback = std::move(callback)](const QDBusMessage& reply) mutable
              {
                  if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
                  {
                      callback(State::NotFound);
                      return;
                  }
                  const QString path = reply.arguments().constFirst().value<QDBusObjectPath>().path();
                  queryProperties(bus, path, context, std::move(callback));
              });
}

}  // namespace SystemdUnit
