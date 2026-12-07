#ifndef POLKIT_AUTHORITY_H
#define POLKIT_AUTHORITY_H

#include <QDBusArgument>
#include <QDBusConnection>
#include <QMap>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <functional>

// polkit's Subject struct, D-Bus type (sa{sv}).
struct PolkitSubject
{
    QString kind;
    QVariantMap details;
};
Q_DECLARE_METATYPE(PolkitSubject)

// polkit's AuthorizationResult struct, D-Bus type (bba{ss}).
struct PolkitAuthorizationResult
{
    bool isAuthorized = false;
    bool isChallenge = false;
    QMap<QString, QString> details;
};
Q_DECLARE_METATYPE(PolkitAuthorizationResult)

QDBusArgument& operator<<(QDBusArgument& argument, const PolkitSubject& subject);
const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitSubject& subject);
QDBusArgument& operator<<(QDBusArgument& argument, const PolkitAuthorizationResult& result);
const QDBusArgument& operator>>(const QDBusArgument& argument, PolkitAuthorizationResult& result);

// Asks org.freedesktop.PolicyKit1 whether a D-Bus caller may perform an
// action. The call is asynchronous with no timeout: the user may sit at the
// password dialog for as long as they like while the helper keeps serving.
class PolkitAuthority : public QObject
{
    Q_OBJECT

public:
    // Called exactly once. `error` is empty when authorized, otherwise says
    // why not (denied, dismissed, or polkit unreachable).
    using Callback = std::function<void(bool authorized, const QString& error)>;

    // `bus` is the bus polkit lives on: the system bus, or the session bus
    // in --session-bus test mode.
    explicit PolkitAuthority(const QDBusConnection& bus, QObject* parent = nullptr);

    // Must be called once before any marshalling (main does it).
    static void registerTypes();

    // Subject is ("system-bus-name", {"name": busName}); interaction allowed.
    void checkAuthorization(const QString& busName, const QString& actionId, Callback callback);

private:
    QDBusConnection m_bus;
};

#endif  // POLKIT_AUTHORITY_H
