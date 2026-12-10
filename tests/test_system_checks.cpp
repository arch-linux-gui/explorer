#include "../src/core/system_checks.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

using SystemChecks::Action;
using SystemChecks::Check;
using SystemChecks::Level;
using SystemChecks::Operation;
using SystemdUnit::State;

namespace
{

void writeFile(const QString& path, const QByteArray& data)
{
    REQUIRE(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(data) == data.size());
}

void setModified(const QString& path, const QDateTime& time)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadWrite));
    REQUIRE(file.setFileTime(time, QFileDevice::FileModificationTime));
}

// A pacman.conf, keyring, DB directory, mirrorlists and /proc under one
// temporary directory.
class FakeSystem
{
public:
    FakeSystem()
    {
        REQUIRE(m_dir.isValid());
        REQUIRE(QDir().mkpath(path("proc")));
        REQUIRE(QDir().mkpath(path("db/sync")));
        writeConf("Include = @/mirrorlist", "Include = @/mirrorlist");
        writeFile(path("mirrorlist"),
                  "## Worldwide\n#Server = https://a.example/$repo/os/$arch\n"
                  "Server = https://b.example/$repo/os/$arch\n");
        writeFile(path("gnupg/pubring.gpg"), "keys");
        writeFile(path("db/sync/core.db"), "db");
        writeFile(path("db/sync/extra.db"), "db");
    }

    QString path(const QString& name) const { return m_dir.filePath(name); }

    void writeConf(const QString& core, const QString& extra)
    {
        QString conf = QString("[options]\nDBPath = @/db/\nGpgDir = @/gnupg\n\n[core]\n%1\n\n[extra]\n%2\n\n"
                               "#[multilib]\n#Include = /etc/pacman.d/mirrorlist\n")
                           .arg(core, extra);
        writeFile(path("pacman.conf"), conf.replace("@", m_dir.path()).toUtf8());
    }

    SystemChecks::Snapshot snapshot() const
    {
        return SystemChecks::takeSnapshot(
            SystemChecks::Paths { .pacmanConf = path("pacman.conf"), .procRoot = path("proc") });
    }

private:
    QTemporaryDir m_dir;
};

}  // namespace

TEST_CASE("SystemChecks::parseConfig reads DBPath, GpgDir and repository sections", "[system_checks]")
{
    const QString conf = R"([options]
RootDir = /mnt
GpgDir = /srv/gnupg   # comment
#DBPath = /nowhere

[core]
Include = /etc/pacman.d/mirrorlist

#[multilib]
#Include = /etc/pacman.d/mirrorlist

[alg-repo]
SigLevel = Optional TrustAll
Server = https://arch-linux-gui.github.io/$repo/$arch
Server = https://mirror.example/$repo/$arch
)";
    const SystemChecks::ConfigSummary summary = SystemChecks::parseConfig(conf);
    REQUIRE(summary.dbPath == "/mnt/var/lib/pacman/");  // relative to RootDir
    REQUIRE(summary.gpgDir == "/srv/gnupg/");  // not relative to RootDir
    REQUIRE(summary.repositories.size() == 2);
    REQUIRE(summary.repositories[0].name == "core");
    REQUIRE(summary.repositories[0].includes == QStringList { "/etc/pacman.d/mirrorlist" });
    REQUIRE(summary.repositories[0].servers == 0);
    REQUIRE(summary.repositories[1].name == "alg-repo");
    REQUIRE(summary.repositories[1].includes.isEmpty());
    REQUIRE(summary.repositories[1].servers == 2);

    const SystemChecks::ConfigSummary defaults = SystemChecks::parseConfig("[options]\n");
    REQUIRE(defaults.dbPath == "/var/lib/pacman/");
    REQUIRE(defaults.gpgDir == "/etc/pacman.d/gnupg/");
    REQUIRE(defaults.repositories.isEmpty());
}

