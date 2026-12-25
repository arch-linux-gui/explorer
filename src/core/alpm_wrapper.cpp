#include "alpm_wrapper.h"
#include "../utils/logging.h"
#include <QDateTime>
#include <QFile>
#include <utility>

AlpmWrapper& AlpmWrapper::instance()
{
    static AlpmWrapper instance;
    return instance;
}

AlpmWrapper::AlpmWrapper()
{
    // Member initialization is done in header file
}

AlpmWrapper::~AlpmWrapper()
{
    release();
}

bool AlpmWrapper::initialize()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_initialized)
    {
        return true;
    }

    m_configPath = QStringLiteral("/etc/pacman.conf");
    return initializeLocked();
}

bool AlpmWrapper::initialize(const AlpmConfig& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    releaseLocked();
    m_configPath.clear();
    m_config = config;
    return initializeLocked();
}

bool AlpmWrapper::initializeFromFile(const QString& pacmanConfPath)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    releaseLocked();
    m_configPath = pacmanConfPath;
    return initializeLocked();
}

bool AlpmWrapper::initializeLocked()
{
    if (!m_configPath.isEmpty())
    {
        m_config = readConfigFile(m_configPath);
    }

    m_handle = openHandle(m_config);
    if (!m_handle)
    {
        return false;
    }

    m_syncDbs = alpm_get_syncdbs(m_handle);
    m_initialized = true;

    spdlog::info("ALPM initialized successfully");
    return true;
}

alpm_handle_t* AlpmWrapper::openHandle(const AlpmConfig& config)
{
    alpm_errno_t err;
    alpm_handle_t* handle
        = alpm_initialize(config.rootDir.toUtf8().constData(), config.dbPath.toUtf8().constData(), &err);
    if (!handle)
    {
        spdlog::error("Failed to initialize ALPM (root {}, dbpath {}): {}",
                      config.rootDir.toStdString(),
                      config.dbPath.toStdString(),
                      alpm_strerror(err));
        return nullptr;
    }

    for (const auto& dir : std::as_const(config.cacheDirs))
    {
        if (alpm_option_add_cachedir(handle, dir.toUtf8().constData()) != 0)
        {
            spdlog::warn("Failed to add cache dir {}: {}", dir.toStdString(), alpm_strerror(alpm_errno(handle)));
        }
    }

    // Register sync databases in pacman.conf order: the order decides which
    // repository wins when several carry the same package.
    for (const auto& repo : std::as_const(config.repositories))
    {
        if (!alpm_register_syncdb(handle, repo.toUtf8().constData(), ALPM_SIG_USE_DEFAULT))
        {
            spdlog::warn("Failed to register sync db: {}", repo.toStdString());
        }
        else
        {
            spdlog::info("Registered sync db: {}", repo.toStdString());
        }
    }
    return handle;
}

void AlpmWrapper::release()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    releaseLocked();
}

void AlpmWrapper::releaseLocked()
{
    if (m_handle)
    {
        alpm_release(m_handle);
        m_handle = nullptr;
        m_syncDbs = nullptr;
        m_initialized = false;
        spdlog::info("ALPM released");
    }
}

QVector<PackageInfo> AlpmWrapper::searchPackages(const QString& query)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized)
    {
        spdlog::error("ALPM not initialized");
        return { };
    }

    QVector<PackageInfo> results;

    // Search in sync databases
    for (alpm_list_t* i = m_syncDbs; i; i = i->next)
    {
        auto* db = static_cast<alpm_db_t*>(i->data);
        searchInDatabase(db, query, results);
    }

    return results;
}

void AlpmWrapper::searchInDatabase(alpm_db_t* db, const QString& query, QVector<PackageInfo>& results)
{
    if (!db)
    {
        return;
    }

    alpm_list_t* pkgs = alpm_db_get_pkgcache(db);
    QString lowerQuery = query.toLower();

    for (alpm_list_t* i = pkgs; i; i = i->next)
    {
        auto* pkg = static_cast<alpm_pkg_t*>(i->data);
        QString pkgName = QString::fromUtf8(alpm_pkg_get_name(pkg));

        if (pkgName.toLower().contains(lowerQuery))
        {
            PackageInfo info;
            info.name = pkgName;
            info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
            info.description = QString::fromUtf8(alpm_pkg_get_desc(pkg));
            info.repository = QString::fromUtf8(alpm_db_get_name(db));
            info.maintainer = QString::fromUtf8(alpm_pkg_get_packager(pkg));
            info.upstreamUrl = QString::fromUtf8(alpm_pkg_get_url(pkg));
            info.dependList = convertDependList(alpm_pkg_get_depends(pkg));

            alpm_time_t buildDate = alpm_pkg_get_builddate(pkg);
            info.lastUpdated = QDateTime::fromSecsSinceEpoch(buildDate);

            results.push_back(std::move(info));
        }
    }
}

