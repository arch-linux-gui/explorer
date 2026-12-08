#ifndef STAGING_H
#define STAGING_H

#include <QList>
#include <QString>
#include <QStringList>

// Staging of package files handed to InstallBuilt as file descriptors. The
// caller's files are copied into a fresh directory that only the helper's
// user (root) can access, so pacman never opens a path the caller controls.
// No D-Bus here: the fds arrive as plain ints, which keeps this testable.
namespace Staging
{

// Package files larger than this are refused.
inline constexpr qint64 maxPackageBytes = qint64(4) * 1024 * 1024 * 1024;

// Creates `base` (mode 0700) if missing and checks that it is a real
// directory (not a symlink) owned by the effective user and not writable by
// anyone else.
[[nodiscard]] bool prepareBase(const QString& base, QString& error);

// mkdtemp() under `base`. Returns the new directory or an empty string.
[[nodiscard]] QString createDirectory(const QString& base, QString& error);

// Copies a regular file from `fd` (read from offset 0, the fd's own offset
// is untouched) into a new file `destination` (O_EXCL, mode 0600).
[[nodiscard]] bool copyFromFd(int fd, const QString& destination, qint64 maxBytes, QString& error);

struct PackageInfo
{
    QString name;
    QString version;
    QString arch;
};

// Loads `path` with alpm_pkg_load (no signature check: pacman -U applies the
// LocalFileSigLevel itself) and checks that its name passes the package
// name rule. `dbPath` is needed to create the alpm handle.
[[nodiscard]] bool validatePackage(const QString& path, const QString& dbPath, PackageInfo& info, QString& error);

struct Result
{
    bool ok = false;
    QString directory;  // set even on failure, if it was created
    QStringList files;
    QString error;
};

// Prepares `base`, creates a staging directory and copies and validates
// every fd into it. Safe to run on a worker thread (own alpm handle).
[[nodiscard]] Result stagePackages(const QList<int>& fds, const QString& base, const QString& dbPath);

// Removes a staging directory created by createDirectory().
void removeDirectory(const QString& directory);

}  // namespace Staging

#endif  // STAGING_H
