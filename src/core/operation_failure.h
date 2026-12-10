#ifndef OPERATION_FAILURE_H
#define OPERATION_FAILURE_H

#include <QList>
#include <QString>
#include <QStringList>

// Why a package operation failed, recognised from pacman's output so the GUI
// can explain it in plain language and offer a fix. explorer-helper runs
// pacman in the C locale, so its messages are the English ones matched here.
// Pure, so unit-tested with recorded pacman output (tests/fixtures/pacman).

struct FileConflict
{
    QString package;  // the package that would install the file
    QString path;
    QString owner;  // the installed package that owns it, if pacman says
};

struct OperationFailure
{
    enum class Kind
    {
        // The operation succeeded (exit code 0).
        None,
        // The user cancelled it.
        Cancelled,
        // Nothing below matched: show the generic message.
        Unknown,
        // "Public keyring not found", "keyring is not writable": pacman-key
        // --init/--populate has not run (or the keyring is broken).
        KeyringNotSetUp,
        // Unknown/marginal trust, unknown keys, corrupted (PGP signature):
        // usually an outdated archlinux-keyring.
        SignatureProblem,
        // "unable to lock database": another pacman is running, or a stale lock.
        DatabaseLocked,
        // "failed retrieving file", 404, "failed to synchronize all databases":
        // outdated package lists or a bad mirror.
        DownloadFailed,
        // "exists in filesystem": files not owned by any package (or by another).
        ConflictingFiles,
        // Removing a package other installed packages depend on.
        BreaksDependency,
        // "could not satisfy dependencies", "unable to satisfy dependency".
        UnsatisfiedDependencies,
        // "unresolvable package conflicts detected", "are in conflict".
        PackageConflicts,
        // "target not found".
        TargetNotFound,
        // "not enough free disk space", "Partition ... too full".
        NotEnoughDiskSpace,
    };

    // At most this many packages and files are kept; the rest are counted.
    static constexpr qsizetype maxDetails = 20;

    Kind kind = Kind::None;
    // What the failure is about, without duplicates, in output order:
    // packages with bad signatures, missing targets, unsatisfiable
    // dependencies ("missing-lib>=2 (required by foo)"), packages in
    // conflict, files that failed to download.
    QStringList packages;
    qsizetype morePackages = 0;
    // ConflictingFiles only.
    QList<FileConflict> files;
    qsizetype moreFiles = 0;
    // DatabaseLocked: the lock file pacman names; NotEnoughDiskSpace: the
    // full partition, if pacman names it.
    QString path;
};

namespace OperationFailures
{

// Classifies a failed operation from its output lines (in any order; blank
// lines and the helper's own lines are fine) and its exit code: 0 means
// success and gives Kind::None whatever the output says (failing hooks print
// "error:" too), a negative code means "failed, code unknown". When several
// failures show, the root cause wins (a missing keyring over the signature
// errors it causes, a lock over everything).
[[nodiscard]] OperationFailure classify(const QStringList& lines, int exitCode);

}  // namespace OperationFailures

#endif  // OPERATION_FAILURE_H
