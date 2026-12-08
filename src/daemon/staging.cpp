#include "staging.h"

#include "core/package_commands.h"

#include <QDir>
#include <QFile>

#include <alpm.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace Staging
{

namespace
{

QString errnoText(const QString& what)
{
    return QStringLiteral("%1: %2").arg(what, QString::fromLocal8Bit(std::strerror(errno)));
}

// Closes a file descriptor on scope exit. Not copyable.
class FdGuard
{
public:
    explicit FdGuard(int fd)
        : m_fd(fd)
    {
    }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    ~FdGuard()
    {
        if (m_fd >= 0)
        {
            ::close(m_fd);
        }
    }
    [[nodiscard]] int get() const { return m_fd; }
    // Closes now and reports close() errors (they matter for written files).
    [[nodiscard]] bool close()
    {
        const int fd = m_fd;
        m_fd = -1;
        return ::close(fd) == 0;
    }

private:
    int m_fd;
};

}  // namespace

bool prepareBase(const QString& base, QString& error)
{
    const QByteArray path = QFile::encodeName(base);
    if (::mkdir(path.constData(), 0700) != 0 && errno != EEXIST)
    {
        error = errnoText(QStringLiteral("cannot create %1").arg(base));
        return false;
    }

    struct stat st { };
    if (::lstat(path.constData(), &st) != 0)
    {
        error = errnoText(QStringLiteral("cannot stat %1").arg(base));
        return false;
    }
    if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid() || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0)
    {
        error = QStringLiteral("%1 must be a directory owned by the helper and writable only by it").arg(base);
        return false;
    }
    return true;
}

QString createDirectory(const QString& base, QString& error)
{
    QByteArray tmpl = QFile::encodeName(base + QStringLiteral("/install-XXXXXX"));
    if (!::mkdtemp(tmpl.data()))
    {
        error = errnoText(QStringLiteral("cannot create a staging directory in %1").arg(base));
        return QString();
    }
    return QFile::decodeName(tmpl);
}

bool copyFromFd(int fd, const QString& destination, qint64 maxBytes, QString& error)
{
    struct stat st { };
    if (::fstat(fd, &st) != 0)
    {
        error = errnoText(QStringLiteral("cannot stat the package file descriptor"));
        return false;
    }
    if (!S_ISREG(st.st_mode))
    {
        error = QStringLiteral("the package file descriptor is not a regular file");
        return false;
    }
    if (st.st_size <= 0 || st.st_size > maxBytes)
    {
        error = QStringLiteral("the package file is empty or too large (%1 bytes)").arg(st.st_size);
        return false;
    }

    FdGuard out(
        ::open(QFile::encodeName(destination).constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (out.get() < 0)
    {
        error = errnoText(QStringLiteral("cannot create %1").arg(destination));
        return false;
    }

    // Copy exactly the size seen by fstat; a file that shrinks underneath us
    // is an error, one that grows is cut (and then fails to load).
    char buffer[64 * 1024];
    off_t offset = 0;
    while (offset < st.st_size)
    {
        const size_t want = static_cast<size_t>(std::min<off_t>(sizeof(buffer), st.st_size - offset));
        const ssize_t got = ::pread(fd, buffer, want, offset);
        if (got < 0 && errno == EINTR)
        {
            continue;
        }
        if (got <= 0)
        {
            error = got == 0 ? QStringLiteral("the package file was truncated while copying")
                             : errnoText(QStringLiteral("cannot read the package file"));
            return false;
        }
        for (ssize_t done = 0; done < got;)
        {
            const ssize_t written = ::write(out.get(), buffer + done, static_cast<size_t>(got - done));
            if (written < 0 && errno == EINTR)
            {
                continue;
            }
            if (written < 0)
            {
                error = errnoText(QStringLiteral("cannot write %1").arg(destination));
                return false;
            }
            done += written;
        }
        offset += got;
    }

    if (!out.close())
    {
        error = errnoText(QStringLiteral("cannot write %1").arg(destination));
        return false;
    }
    return true;
}

bool validatePackage(const QString& path, const QString& dbPath, PackageInfo& info, QString& error)
{
    alpm_errno_t initError = ALPM_ERR_OK;
    const std::unique_ptr<alpm_handle_t, decltype(&alpm_release)> handle(
        alpm_initialize("/", QFile::encodeName(dbPath).constData(), &initError), &alpm_release);
    if (!handle)
    {
        error = QStringLiteral("cannot initialise libalpm: %1").arg(QString::fromUtf8(alpm_strerror(initError)));
        return false;
    }

    alpm_pkg_t* pkg = nullptr;
    if (alpm_pkg_load(handle.get(), QFile::encodeName(path).constData(), 1, 0, &pkg) != 0 || !pkg)
    {
        error
            = QStringLiteral("not a valid package: %1").arg(QString::fromUtf8(alpm_strerror(alpm_errno(handle.get()))));
        return false;
    }
    const std::unique_ptr<alpm_pkg_t, decltype(&alpm_pkg_free)> loaded(pkg, &alpm_pkg_free);

    info.name = QString::fromUtf8(alpm_pkg_get_name(pkg));
    info.version = QString::fromUtf8(alpm_pkg_get_version(pkg));
    const char* arch = alpm_pkg_get_arch(pkg);
    info.arch = arch ? QString::fromUtf8(arch) : QString();

    if (!PackageCommands::isValidPackageName(info.name))
    {
        error = QStringLiteral("the package has an invalid name: \"%1\"").arg(info.name.left(256));
        return false;
    }
    return true;
}

Result stagePackages(const QList<int>& fds, const QString& base, const QString& dbPath)
{
    Result result;
    if (fds.isEmpty())
    {
        result.error = QStringLiteral("no package files given");
        return result;
    }
    if (!prepareBase(base, result.error))
    {
        return result;
    }
    result.directory = createDirectory(base, result.error);
    if (result.directory.isEmpty())
    {
        return result;
    }

    for (qsizetype i = 0; i < fds.size(); ++i)
    {
        // A neutral name: libalpm detects the compression from the contents.
        const QString file = QStringLiteral("%1/package-%2.pkg.tar").arg(result.directory).arg(i + 1);
        PackageInfo info;
        if (!copyFromFd(fds[i], file, maxPackageBytes, result.error)
            || !validatePackage(file, dbPath, info, result.error))
        {
            result.error = QStringLiteral("package file %1: %2").arg(i + 1).arg(result.error);
            return result;
        }
        result.files << file;
    }
    result.ok = true;
    return result;
}

void removeDirectory(const QString& directory)
{
    if (!directory.isEmpty())
    {
        QDir(directory).removeRecursively();
    }
}

}  // namespace Staging
