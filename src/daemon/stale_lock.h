#ifndef STALE_LOCK_H
#define STALE_LOCK_H

#include <QString>

// Removing pacman's db.lck after an interrupted pacman, as root. pacman
// creates the lock as a regular file and removes it when it exits; a lock
// with no pacman running is stale.
namespace StaleLock
{

enum class Result
{
    Removed,
    // Nothing at `lockPath`.
    NoLock,
    // A pacman process holds it: left alone.
    PacmanRunning,
    // A symlink, directory or anything else pacman never creates: left
    // alone, so root never unlinks through a link someone planted.
    NotRegularFile,
    // unlink failed.
    Failed,
};

// Removes `lockPath` (the exact <DBPath>/db.lck from pacman.conf) only if it
// is a regular file (lstat, links are not followed) and no process under
// `procRoot` is called "pacman". The process check comes right before the
// unlink. `error` (optional) gets the reason for Failed.
[[nodiscard]] Result removeIfStale(const QString& lockPath, const QString& procRoot, QString* error = nullptr);

// For the log: "removed", "no lock", "pacman running", ...
[[nodiscard]] const char* resultName(Result result);

}  // namespace StaleLock

#endif  // STALE_LOCK_H
