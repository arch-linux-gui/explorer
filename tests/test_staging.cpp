#include "../src/daemon/staging.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{

void writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(data) == data.size());
}

// A minimal package: a tar with a .PKGINFO, made with bsdtar (libarchive,
// which pacman itself depends on).
QString makePackage(const QTemporaryDir& dir, const QString& name)
{
    const QString root = dir.filePath("pkgroot-" + name);
    REQUIRE(QDir().mkpath(root + "/usr/share/" + name));
    writeFile(root + "/usr/share/" + name + "/file", "hello\n");
    writeFile(root + "/.PKGINFO",
              QStringLiteral("pkgname = %1\npkgbase = %1\npkgver = 1.0-1\npkgdesc = test\narch = any\n"
                             "builddate = 1\npackager = Unknown\nsize = 6\n")
                  .arg(name)
                  .toUtf8());
    const QString out = dir.filePath(name + ".pkg.tar");
    QProcess tar;
    tar.setWorkingDirectory(root);
    tar.start("bsdtar", { "-cf", out, ".PKGINFO", "usr" });
    REQUIRE(tar.waitForFinished());
    REQUIRE(tar.exitStatus() == QProcess::NormalExit);
    REQUIRE(tar.exitCode() == 0);
    return out;
}

class OpenFd
{
public:
    explicit OpenFd(int fd)
        : m_fd(fd)
    {
        REQUIRE(m_fd >= 0);
    }
    OpenFd(const OpenFd&) = delete;
    OpenFd& operator=(const OpenFd&) = delete;
    ~OpenFd() { ::close(m_fd); }
    int get() const { return m_fd; }

private:
    int m_fd;
};

}  // namespace

TEST_CASE("Staging::prepareBase creates a private directory and rejects unsafe ones", "[staging]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QString error;

    const QString base = dir.filePath("staging");
    REQUIRE(Staging::prepareBase(base, error));
    struct stat st { };
    REQUIRE(::stat(QFile::encodeName(base).constData(), &st) == 0);
    REQUIRE((st.st_mode & 0777) == 0700);
    REQUIRE(Staging::prepareBase(base, error));  // existing is fine

    const QString open = dir.filePath("open");
    REQUIRE(QDir().mkdir(open));
    REQUIRE(::chmod(QFile::encodeName(open).constData(), 0777) == 0);
    REQUIRE_FALSE(Staging::prepareBase(open, error));

    const QString link = dir.filePath("link");
    REQUIRE(QFile::link(base, link));
    REQUIRE_FALSE(Staging::prepareBase(link, error));
}

TEST_CASE("Staging::copyFromFd copies regular files only", "[staging]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QString error;

    writeFile(dir.filePath("src"), "payload");
    OpenFd src(::open(QFile::encodeName(dir.filePath("src")).constData(), O_RDONLY));
    REQUIRE(::lseek(src.get(), 3, SEEK_SET) == 3);  // the fd offset must not matter
    REQUIRE(Staging::copyFromFd(src.get(), dir.filePath("dst"), 1024, error));
    QFile dst(dir.filePath("dst"));
    REQUIRE(dst.open(QIODevice::ReadOnly));
    REQUIRE(dst.readAll() == "payload");
    REQUIRE((dst.permissions() & (QFileDevice::ReadOther | QFileDevice::ReadGroup)) == 0);

    // Never overwrites (O_EXCL), refuses oversize files and non-regular fds.
    REQUIRE_FALSE(Staging::copyFromFd(src.get(), dir.filePath("dst"), 1024, error));
    REQUIRE_FALSE(Staging::copyFromFd(src.get(), dir.filePath("big"), 3, error));
    int pipeFds[2];
    REQUIRE(::pipe(pipeFds) == 0);
    OpenFd readEnd(pipeFds[0]);
    OpenFd writeEnd(pipeFds[1]);
    REQUIRE_FALSE(Staging::copyFromFd(readEnd.get(), dir.filePath("pipe"), 1024, error));
    REQUIRE(error.contains("regular"));
}

TEST_CASE("Staging::stagePackages accepts real packages and rejects garbage", "[staging]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString dbPath = dir.filePath("db");
    REQUIRE(QDir().mkdir(dbPath));
    const QString base = dir.filePath("staging");

    const QString package = makePackage(dir, "demo-pkg");
    OpenFd good(::open(QFile::encodeName(package).constData(), O_RDONLY));

    Staging::PackageInfo info;
    QString error;
    REQUIRE(Staging::validatePackage(package, dbPath, info, error));
    REQUIRE(info.name == "demo-pkg");
    REQUIRE(info.version == "1.0-1");
    REQUIRE(info.arch == "any");

    const Staging::Result staged = Staging::stagePackages({ good.get() }, base, dbPath);
    REQUIRE(staged.ok);
    REQUIRE(staged.files.size() == 1);
    REQUIRE(staged.files.first().startsWith(staged.directory + "/"));
    REQUIRE(QFile::exists(staged.files.first()));
    Staging::removeDirectory(staged.directory);
    REQUIRE_FALSE(QFile::exists(staged.directory));

    writeFile(dir.filePath("garbage"), "not a package\n");
    OpenFd bad(::open(QFile::encodeName(dir.filePath("garbage")).constData(), O_RDONLY));
    const Staging::Result rejected = Staging::stagePackages({ good.get(), bad.get() }, base, dbPath);
    REQUIRE_FALSE(rejected.ok);
    REQUIRE(rejected.error.contains("package file 2"));
    Staging::removeDirectory(rejected.directory);

    REQUIRE_FALSE(Staging::stagePackages({ }, base, dbPath).ok);
}

TEST_CASE("Staging::validatePackage rejects a package with an option-like name", "[staging]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    REQUIRE(QDir().mkdir(dir.filePath("db")));
    const QString package = makePackage(dir, "-evil");
    Staging::PackageInfo info;
    QString error;
    REQUIRE_FALSE(Staging::validatePackage(package, dir.filePath("db"), info, error));
}
