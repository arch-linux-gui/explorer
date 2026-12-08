#include "../src/core/atomic_file.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <sys/stat.h>

namespace
{

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

mode_t modeOf(const QString& path)
{
    struct stat st { };
    REQUIRE(::stat(QFile::encodeName(path).constData(), &st) == 0);
    return st.st_mode & 07777;
}

}  // namespace

TEST_CASE("AtomicFile::replace writes the file, keeps a backup and sets the mode", "[atomic_file]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath("pacman.conf");
    const QString backup = dir.filePath("pacman.conf.bak");

    {
        QFile file(path);
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("old\n");
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }

    QString error;
    REQUIRE(AtomicFile::replace(path, "new\n", 0644, backup, &error));
    REQUIRE(error.isEmpty());
    REQUIRE(readFile(path) == "new\n");
    REQUIRE(readFile(backup) == "old\n");
    REQUIRE(modeOf(path) == 0644);
    REQUIRE(modeOf(backup) == 0644);

    // No temporary files are left behind.
    REQUIRE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size() == 2);
}

TEST_CASE("AtomicFile::replace creates a missing file without a backup", "[atomic_file]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    REQUIRE(AtomicFile::replace(dir.filePath("f"), "x", 0600, dir.filePath("f.bak")));
    REQUIRE(readFile(dir.filePath("f")) == "x");
    REQUIRE_FALSE(QFile::exists(dir.filePath("f.bak")));
}

TEST_CASE("AtomicFile::replace fails cleanly in a missing directory", "[atomic_file]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QString error;
    REQUIRE_FALSE(AtomicFile::replace(dir.filePath("nope/f"), "x", 0644, QString(), &error));
    REQUIRE_FALSE(error.isEmpty());
}
