#include "atomic_file.h"

#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace AtomicFile
{

namespace
{

QString errnoText(const QString& what)
{
    return QStringLiteral("%1: %2").arg(what, QString::fromLocal8Bit(std::strerror(errno)));
}

bool writeAll(int fd, const QByteArray& data)
{
    const char* cursor = data.constData();
    qsizetype left = data.size();
    while (left > 0)
    {
        const ssize_t written = ::write(fd, cursor, static_cast<size_t>(left));
        if (written < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return false;
        }
        cursor += written;
        left -= written;
    }
    return true;
}

bool replaceOne(const QString& path, const QByteArray& contents, mode_t mode, QString& error)
{
    const QFileInfo info(path);
    const QByteArray dir = QFile::encodeName(info.absolutePath());
    QByteArray tmpl = QFile::encodeName(info.absolutePath() + "/." + info.fileName() + ".XXXXXX");

    const int fd = ::mkstemp(tmpl.data());
    if (fd < 0)
    {
        error = errnoText(QStringLiteral("cannot create a temporary file next to %1").arg(path));
        return false;
    }

    const bool ok = writeAll(fd, contents) && ::fchmod(fd, mode) == 0 && ::fsync(fd) == 0;
    if (!ok)
    {
        error = errnoText(QStringLiteral("cannot write %1").arg(QFile::decodeName(tmpl)));
    }
    if (::close(fd) != 0 && ok)
    {
        error = errnoText(QStringLiteral("cannot write %1").arg(QFile::decodeName(tmpl)));
        ::unlink(tmpl.constData());
        return false;
    }
    if (!ok)
    {
        ::unlink(tmpl.constData());
        return false;
    }

    if (::rename(tmpl.constData(), QFile::encodeName(path).constData()) != 0)
    {
        error = errnoText(QStringLiteral("cannot replace %1").arg(path));
        ::unlink(tmpl.constData());
        return false;
    }

    // Make the rename itself durable. Failure here is not fatal: the new file
    // is already in place.
    const int dirFd = ::open(dir.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0)
    {
        ::fsync(dirFd);
        ::close(dirFd);
    }
    return true;
}

}  // namespace

bool replace(const QString& path, const QByteArray& contents, mode_t mode, const QString& backupPath, QString* error)
{
    QString message;
    bool ok = true;

    if (!backupPath.isEmpty() && QFileInfo::exists(path))
    {
        QFile current(path);
        if (!current.open(QIODevice::ReadOnly))
        {
            message = QStringLiteral("cannot read %1: %2").arg(path, current.errorString());
            ok = false;
        }
        else
        {
            ok = replaceOne(backupPath, current.readAll(), mode, message);
        }
    }

    ok = ok && replaceOne(path, contents, mode, message);
    if (!ok && error)
    {
        *error = message;
    }
    return ok;
}

}  // namespace AtomicFile