TEST_CASE("SystemChecks::countServers counts active Server lines only", "[system_checks]")
{
    REQUIRE(SystemChecks::countServers("") == 0);
    REQUIRE(SystemChecks::countServers("## Germany\n#Server = https://a/$repo\n# Server = https://b\n") == 0);
    REQUIRE(SystemChecks::countServers("Server =\nServers = x\nServer = https://a/$repo # fast\n"
                                       "  Server=https://b/$repo\n")
            == 2);
}

TEST_CASE("SystemChecks keyring: ready, preparing or missing", "[system_checks]")
{
    FakeSystem system;
    REQUIRE(system.snapshot().keyringPresent);

    REQUIRE(SystemChecks::keyringResult(true, State::NotFound).level == Level::Ok);
    REQUIRE(SystemChecks::keyringResult(true, State::Active).level == Level::Ok);

    // pacman-init.service still running: not ready, even with a pubring.
    const SystemChecks::Result preparing = SystemChecks::keyringResult(true, State::Busy);
    REQUIRE(preparing.level == Level::Pending);
    REQUIRE(preparing.text.contains("Preparing"));
    REQUIRE(preparing.action == Action::None);
    REQUIRE(SystemChecks::keyringResult(false, State::Busy).level == Level::Pending);

    // An empty pubring is no keyring; pubring.kbx counts.
    writeFile(system.path("gnupg/pubring.gpg"), "");
    REQUIRE_FALSE(system.snapshot().keyringPresent);
    const SystemChecks::Result missing = SystemChecks::keyringResult(false, State::Inactive);
    REQUIRE(missing.level == Level::Blocking);
    REQUIRE(missing.action == Action::SetUpKeys);
    writeFile(system.path("gnupg/pubring.kbx"), "keys");
    REQUIRE(system.snapshot().keyringPresent);

    REQUIRE_FALSE(SystemChecks::hasKeyring(system.path("no-such-dir")));
}

TEST_CASE("SystemChecks database freshness from the sync databases' times", "[system_checks]")
{
    FakeSystem system;
    const QDateTime now = QDateTime::currentDateTime();
    setModified(system.path("db/sync/core.db"), now.addSecs(-30 * 3600));
    setModified(system.path("db/sync/extra.db"), now.addSecs(-2 * 3600));

    SystemChecks::Snapshot snapshot = system.snapshot();
    REQUIRE(snapshot.databases.size() == 2);
    REQUIRE(snapshot.databases[0].repository == "core");
    REQUIRE(snapshot.databases[0].exists);

    // The newest database tells when the lists were last refreshed.
    REQUIRE(SystemChecks::databasesResult(snapshot.databases, now, 24).level == Level::Ok);

    setModified(system.path("db/sync/extra.db"), now.addSecs(-26 * 3600));
    snapshot = system.snapshot();
    SystemChecks::Result result = SystemChecks::databasesResult(snapshot.databases, now, 24);
    REQUIRE(result.level == Level::Warning);
    REQUIRE(result.action == Action::UpdateSystem);
    REQUIRE(result.text.contains("26 hours ago"));
    REQUIRE(SystemChecks::databasesResult(snapshot.databases, now, 48).level == Level::Ok);  // setting
    REQUIRE(SystemChecks::databasesResult(snapshot.databases, now, 1).level == Level::Warning);
    setModified(system.path("db/sync/extra.db"), now.addSecs(-90 * 60));
    REQUIRE(SystemChecks::databasesResult(system.snapshot().databases, now, 1).text.contains("an hour ago"));

    setModified(system.path("db/sync/core.db"), now.addDays(-5));
    setModified(system.path("db/sync/extra.db"), now.addDays(-3));
    result = SystemChecks::databasesResult(system.snapshot().databases, now, 24);
    REQUIRE(result.text.contains("3 days ago"));

    // A clock behind the mirror's is not "out of date".
    setModified(system.path("db/sync/extra.db"), now.addSecs(3600));
    REQUIRE(SystemChecks::databasesResult(system.snapshot().databases, now, 24).level == Level::Ok);

    REQUIRE(QFile::remove(system.path("db/sync/extra.db")));
    result = SystemChecks::databasesResult(system.snapshot().databases, now, 24);
    REQUIRE(result.level == Level::Blocking);
    REQUIRE(result.text.contains("extra"));
    REQUIRE_FALSE(result.text.contains("core"));
    REQUIRE(result.action == Action::UpdateSystem);
}

