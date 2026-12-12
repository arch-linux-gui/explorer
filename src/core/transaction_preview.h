#ifndef TRANSACTION_PREVIEW_H
#define TRANSACTION_PREVIEW_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtTypes>

// What libalpm will do for an install or removal, computed with
// alpm_trans_prepare() (never committed) before anything runs as root.
// Built by AlpmWrapper::previewInstall()/previewRemove(); the formatting
// helpers and ConflictRemovals below are pure.

// An install as explorer-helper runs it, for AlpmWrapper::previewInstall().
struct InstallPreviewRequest
{
    QStringList targets;
    // -Su: every installed package with a newer version in the sync
    // databases is updated in the same transaction (UpgradeAndInstall, and
    // InstallRemovingConflicts with upgrade).
    bool upgradeSystem = false;
    // --needed: a target installed at the sync version is left alone and
    // listed in TransactionPreview::skipped.
    bool needed = false;
    // Answer pacman's "A and B are in conflict. Remove B?" with yes, as
    // InstallRemovingConflicts does (pacman --ask=4) once the user has
    // confirmed exactly those removals: the installed packages removed so are
    // TransactionPreview::conflictRemovals. Otherwise a conflict makes the
    // preview WillFail, as pacman --noconfirm fails.
    bool removeConflicts = false;
};

enum class PreviewAction
{
    Install,
    Reinstall,
    Upgrade,
    Downgrade,
    Remove,
};

struct PreviewEntry
{
    QString name;
    // Sync repository for packages to install, "local" for removals.
    QString repository;
    // Installed version; empty when the package is not installed.
    QString oldVersion;
    // Version to install; empty for removals.
    QString newVersion;
    PreviewAction action = PreviewAction::Install;
    // Asked for by the user, as opposed to pulled in (a dependency to
    // install, an orphaned dependency to remove).
    bool target = false;
    // Bytes to download (0 when the package is already in the cache).
    qint64 downloadSize = 0;
    // Change in installed size, in bytes (negative for removals).
    qint64 installedSizeDelta = 0;
    // A removal because a package being installed conflicts with it: that
    // package's name (InstallPreviewRequest::removeConflicts).
    QString conflictsWith;
};

struct TransactionPreview
{
    enum class Outcome
    {
        // The transaction prepared cleanly; installs/removals say what it does.
        Ready,
        // libalpm (and so pacman) would refuse it; see errors.
        WillFail,
        // The preview itself could not be computed (database unreadable,
        // ALPM not initialised...); says nothing about the real operation.
        Unavailable,
    };

    Outcome outcome = Outcome::Unavailable;
    QVector<PreviewEntry> installs;
    QVector<PreviewEntry> removals;
    qint64 totalDownloadSize = 0;
    qint64 totalInstalledSizeDelta = 0;
    // Readable reasons for WillFail or Unavailable.
    QStringList errors;
    // Things worth knowing that don't stop the operation (a provider was
    // chosen, a package is reinstalled or downgraded...).
    QStringList notes;
    // Targets left alone because they are installed and up to date (needed).
    QStringList skipped;
    // Installed packages removed because they conflict with packages being
    // installed (removeConflicts), sorted. The user has to confirm them.
    QStringList conflictRemovals;
};

namespace TransactionPreviewText
{

// pacman-style size: "512 B", "1.50 KiB", "12.34 MiB", "1.02 GiB".
// With showSign, positive values get a leading '+'.
[[nodiscard]] QString formatSize(qint64 bytes, bool showSign = false);

// "install", "reinstall", "upgrade", "downgrade", "remove".
[[nodiscard]] QString actionLabel(PreviewAction action);

// "1.0-1 -> 1.1-1", "1.1-1" or "1.0-1" (removal).
[[nodiscard]] QString versionText(const PreviewEntry& entry);

// One or two plain-text lines: counts, download and installed size change,
// or why the preview failed.
[[nodiscard]] QString summary(const TransactionPreview& preview);

}  // namespace TransactionPreviewText

// The conflict removals the user confirmed in the preview, against the ones
// explorer-helper computes again (as root, from the databases pacman is
// about to use) before it lets pacman remove conflicting packages.
namespace ConflictRemovals
{

// Sorted, without duplicates.
[[nodiscard]] QStringList normalized(QStringList names);

// Empty if `recomputed` is the same set as `confirmed`; otherwise a
// plain-text message saying what changed.
[[nodiscard]] QString mismatch(const QStringList& confirmed, const QStringList& recomputed);

}  // namespace ConflictRemovals

#endif  // TRANSACTION_PREVIEW_H
