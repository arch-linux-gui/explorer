#include "helper_config.h"

#include <QDir>

namespace
{

// Test overrides must be absolute so the helper never depends on its cwd.
bool applyPath(const QProcessEnvironment& environment, const char* name, QString& target, QString& error)
{
    const QString value = environment.value(QString::fromLatin1(name));
    if (value.isEmpty())
    {
        return true;
    }
    if (!QDir::isAbsolutePath(value))
    {
        error = QStringLiteral("%1 must be an absolute path").arg(QString::fromLatin1(name));
        return false;
    }
    target = value;
    return true;
}

}  // namespace

HelperConfigResult
resolveHelperConfig(const QStringList& arguments, const QProcessEnvironment& environment, uid_t effectiveUid)
{
    HelperConfigResult result;
    for (const QString& argument : arguments)
    {
        if (argument == QLatin1String("--session-bus"))
        {
            result.config.sessionBus = true;
        }
        else
        {
            result.error = QStringLiteral("unknown argument: %1").arg(argument);
            return result;
        }
    }

    if (!result.config.sessionBus)
    {
        result.ok = true;
        return result;
    }

    if (effectiveUid == 0)
    {
        result.error = QStringLiteral("--session-bus is for tests and refuses to run as root");
        return result;
    }

    HelperConfig& config = result.config;
    if (!applyPath(environment, "EXPLORER_HELPER_PACMAN", config.pacman, result.error)
        || !applyPath(environment, "EXPLORER_HELPER_PACMAN_KEY", config.pacmanKey, result.error)
        || !applyPath(environment, "EXPLORER_HELPER_PACMAN_CONF", config.pacmanConf, result.error)
        || !applyPath(environment, "EXPLORER_HELPER_DBPATH", config.dbPath, result.error)
        || !applyPath(environment, "EXPLORER_HELPER_STAGING_DIR", config.stagingDir, result.error)
        || !applyPath(environment, "EXPLORER_HELPER_PROC_ROOT", config.procRoot, result.error))
    {
        return result;
    }

    const QString idle = environment.value(QStringLiteral("EXPLORER_HELPER_IDLE_TIMEOUT_MS"));
    if (!idle.isEmpty())
    {
        bool valid = false;
        const int value = idle.toInt(&valid);
        if (!valid || value <= 0)
        {
            result.error = QStringLiteral("EXPLORER_HELPER_IDLE_TIMEOUT_MS must be a positive number");
            return result;
        }
        config.idleTimeoutMs = value;
    }

    result.ok = true;
    return result;
}