QVector<PackageInfo> AlpmWrapper::getInstalledPackages()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized)
    {
        spdlog::error("ALPM not initialized");
        return { };
    }

    QVector<PackageInfo> packages;
    alpm_db_t* localDb = alpm_get_localdb(m_handle);

    if (!localDb)
    {
        spdlog::error("Failed to get local database");
        return { };
    }

    alpm_list_t* pkgs = alpm_db_get_pkgcache(localDb);

    for (alpm_list_t* i = pkgs; i; i = i->next)
    {
        auto* pkg = static_cast<alpm_pkg_t*>(i->data);

        PackageInfo info;
        info.name = QString::fromUtf8(alpm_pkg_get_name(pkg));
        info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
        info.description = QString::fromUtf8(alpm_pkg_get_desc(pkg));
        info.repository = QString::fromUtf8(alpm_db_get_name(alpm_pkg_get_db(pkg)));
        info.maintainer = QString::fromUtf8(alpm_pkg_get_packager(pkg));
        info.upstreamUrl = QString::fromUtf8(alpm_pkg_get_url(pkg));
        info.dependList = convertDependList(alpm_pkg_get_depends(pkg));

        alpm_time_t buildDate = alpm_pkg_get_builddate(pkg);
        info.lastUpdated = QDateTime::fromSecsSinceEpoch(buildDate);

        packages.push_back(std::move(info));
    }

    spdlog::info("{}", (QString("Found %1 installed packages").arg(packages.size())).toStdString());
    return packages;
}

bool AlpmWrapper::isPackageInstalled(const QString& packageName)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized)
    {
        return false;
    }

    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (!localDb)
    {
        return false;
    }

    alpm_pkg_t* pkg = alpm_db_get_pkg(localDb, packageName.toStdString().c_str());
    return pkg != nullptr;
}

QSet<QString> AlpmWrapper::installedPackageNames()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    QSet<QString> names;
    if (!m_initialized)
    {
        return names;
    }

    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (!localDb)
    {
        return names;
    }

    for (alpm_list_t* i = alpm_db_get_pkgcache(localDb); i; i = i->next)
    {
        names.insert(QString::fromUtf8(alpm_pkg_get_name(static_cast<alpm_pkg_t*>(i->data))));
    }
    return names;
}

QSet<QString> AlpmWrapper::syncPackageNames()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    QSet<QString> names;
    if (!m_initialized)
    {
        return names;
    }

    for (alpm_list_t* i = m_syncDbs; i; i = i->next)
    {
        for (alpm_list_t* j = alpm_db_get_pkgcache(static_cast<alpm_db_t*>(i->data)); j; j = j->next)
        {
            names.insert(QString::fromUtf8(alpm_pkg_get_name(static_cast<alpm_pkg_t*>(j->data))));
        }
    }
    return names;
}

PackageInfo AlpmWrapper::getPackageInfo(const QString& packageName)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    PackageInfo info;
    if (!m_initialized)
    {
        return info;
    }

    // First check local database
    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (localDb)
    {
        alpm_pkg_t* pkg = alpm_db_get_pkg(localDb, packageName.toStdString().c_str());
        if (pkg)
        {
            info.name = QString::fromUtf8(alpm_pkg_get_name(pkg));
            info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
            info.description = QString::fromUtf8(alpm_pkg_get_desc(pkg));
            info.repository = QString::fromUtf8(alpm_db_get_name(alpm_pkg_get_db(pkg)));
            info.maintainer = QString::fromUtf8(alpm_pkg_get_packager(pkg));
            info.upstreamUrl = QString::fromUtf8(alpm_pkg_get_url(pkg));
            info.dependList = convertDependList(alpm_pkg_get_depends(pkg));

            alpm_time_t buildDate = alpm_pkg_get_builddate(pkg);
            info.lastUpdated = QDateTime::fromSecsSinceEpoch(buildDate);

            return info;
        }
    }

    // Check sync databases
    for (alpm_list_t* i = m_syncDbs; i; i = i->next)
    {
        auto* db = static_cast<alpm_db_t*>(i->data);
        alpm_pkg_t* pkg = alpm_db_get_pkg(db, packageName.toStdString().c_str());

        if (pkg)
        {
            info.name = QString::fromUtf8(alpm_pkg_get_name(pkg));
            info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
            info.description = QString::fromUtf8(alpm_pkg_get_desc(pkg));
            info.repository = QString::fromUtf8(alpm_db_get_name(db));
            info.maintainer = QString::fromUtf8(alpm_pkg_get_packager(pkg));
            info.upstreamUrl = QString::fromUtf8(alpm_pkg_get_url(pkg));
            info.dependList = convertDependList(alpm_pkg_get_depends(pkg));

            alpm_time_t buildDate = alpm_pkg_get_builddate(pkg);
            info.lastUpdated = QDateTime::fromSecsSinceEpoch(buildDate);

            return info;
        }
    }

    return info;
}