TEST_CASE("SystemChecks lock: none, held by pacman, or stale", "[system_checks]")
{
    FakeSystem system;
    SystemChecks::Snapshot snapshot = system.snapshot();
    REQUIRE(snapshot.lockPath == system.path("db/db.lck"));
    REQUIRE_FALSE(snapshot.lockPresent);
    REQUIRE(SystemChecks::lockResult(false, false).level == Level::Ok);

    writeFile(system.path("db/db.lck"), "");
    writeFile(system.path("proc/1/comm"), "systemd\n");
    writeFile(system.path("proc/4242/comm"), "pacman\n");
    snapshot = system.snapshot();
    REQUIRE(snapshot.lockPresent);
    REQUIRE(snapshot.pacmanRunning);
    SystemChecks::Result result = SystemChecks::lockResult(snapshot.lockPresent, snapshot.pacmanRunning);
    REQUIRE(result.level == Level::Blocking);
    REQUIRE(result.action == Action::None);  // never offer to remove a lock in use
    REQUIRE(result.text.contains("Another package manager"));

    writeFile(system.path("proc/4242/comm"), "pacman-key\n");
    snapshot = system.snapshot();
    REQUIRE_FALSE(snapshot.pacmanRunning);
    result = SystemChecks::lockResult(snapshot.lockPresent, snapshot.pacmanRunning);
    REQUIRE(result.level == Level::Blocking);
    REQUIRE(result.action == Action::RemoveStaleLock);
}

TEST_CASE("SystemChecks mirrors: Include files, globs and inline servers", "[system_checks]")
{
    FakeSystem system;
    SystemChecks::Snapshot snapshot = system.snapshot();
    REQUIRE(snapshot.configRead);
    REQUIRE(snapshot.repositoryCount == 2);
    REQUIRE(snapshot.mirrorGaps.isEmpty());
    REQUIRE(SystemChecks::mirrorsResult(true, "x", 2, snapshot.mirrorGaps).level == Level::Ok);

    // Every Server line commented out.
    writeFile(system.path("mirrorlist"), "#Server = https://a.example/$repo/os/$arch\n");
    snapshot = system.snapshot();
    REQUIRE(snapshot.mirrorGaps.size() == 2);
    REQUIRE(snapshot.mirrorGaps[0].repository == "core");
    REQUIRE(snapshot.mirrorGaps[0].files == QStringList { system.path("mirrorlist") });
    SystemChecks::Result result
        = SystemChecks::mirrorsResult(true, snapshot.configPath, snapshot.repositoryCount, snapshot.mirrorGaps);
    REQUIRE(result.level == Level::Blocking);
    REQUIRE(result.text.contains("core, extra"));
    REQUIRE(result.text.contains(system.path("mirrorlist")));
    REQUIRE(result.action == Action::OpenMirrorlist);

    // A second Include, an inline Server line, a glob and a missing file.
    writeFile(system.path("more/one.list"), "Server = https://c.example/$repo\n");
    system.writeConf("Include = @/mirrorlist\nInclude = @/more/*.list",
                     "Server = https://d.example/$repo\nInclude = @/missing");
    snapshot = system.snapshot();
    REQUIRE(snapshot.mirrorGaps.isEmpty());

    system.writeConf("Include = @/mirrorlist", "Include = @/other-mirrorlist");
    writeFile(system.path("mirrorlist"), "Server = https://b.example/$repo/os/$arch\n");
    snapshot = system.snapshot();
    REQUIRE(snapshot.mirrorGaps.size() == 1);
    REQUIRE(snapshot.mirrorGaps[0].repository == "extra");
    result = SystemChecks::mirrorsResult(true, snapshot.configPath, snapshot.repositoryCount, snapshot.mirrorGaps);
    REQUIRE(result.level == Level::Blocking);
    REQUIRE(result.action == Action::None);  // not the mirror list Archer edits

    REQUIRE(SystemChecks::mirrorsResult(false, "/etc/pacman.conf", 0, { }).level == Level::Blocking);
    REQUIRE(SystemChecks::mirrorsResult(true, "/etc/pacman.conf", 0, { }).text.contains("No package repositories"));

    const SystemChecks::Snapshot unreadable
        = SystemChecks::takeSnapshot(SystemChecks::Paths { .pacmanConf = system.path("none"), .procRoot = "/x" });
    REQUIRE_FALSE(unreadable.configRead);
}

