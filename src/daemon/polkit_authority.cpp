#include "polkit_authority.h"

#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <limits>

namespace
{

constexpr char polkitService[] = "org.freedesktop.PolicyKit1";
constexpr char polkitPath[] = "/org/freedesktop/PolicyKit1/Authority";
constexpr char polkitInterface[] = "org.freedesktop.PolicyKit1.Authority";

// CheckAuthorizationFlags.AllowUserInteraction
constexpr uint allowUserInteraction = 1;

// libdbus treats INT_MAX as "no timeout".
constexpr int noTimeout = std::numeric_limits<int>::max();

}  // namespace

QDBusArgument& operator<<(QDBusArgument& argument, const PolkitSubject& subject)
{
    argument.beginStructure();
    argument << subject.kind << subject.details;
    argument.endStructure();
    return argument;
}

const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitSubject& subject)
{
    argument.beginStructure();
    argument >> subject.kind >> subject.details;
    argument.endStructure();
    return argument;
}

QDBusArgument& operator<<(QDBusArgument& argument, const PolkitAuthorizationResult& result)
{
    argument.beginStructure();
    argument << result.isAuthorized << result.isChallenge << result.details;
    argument.endStructure();
    return argument;
}

const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitAuthorizationResult& result)
{
    argument.beginStructure();
    argument >> result.isAuthorized >> result.isChallenge >> result.details;
    argument.endStructure();
    return argument;
}

PolkitAuthority::PolkitAuthority(const QDBusConnection& bus, QObject* parent)
    : QObject(parent)
    , m_bus(bus)
{
}

void PolkitAuthority::registerTypes()
{
    qDBusRegisterMetaType<PolkitSubject>();
    qDBusRegisterMetaType<PolkitAuthorizationResult>();
    qDBusRegisterMetaType<QMap<QString, QString>>();
}

void PolkitAuthority::checkAuthorization(const QString& busName, const QString& actionId, Callback callback)
{
    const PolkitSubject subject { QStringLiteral("system-bus-name"), { { QStringLiteral("name"), busName } } };

    // CheckAuthorization(in (sa{sv}) subject, in s action_id, in a{ss} details,
    //                    in u flags, in s cancellation_id, out (bba{ss}) result)
    QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(polkitService),
                                                       QString::fromLatin1(polkitPath),
                                                       QString::fromLatin1(polkitInterface),
                                                       QStringLiteral("CheckAuthorization"));
    call << QVariant::fromValue(subject) << actionId << QVariant::fromValue(QMap<QString, QString>())
         << allowUserInteraction << QString();

    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, noTimeout), this);
    connect(watcher,
            &QDBusPendingCallWatcher::finished,
            this,
            [watcher, actionId, callback = std::move(callback)]()
            {
                watcher->deleteLater();
                const QDBusPendingReply<PolkitAuthorizationResult> reply = *watcher;
                if (reply.isError())
                {
                    callback(false,
                             QStringLiteral("authorization check failed: %1: %2")
                                 .arg(reply.error().name(), reply.error().message()));
                    return;
                }
                const PolkitAuthorizationResult result = reply.value();
                if (!result.isAuthorized)
                {
                    callback(false, QStringLiteral("not authorized for %1").arg(actionId));
                    return;
                }
                callback(true, QString());
            });
}
