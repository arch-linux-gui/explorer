#include "stale_lock.h"

#include "core/proc_scan.h"

#include <QFile>

#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace StaleLock
{

Result removeIfStale(const QString& lockPath, const QString& procRoot, QString* error)
{
    const QByteArray path = QFile::encodeName(lockPath);
    struct stat st { };
    if (::lstat(path.constData(), &st) != 0)
    {
        return Result::NoLock;
    }
    if (!S_ISREG(st.st_mode))
    {
        return Result::NotRegularFile;
    }
    if (ProcScan::isProcessRunning(procRoot, QStringLiteral("pacman")))
    {
        return Result::PacmanRunning;
    }
    if (::unlink(path.constData()) != 0)
    {
        const int savedErrno = errno;
        if (savedErrno == ENOENT)
        {
            return Result::NoLock;  // pacman exited and removed it meanwhile
        }
        if (error)
        {
            *error = QString::fromLocal8Bit(std::strerror(savedErrno));
        }
        return Result::Failed;
    }
    return Result::Removed;
}

const char* resultName(Result result)
{
    switch (result)
    {
    case Result::Removed:
        return "removed";
    case Result::NoLock:
        return "no lock";
    case Result::PacmanRunning:
        return "kept, pacman is running";
    case Result::NotRegularFile:
        return "kept, not a regular file";
    case Result::Failed:
        break;
    }
    return "cannot remove";
}

}  // namespace StaleLock