TEST_CASE("SystemChecks blocking reason for package actions", "[system_checks]")
{
    const QDateTime now = QDateTime::currentDateTime();
    FakeSystem system;

    QList<SystemChecks::Result> results = SystemChecks::evaluate(system.snapshot(), State::NotFound, now, 24);
    REQUIRE(results.size() == 4);
    REQUIRE(results[0].check == Check::Keyring);
    REQUIRE(results[3].check == Check::Mirrors);
    REQUIRE(SystemChecks::allOk(results));
    REQUIRE(SystemChecks::blockingReason(results, Operation::Install).isEmpty());
    REQUIRE_FALSE(SystemChecks::shouldRecheckSoon(results));

    // Nothing has run yet: blocked until decided.
    const QList<SystemChecks::Result> pending = SystemChecks::pendingResults();
    REQUIRE(pending.size() == 4);
    REQUIRE_FALSE(SystemChecks::allOk(pending));
    REQUIRE_FALSE(SystemChecks::blockingReason(pending, Operation::Remove).isEmpty());

    // Out of date warns but blocks nothing.
    setModified(system.path("db/sync/core.db"), now.addDays(-3));
    setModified(system.path("db/sync/extra.db"), now.addDays(-3));
    results = SystemChecks::evaluate(system.snapshot(), State::NotFound, now, 24);
    REQUIRE(results[2].level == Level::Warning);
    REQUIRE_FALSE(SystemChecks::allOk(results));
    REQUIRE(SystemChecks::blockingReason(results, Operation::Install).isEmpty());

    // Never-synced lists block installs and removals, not the upgrade that fixes them.
    REQUIRE(QFile::remove(system.path("db/sync/core.db")));
    results = SystemChecks::evaluate(system.snapshot(), State::NotFound, now, 24);
    REQUIRE(SystemChecks::blockingReason(results, Operation::Install).contains("never been downloaded"));
    REQUIRE(SystemChecks::blockingReason(results, Operation::Remove).contains("never been downloaded"));
    REQUIRE(SystemChecks::blockingReason(results, Operation::Upgrade).isEmpty());

    // The first failing check in order gives the reason; a keyring being
    // prepared blocks everything and is re-checked soon.
    writeFile(system.path("db/db.lck"), "");
    results = SystemChecks::evaluate(system.snapshot(), State::Busy, now, 24);
    REQUIRE(SystemChecks::blockingReason(results, Operation::Upgrade).contains("Preparing"));
    REQUIRE(SystemChecks::shouldRecheckSoon(results));
    results = SystemChecks::evaluate(system.snapshot(), State::Inactive, now, 24);
    REQUIRE(SystemChecks::blockingReason(results, Operation::Upgrade).contains("locked"));
    REQUIRE(SystemChecks::shouldRecheckSoon(results));
}
