#include "../src/core/alpm_config.h"
#include "../src/core/alpm_wrapper.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

namespace
{

struct FakePackage
{
    QString name;
    QString version;
    QStringList provides;
};

QByteArray descFor(const FakePackage& pkg)
{
    QByteArray desc = "%NAME%\n" + pkg.name.toUtf8() + "\n\n%VERSION%\n" + pkg.version.toUtf8() + "\n\n";
    if (!pkg.provides.isEmpty())
    {
        desc += "%PROVIDES%\n" + pkg.provides.join('\n').toUtf8() + "\n\n";
    }
    return desc;
}

// Minimal ustar writer: enough for libalpm to read a sync database.
void appendTarEntry(QByteArray& out, const QByteArray& name, const QByteArray& data, char type)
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
        writeFile("db/local/ALPM_DB_VERSION", "9\n");
    }

    void addLocal(const FakePackage& pkg)
    {
        const QString entry = "db/local/" + pkg.name + "-" + pkg.version;
        QDir(m_dir.path()).mkpath(entry);
        writeFile(entry + "/desc", descFor(pkg));
    }

    void addSyncDb(const QString& repo, const QVector<FakePackage>& pkgs)
    {
        QByteArray tar;
        for (const auto& pkg : pkgs)
        {
            const QByteArray dir = (pkg.name + "-" + pkg.version + "/").toUtf8();
            appendTarEntry(tar, dir, { }, '5');
            appendTarEntry(tar, dir + "desc", descFor(pkg), '0');
        }
        tar += QByteArray(1024, '\0');
        writeFile("db/sync/" + repo + ".db", tar);
        m_config.repositories.append(repo);
    }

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

}  // namespace

TEST_CASE("parseAlpmConfig reads RootDir, DBPath and repositories in order", "[alpm_config]")
{
    const AlpmConfig config = parseAlpmConfig("[options]\n"
                                              "RootDir = /mnt # comment\n"
                                              "DBPath  = /mnt/var/lib/pacman\n"
                                              "#[core-testing]\n"
                                              "[alg-repo]\nServer = https://example.org\n"
                                              "[core]\nInclude = /etc/pacman.d/mirrorlist\n"
                                              "[extra]\n"
                                              "  [multilib]  \n"
                                              "[core]\n");

    REQUIRE(config.rootDir == "/mnt/");
    REQUIRE(config.dbPath == "/mnt/var/lib/pacman/");
    REQUIRE(config.repositories == QStringList { "alg-repo", "core", "extra", "multilib" });
}

TEST_CASE("parseAlpmConfig defaults", "[alpm_config]")
{
    SECTION("nothing set")
    {
        const AlpmConfig config = parseAlpmConfig("[options]\n#DBPath = /x\n[core]\n");
        REQUIRE(config.rootDir == "/");
        REQUIRE(config.dbPath == "/var/lib/pacman/");
        REQUIRE(config.repositories == QStringList { "core" });
    }
    SECTION("DBPath follows RootDir when unset")
    {
        const AlpmConfig config = parseAlpmConfig("[options]\nRootDir = /chroot\n");
        REQUIRE(config.dbPath == "/chroot/var/lib/pacman/");
    }
    SECTION("CacheDir may repeat; without one pacman's default is used")
    {
        REQUIRE(parseAlpmConfig("[options]\n").cacheDirs == QStringList { "/var/cache/pacman/pkg/" });
        const AlpmConfig config
            = parseAlpmConfig("[options]\nCacheDir = /a /b/\nCacheDir = /c\n[core]\nCacheDir = /nope\n");
        REQUIRE(config.cacheDirs == QStringList { "/a/", "/b/", "/c/" });
    }
    SECTION("options in a repository section are ignored")
    {
        const AlpmConfig config = parseAlpmConfig("[core]\nDBPath = /nope\n");
        REQUIRE(config.dbPath == "/var/lib/pacman/");
    }
}

