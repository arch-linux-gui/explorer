#ifndef FAKE_ALPM_ROOT_H
#define FAKE_ALPM_ROOT_H

// A throwaway pacman root (local DB, sync DBs as tar files, a package
// cache) in a temporary directory, and a scope that points the AlpmWrapper
// singleton at it. Nothing on the host is read or written.

#include "../src/core/alpm_config.h"
#include "../src/core/alpm_wrapper.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>
#include <utility>

// Built as FakePackage("app", "1.0-1").dependsOn({ "lib" }).sizes(1000, 4000).
struct FakePackage
{
    FakePackage(QString name_, QString version_, QStringList provides_ = { })
        : name(std::move(name_))
        , version(std::move(version_))
        , provides(std::move(provides_))
    {
    }

    FakePackage& dependsOn(const QStringList& values)
    {
        depends = values;
        return *this;
    }
    FakePackage& conflictsWith(const QStringList& values)
    {
        conflicts = values;
        return *this;
    }
    FakePackage& sizes(qint64 download, qint64 installed)
    {
        csize = download;
        isize = installed;
        return *this;
    }
    FakePackage& installedAsDependency()
    {
        asDependency = true;
        return *this;
    }

    QString name;
    QString version;
    QStringList provides;
    QStringList depends;
    QStringList conflicts;
    // Compressed (download) and installed sizes, in bytes.
    qint64 csize = 1000;
    qint64 isize = 4000;
    // Local packages only: installed as a dependency (%REASON% 1).
    bool asDependency = false;
};

inline QByteArray fakePackageFileName(const FakePackage& pkg)
{
    return (pkg.name + "-" + pkg.version + "-x86_64.pkg.tar.zst").toUtf8();
}

inline QByteArray fakeDescFor(const FakePackage& pkg, bool local)
{
    const auto list = [](const char* key, const QStringList& values)
    { return values.isEmpty() ? QByteArray() : "%" + QByteArray(key) + "%\n" + values.join('\n').toUtf8() + "\n\n"; };

    QByteArray desc = "%NAME%\n" + pkg.name.toUtf8() + "\n\n%VERSION%\n" + pkg.version.toUtf8() + "\n\n";
    if (local)
    {
        desc += "%SIZE%\n" + QByteArray::number(pkg.isize) + "\n\n";
        desc += "%REASON%\n" + QByteArray(pkg.asDependency ? "1" : "0") + "\n\n";
    }
    else
    {
        desc += "%FILENAME%\n" + fakePackageFileName(pkg) + "\n\n";
        desc += "%CSIZE%\n" + QByteArray::number(pkg.csize) + "\n\n";
        desc += "%ISIZE%\n" + QByteArray::number(pkg.isize) + "\n\n";
    }
    desc += list("PROVIDES", pkg.provides);
    desc += list("DEPENDS", pkg.depends);
    desc += list("CONFLICTS", pkg.conflicts);
    return desc;
}

// Minimal ustar writer: enough for libalpm to read a sync database.
inline void appendTarEntry(QByteArray& out, const QByteArray& name, const QByteArray& data, char type)
{
    QByteArray header(512, '\0');
    auto put = [&header](int offset, const QByteArray& value) { header.replace(offset, value.size(), value); };
    auto octal = [](qint64 value, int width) { return QByteArray::number(value, 8).rightJustified(width - 1, '0'); };

    put(0, name);
    put(100, octal(type == '5' ? 0755 : 0644, 8));
    put(108, octal(0, 8));
    put(116, octal(0, 8));
    put(124, octal(data.size(), 12));
    put(136, octal(0, 12));
    put(148, QByteArray(8, ' '));
    header[156] = type;
    put(257,
        QByteArray("ustar\0"
                   "00",
                   8));

    unsigned int sum = 0;
    for (char c : std::as_const(header))
    {
        sum += static_cast<unsigned char>(c);
    }
    put(148, octal(sum, 7) + QByteArray(1, '\0'));

    out += header;
    out += data;
    out += QByteArray((512 - data.size() % 512) % 512, '\0');
}

class FakeAlpmRoot
{
public:
    FakeAlpmRoot()
    {
        QDir(m_dir.path()).mkpath("db/local");
        QDir(m_dir.path()).mkpath("db/sync");
        QDir(m_dir.path()).mkpath("cache");
        writeFile("db/local/ALPM_DB_VERSION", "9\n");
    }

    void addLocal(const FakePackage& pkg)
    {
        const QString entry = "db/local/" + pkg.name + "-" + pkg.version;
        QDir(m_dir.path()).mkpath(entry);
        writeFile(entry + "/desc", fakeDescFor(pkg, true));
        // libalpm reads it when the package takes part in a transaction.
        writeFile(entry + "/files", "%FILES%\n\n");
    }

    void addSyncDb(const QString& repo, const QVector<FakePackage>& pkgs)
    {
        QByteArray tar;
        for (const auto& pkg : pkgs)
        {
            const QByteArray dir = (pkg.name + "-" + pkg.version + "/").toUtf8();
            appendTarEntry(tar, dir, { }, '5');
            appendTarEntry(tar, dir + "desc", fakeDescFor(pkg, false), '0');
        }
        tar += QByteArray(1024, '\0');
        writeFile("db/sync/" + repo + ".db", tar);
        m_config.repositories.append(repo);
    }

    // Puts the package file in the cache, so it needs no download.
    void addCached(const FakePackage& pkg) { writeFile("cache/" + QString::fromUtf8(fakePackageFileName(pkg)), "x"); }

    [[nodiscard]] bool hasLockFile() const { return QFile::exists(m_dir.path() + "/db/db.lck"); }

    [[nodiscard]] AlpmConfig config() const
    {
        AlpmConfig config = m_config;
        config.rootDir = m_dir.path() + "/";
        config.dbPath = m_dir.path() + "/db/";
        config.cacheDirs = { m_dir.path() + "/cache/" };
        return config;
    }

private:
    void writeFile(const QString& relative, const QByteArray& data)
    {
        QFile file(m_dir.path() + "/" + relative);
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write(data);
    }

    QTemporaryDir m_dir;
    AlpmConfig m_config;
};

// Releases the singleton so later tests (or the app) don't see the fake root.
struct AlpmSession
{
    explicit AlpmSession(const AlpmConfig& config) { ok = AlpmWrapper::instance().initialize(config); }
    ~AlpmSession() { AlpmWrapper::instance().release(); }
    AlpmSession(const AlpmSession&) = delete;
    AlpmSession& operator=(const AlpmSession&) = delete;
    bool ok = false;
};

#endif  // FAKE_ALPM_ROOT_H