QVector<UpdateInfo> AlpmWrapper::getAvailableUpdates()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    QVector<UpdateInfo> updates;

    if (!m_initialized)
    {
        spdlog::error("ALPM not initialized");
        return updates;
    }

    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (!localDb)
    {
        return updates;
    }

    alpm_list_t* pkgs = alpm_db_get_pkgcache(localDb);

    for (alpm_list_t* i = pkgs; i; i = i->next)
    {
        auto* localPkg = static_cast<alpm_pkg_t*>(i->data);
        const char* pkgName = alpm_pkg_get_name(localPkg);

        // pacman takes a package from the first sync database that has it,
        // so only that one decides whether there is an update. A newer
        // version in a later repository is never installed by -Syu.
        for (alpm_list_t* j = m_syncDbs; j; j = j->next)
        {
            auto* syncDb = static_cast<alpm_db_t*>(j->data);
            alpm_pkg_t* syncPkg = alpm_db_get_pkg(syncDb, pkgName);

            if (!syncPkg)
            {
                continue;
            }

            if (alpm_pkg_vercmp(alpm_pkg_get_version(syncPkg), alpm_pkg_get_version(localPkg)) > 0)
            {
                UpdateInfo update;
                update.name = QString::fromUtf8(pkgName);
                update.oldVersion = QString::fromUtf8(alpm_pkg_get_version(localPkg));
                update.newVersion = QString::fromUtf8(alpm_pkg_get_version(syncPkg));
                update.repository = QString::fromUtf8(alpm_db_get_name(syncDb));
                update.downloadSize = alpm_pkg_get_size(syncPkg);

                updates.push_back(std::move(update));
            }
            break;
        }
    }

    spdlog::info("{}", (QString("Found %1 available updates").arg(updates.size())).toStdString());
    return updates;
}

QStringList AlpmWrapper::convertDependList(alpm_list_t* deps)
{
    QStringList result;

    for (alpm_list_t* i = deps; i; i = i->next)
    {
        auto* dep = static_cast<alpm_depend_t*>(i->data);
        result.append(QString::fromUtf8(dep->name));
    }

    return result;
}

AlpmConfig AlpmWrapper::readConfigFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        spdlog::error("Failed to open {}, using default databases", path.toStdString());
        AlpmConfig config;
        config.repositories = { "core", "extra" };
        return config;
    }

    AlpmConfig config = parseAlpmConfig(QString::fromUtf8(file.readAll()));
    spdlog::info("Enabled repositories: {}", config.repositories.join(", ").toStdString());
    return config;
}

bool AlpmWrapper::reload()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    // Under the same lock: a query in between would find no handle.
    releaseLocked();
    if (!initializeLocked())
    {
        return false;
    }
    spdlog::info("ALPM databases reloaded");
    return true;
}

void AlpmWrapper::refreshDatabases()
{
    if (!reload())
    {
        spdlog::error("Reloading the ALPM databases failed");
    }
}

bool AlpmWrapper::isSatisfiedLocally(const QString& dependency)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized)
    {
        return false;
    }

    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (!localDb)
    {
        return false;
    }

    return alpm_find_satisfier(alpm_db_get_pkgcache(localDb), dependency.toUtf8().constData()) != nullptr;
}

QString AlpmWrapper::findSyncSatisfier(const QString& dependency)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (!m_initialized || !m_syncDbs)
    {
        return { };
    }

    // No question callback is registered, so with several providers libalpm
    // picks the first one, as `pacman --noconfirm` would.
    alpm_pkg_t* pkg = alpm_find_dbs_satisfier(m_handle, m_syncDbs, dependency.toUtf8().constData());
    return pkg ? QString::fromUtf8(alpm_pkg_get_name(pkg)) : QString();
}

QVector<PackageInfo> AlpmWrapper::getForeignPackages()
{
    std::lock_guard<std::mutex> lock(m_mutex);

    QVector<PackageInfo> packages;
    if (!m_initialized)
    {
        return packages;
    }

    alpm_db_t* localDb = alpm_get_localdb(m_handle);
    if (!localDb)
    {
        return packages;
    }

    for (alpm_list_t* i = alpm_db_get_pkgcache(localDb); i; i = i->next)
    {
        auto* pkg = static_cast<alpm_pkg_t*>(i->data);
        const char* name = alpm_pkg_get_name(pkg);

        bool inSync = false;
        for (alpm_list_t* j = m_syncDbs; j && !inSync; j = j->next)
        {
            inSync = alpm_db_get_pkg(static_cast<alpm_db_t*>(j->data), name) != nullptr;
        }

        if (!inSync)
        {
            PackageInfo info;
            info.name = QString::fromUtf8(name);
            info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
            info.repository = QStringLiteral("local");
            packages.push_back(std::move(info));
        }
    }

    return packages;
}
