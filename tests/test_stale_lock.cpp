#include "../src/daemon/stale_lock.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

namespace
{

void writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(data) == data.size());
}

}  // namespace

TEST_CASE("StaleLock removes a lock only when no pacman runs", "[stale_lock]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString proc = dir.filePath("proc");
    REQUIRE(QDir().mkpath(proc));
    const QString lock = dir.filePath("db.lck");

    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::NoLock);

    writeFile(lock, "");
    REQUIRE(QDir().mkpath(proc + "/4242"));
    writeFile(proc + "/4242/comm", "pacman\n");
    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::PacmanRunning);
    REQUIRE(QFile::exists(lock));

    // pacman-key, or anything else, does not hold the lock.
    writeFile(proc + "/4242/comm", "pacman-key\n");
    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::Removed);
    REQUIRE_FALSE(QFile::exists(lock));
}

TEST_CASE("StaleLock never removes a symlink or a directory", "[stale_lock]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString proc = dir.filePath("proc");
    REQUIRE(QDir().mkpath(proc));
    const QString target = dir.filePath("important");
    writeFile(target, "keep me");
    const QString lock = dir.filePath("db.lck");

    REQUIRE(QFile::link(target, lock));
    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::NotRegularFile);
    REQUIRE(QFileInfo(lock).isSymLink());
    REQUIRE(QFile::exists(target));
    REQUIRE(QFile::remove(lock));

    // A dangling link is not a lock either.
    REQUIRE(QFile::link(dir.filePath("missing"), lock));
    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::NotRegularFile);
    REQUIRE(QFile::remove(lock));

    REQUIRE(QDir().mkpath(lock));
    REQUIRE(StaleLock::removeIfStale(lock, proc) == StaleLock::Result::NotRegularFile);
    REQUIRE(QFileInfo(lock).isDir());
}
