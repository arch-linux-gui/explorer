#include "../src/core/alpm_config.h"
#include "../src/core/alpm_wrapper.h"
#include "fake_alpm_root.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("AlpmWrapper::reload reads pacman.conf and the databases again", "[alpm_wrapper]")
{
    FakeAlpmRoot root;
    root.addLocal({ "glibc", "2.40-1", { } });
    root.addSyncDb("core", { { "glibc", "2.40-1", { } } });
    root.addSyncDb("chaotic-aur", { { "spotify", "1.2-1", { } } });
    const AlpmConfig paths = root.config();

    QTemporaryDir confDir;
    REQUIRE(confDir.isValid());
    const QString confPath = confDir.path() + "/pacman.conf";
    const auto writeConf = [&](const QStringList& repositories)
    {
        QByteArray conf = "[options]\nRootDir = " + paths.rootDir.toUtf8() + "\nDBPath = " + paths.dbPath.toUtf8()
            + "\nCacheDir = " + paths.cacheDirs.first().toUtf8() + "\n";
        for (const QString& repo : repositories)
        {
            conf += "[" + repo.toUtf8() + "]\nServer = https://example.org/$repo\n";
        }
        QFile file(confPath);
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(conf);
    };

    struct ReleaseAtEnd
    {
        ~ReleaseAtEnd() { AlpmWrapper::instance().release(); }
    } releaseAtEnd;
    auto& alpm = AlpmWrapper::instance();

    writeConf({ "core" });
    REQUIRE(alpm.initializeFromFile(confPath));
    REQUIRE(alpm.getPackageInfo("spotify").name.isEmpty());
    REQUIRE(alpm.installedPackageNames() == QSet<QString> { "glibc" });
    REQUIRE(alpm.syncPackageNames() == QSet<QString> { "glibc" });

    SECTION("a repository enabled since is used, ahead of the AUR")
    {
        writeConf({ "core", "chaotic-aur" });
        // Not before the reload: libalpm read pacman.conf when it opened.
        REQUIRE(alpm.getPackageInfo("spotify").name.isEmpty());

        REQUIRE(alpm.reload());
        const PackageInfo info = alpm.getPackageInfo("spotify");
        REQUIRE(info.name == "spotify");
        REQUIRE(info.repository == "chaotic-aur");
        REQUIRE(alpm.searchPackages("spot").size() == 1);
        // Search hides the AUR copy of spotify from now on.
        REQUIRE(alpm.syncPackageNames() == QSet<QString> { "glibc", "spotify" });

        // And no longer once it is disabled again.
        writeConf({ "core" });
        REQUIRE(alpm.reload());
        REQUIRE(alpm.getPackageInfo("spotify").name.isEmpty());
        REQUIRE(alpm.syncPackageNames() == QSet<QString> { "glibc" });
    }
    SECTION("packages installed since are seen")
    {
        root.addLocal({ "spotify", "1.2-1", { } });
        // libalpm keeps the local database it read.
        REQUIRE_FALSE(alpm.installedPackageNames().contains("spotify"));

        REQUIRE(alpm.reload());
        REQUIRE(alpm.installedPackageNames() == QSet<QString> { "glibc", "spotify" });
    }
    SECTION("it opens the handle after a release or a failed start")
    {
        alpm.release();
        REQUIRE(alpm.installedPackageNames().isEmpty());

        REQUIRE(alpm.reload());
        REQUIRE(alpm.installedPackageNames() == QSet<QString> { "glibc" });
    }
}

TEST_CASE("AlpmWrapper::syncPackageNames lists the names in every sync DB", "[alpm_wrapper]")
{
    FakeAlpmRoot root;
    root.addLocal({ "my-aur-tool", "0.1-1", { } });
    root.addSyncDb("core", { { "glibc", "2.40-1", { } } });
    root.addSyncDb("extra", { { "spotify-launcher", "0.5-1", { "spotify" } } });
    root.addSyncDb("chaotic-aur", { { "spotify", "1:1.2-1", { } } });

    AlpmSession session(root.config());
    REQUIRE(session.ok);

    // Names only: what a package provides is not its name; installed
    // packages that no sync DB has are not included.
    REQUIRE(AlpmWrapper::instance().syncPackageNames() == QSet<QString> { "glibc", "spotify-launcher", "spotify" });
}
