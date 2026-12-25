#ifndef ALPM_WRAPPER_H
#define ALPM_WRAPPER_H

#include "../utils/types.h"
#include "alpm_config.h"
#include "transaction_preview.h"
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <alpm.h>
#include <memory>
#include <mutex>

/**
 * @brief Singleton wrapper for libalpm (Arch Linux Package Manager library).
 * 
 * Memory Management:
 * - m_handle: Raw pointer to libalpm handle, manually managed via initialize()/release()
 * - m_syncDbs: Raw pointer to libalpm list, managed by libalpm internally
 * - Thread-safe via m_mutex: every public method takes it once, and the
 *   *Locked() helpers assume it is held.
 * 
 * Note: libalpm uses C-style memory management, so smart pointers are not
 * directly applicable to the alpm types.
 */
class AlpmWrapper
{
public:
    static AlpmWrapper& instance();

    ~AlpmWrapper();

    // Disable copy and move
    AlpmWrapper(const AlpmWrapper&) = delete;
    AlpmWrapper& operator=(const AlpmWrapper&) = delete;
    AlpmWrapper(AlpmWrapper&&) = delete;
    AlpmWrapper& operator=(AlpmWrapper&&) = delete;

    // Opens the databases described by /etc/pacman.conf (RootDir, DBPath and
    // the repositories, in file order). Missing file: defaults plus core/extra.
    bool initialize();
    // Opens the databases described by `config` instead; reload() keeps
    // using it. Lets tests point libalpm at a temporary root.
    bool initialize(const AlpmConfig& config);
    // Opens the databases described by the pacman.conf at `pacmanConfPath`;
    // reload() reads that file again. Lets tests change the configuration.
    [[nodiscard]] bool initializeFromFile(const QString& pacmanConfPath);
    void release();
    // Releases the handle and opens a new one, in one step under the lock,
    // so no caller ever sees it uninitialized in between: pacman.conf is
    // read again (a repository enabled or disabled since), and the sync and
    // local databases are read from disk again on their next use (pacman
    // -Syu or an install by explorer-helper changed them, and libalpm keeps
    // what it once read). Also opens the handle if it was never opened or a
    // previous attempt failed. Never syncs the databases. Takes the lock,
    // so it waits for a running query: call it off the GUI thread.
    [[nodiscard]] bool reload();
    // reload(), for callers that do not need the result.
    void refreshDatabases();

    QVector<PackageInfo> searchPackages(const QString& query);
    QVector<PackageInfo> getInstalledPackages();
    bool isPackageInstalled(const QString& packageName);
    // Names of all installed packages, in one pass over the local DB. Call it
    // once (on a worker thread) instead of isPackageInstalled() per item.
    QSet<QString> installedPackageNames();
    // Names of all packages in the enabled sync DBs (core, extra, chaotic-aur,
    // alg-repo, ...), in one pass. Search drops AUR results with these names:
    // a repository already ships that package prebuilt. Call it on a worker.
    QSet<QString> syncPackageNames();
    PackageInfo getPackageInfo(const QString& packageName);
    // For each installed package, the first sync DB that has it decides (as
    // in pacman); an update is reported only if that version is newer.
    QVector<UpdateInfo> getAvailableUpdates();

    // Read-only dependency lookups for the AUR build plan. `dependency` is a
    // pacman dependency string ("foo", "foo>=1.2", "libfoo.so=1-64").
    // True if an installed package is, or provides, a match.
    [[nodiscard]] bool isSatisfiedLocally(const QString& dependency);
    // Name of the sync package pacman would pick for `dependency` (by name
    // or provides, first repository wins), or an empty string.
    QString findSyncSatisfier(const QString& dependency);
    // Installed packages that are in no sync DB (`pacman -Qm`): name, version.
    QVector<PackageInfo> getForeignPackages();

    // Dry runs of what explorer-helper's Install(targets) and
    // Remove(targets, force) would do (pacman -S --noconfirm, -Rs or -Rdd):
    // alpm_trans_init with NOLOCK, add/remove the targets, alpm_trans_prepare,
    // read the result, alpm_trans_release. Never commits, needs no root and
    // takes no db.lck; questions get pacman's --noconfirm answers. Blocks
    // while it resolves dependencies: call it off the GUI thread.
    TransactionPreview previewInstall(const QStringList& targets);
    TransactionPreview previewRemove(const QStringList& targets, bool force);
    // An install as the helper's Install (-S --needed), UpgradeAndInstall
    // (-Syu --needed, against the current sync databases) or
    // InstallRemovingConflicts (--ask=4) runs it: see InstallPreviewRequest.
    TransactionPreview previewInstall(const InstallPreviewRequest& request);
    // The same dry run on a libalpm handle of its own for `config`, opened
    // and released within the call; shares nothing, so any thread may call
    // it. explorer-helper recomputes the conflict removals with it, as root,
    // right before running pacman.
    [[nodiscard]] static TransactionPreview previewInstallFor(const AlpmConfig& config,
                                                              const InstallPreviewRequest& request);

private:
    AlpmWrapper();

    bool initializeLocked();
    void releaseLocked();
    // alpm_initialize with the config's root, DBPath, cache dirs and sync
    // databases (in order); nullptr on failure. The caller releases it.
    static alpm_handle_t* openHandle(const AlpmConfig& config);

    alpm_handle_t* m_handle = nullptr;
    AlpmConfig m_config;
    // The pacman.conf initializeLocked() reads; empty: m_config as given.
    QString m_configPath = QStringLiteral("/etc/pacman.conf");
    alpm_list_t* m_syncDbs = nullptr;
    std::mutex m_mutex;
    bool m_initialized = false;

    QStringList convertDependList(alpm_list_t* deps);
    void searchInDatabase(alpm_db_t* db, const QString& query, QVector<PackageInfo>& results);
    static AlpmConfig readConfigFile(const QString& path);
};

#endif  // ALPM_WRAPPER_H