TEST_CASE("AlpmWrapper: the first sync DB that has a package decides updates", "[alpm_wrapper]")
{
    FakeAlpmRoot root;
    root.addLocal({ "same", "1.0-1", { } });
    root.addLocal({ "newer", "1.0-1", { } });
    root.addLocal({ "later", "1.0-1", { } });
    root.addLocal({ "downgrade", "2.0-1", { } });
    root.addSyncDb("core", { { "same", "1.0-1", { } }, { "newer", "1.1-1", { } }, { "downgrade", "1.0-1", { } } });
    root.addSyncDb("chaotic-aur",
                   { { "same", "9.0-1", { } }, { "later", "1:0.5-1", { } }, { "downgrade", "3.0-1", { } } });

    AlpmSession session(root.config());
    REQUIRE(session.ok);

    QVector<UpdateInfo> updates = AlpmWrapper::instance().getAvailableUpdates();
    std::sort(updates.begin(), updates.end(), [](const auto& a, const auto& b) { return a.name < b.name; });

    REQUIRE(updates.size() == 2);
    REQUIRE(updates[0].name == "later");
    REQUIRE(updates[0].newVersion == "1:0.5-1");
    REQUIRE(updates[0].repository == "chaotic-aur");
    REQUIRE(updates[1].name == "newer");
    REQUIRE(updates[1].oldVersion == "1.0-1");
    REQUIRE(updates[1].newVersion == "1.1-1");
    REQUIRE(updates[1].repository == "core");
}

TEST_CASE("AlpmWrapper dependency lookups honour provides and versions", "[alpm_wrapper]")
{
    FakeAlpmRoot root;
    root.addLocal({ "glibc", "2.40-1", { } });
    root.addLocal({ "libfoo", "1.2-1", { "libfoo.so=1-64", "foo-compat" } });
    root.addLocal({ "my-aur-tool", "0.1-1", { } });
    root.addSyncDb("core", { { "glibc", "2.40-1", { } } });
    root.addSyncDb("extra",
                   { { "rust", "1:1.80-1", { "cargo", "rustc=1.80" } },
                     { "libfoo", "1.2-1", { "libfoo.so=1-64" } },
                     { "rustup", "1.27-1", { "cargo", "rustc" } } });

    AlpmSession session(root.config());
    REQUIRE(session.ok);
    auto& alpm = AlpmWrapper::instance();

    SECTION("installed by name or provides")
    {
        REQUIRE(alpm.isSatisfiedLocally("glibc"));
        REQUIRE(alpm.isSatisfiedLocally("glibc>=2.39"));
        REQUIRE_FALSE(alpm.isSatisfiedLocally("glibc>=3"));
        REQUIRE(alpm.isSatisfiedLocally("libfoo.so"));
        REQUIRE(alpm.isSatisfiedLocally("foo-compat"));
        REQUIRE_FALSE(alpm.isSatisfiedLocally("cargo"));
    }

    SECTION("sync satisfier by name or provides, first match wins")
    {
        REQUIRE(alpm.findSyncSatisfier("rust") == "rust");
        REQUIRE(alpm.findSyncSatisfier("cargo") == "rust");
        REQUIRE(alpm.findSyncSatisfier("rustc>=1.80") == "rust");
        REQUIRE(alpm.findSyncSatisfier("rustc>=2").isEmpty());
        REQUIRE(alpm.findSyncSatisfier("not-a-package").isEmpty());
    }

    SECTION("foreign packages are the installed ones in no sync db")
    {
        const QVector<PackageInfo> foreign = alpm.getForeignPackages();
        REQUIRE(foreign.size() == 1);
        REQUIRE(foreign[0].name == "my-aur-tool");
        REQUIRE(foreign[0].version == "0.1-1");
    }

    SECTION("installed names in one pass")
    {
        const QSet<QString> names = alpm.installedPackageNames();
        REQUIRE(names == QSet<QString> { "glibc", "libfoo", "my-aur-tool" });
        REQUIRE_FALSE(names.contains("rust"));
    }
}

TEST_CASE("AlpmWrapper lookups are safe before initialize", "[alpm_wrapper]")
{
    AlpmWrapper::instance().release();
    REQUIRE_FALSE(AlpmWrapper::instance().isSatisfiedLocally("glibc"));
    REQUIRE(AlpmWrapper::instance().findSyncSatisfier("glibc").isEmpty());
    REQUIRE(AlpmWrapper::instance().getForeignPackages().isEmpty());
    REQUIRE(AlpmWrapper::instance().installedPackageNames().isEmpty());
}
