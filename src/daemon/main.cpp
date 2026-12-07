// explorer-helper: privileged D-Bus helper of explorer. See helper_service.h
// for the interface and helper_config.h for the --session-bus test mode.
#include "core/helper_dbus.h"
#include "helper_config.h"
#include "helper_service.h"
#include "polkit_authority.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMetaType>
#include <QDBusUnixFileDescriptor>
#include <QProcessEnvironment>

#include <spdlog/spdlog.h>
#include <unistd.h>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const HelperConfigResult resolved
        = resolveHelperConfig(app.arguments().mid(1), QProcessEnvironment::systemEnvironment(), ::geteuid());
    if (!resolved.ok)
    {
        spdlog::critical("{}", resolved.error.toStdString());
        return 2;
    }
    const HelperConfig& config = resolved.config;

    QDBusConnection bus = config.sessionBus ? QDBusConnection::sessionBus() : QDBusConnection::systemBus();
    if (!bus.isConnected())
    {
        spdlog::critical("cannot connect to the D-Bus {} bus: {}",
                         config.sessionBus ? "session" : "system",
                         bus.lastError().message().toStdString());
        return 1;
    }
    if (!bus.connectionCapabilities().testFlag(QDBusConnection::UnixFileDescriptorPassing))
    {
        spdlog::warn("the bus does not support passing file descriptors; InstallBuilt will fail");
    }

    PolkitAuthority::registerTypes();
    qDBusRegisterMetaType<QList<QDBusUnixFileDescriptor>>();

    HelperService service(config, bus);
    if (!bus.registerObject(
            QString::fromLatin1(HelperDBus::objectPath), &service, QDBusConnection::ExportScriptableSlots))
    {
        spdlog::critical("cannot register the D-Bus object: {}", bus.lastError().message().toStdString());
        return 1;
    }
    if (!bus.registerService(QString::fromLatin1(HelperDBus::serviceName)))
    {
        spdlog::critical("cannot own {}: {}", HelperDBus::serviceName, bus.lastError().message().toStdString());
        return 1;
    }

    spdlog::info("explorer-helper ready on the {} bus", config.sessionBus ? "session" : "system");
    return app.exec();
}
