#ifndef SYSTEM_CHECKS_H
#define SYSTEM_CHECKS_H

#include "systemd_unit.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

/**
 * @brief Launch-time checks of what pacman needs before Explorer can install
 * anything: a pacman keyring, no database lock, downloaded package lists and
 * at least one mirror for every enabled repository.
 *
 * Everything here is unprivileged and reads files only. takeSnapshot() does
 * the file I/O (blocking: call it off the GUI thread); the rest is pure and
 * turns a Snapshot, pacman-init.service's state and the time into one Result
 * per check, which the GUI shows and uses to disable package actions.
 * Paths are injectable so tests use a temporary tree.
 */
namespace SystemChecks
{

inline constexpr int defaultStaleHours = 24;

struct Paths
{
    QString pacmanConf = QStringLiteral("/etc/pacman.conf");
    QString procRoot = QStringLiteral("/proc");
};

// A repository section of pacman.conf: its Include files (as written, may
// contain globs) and how many Server lines it has itself.
struct RepositorySection
{
    QString name;
    QStringList includes;
    int servers = 0;
};

// What the checks need from pacman.conf. Commented-out sections do not count.
struct ConfigSummary
{
    QString dbPath;  // with a trailing slash; pacman's default if unset
    QString gpgDir;  // with a trailing slash; pacman's default if unset
    QList<RepositorySection> repositories;  // in file order
};

[[nodiscard]] ConfigSummary parseConfig(const QString& contents);

// Active "Server = ..." lines in a mirrorlist (or any pacman.conf fragment).
[[nodiscard]] int countServers(const QString& contents);

// True if <gpgDir>/pubring.gpg or pubring.kbx exists and is not empty.
[[nodiscard]] bool hasKeyring(const QString& gpgDir);

// A repository's sync database, <DBPath>/sync/<repository>.db.
struct Database
{
    QString repository;
    bool exists = false;
    // pacman sets it to the mirror's Last-Modified time.
    QDateTime modified;
};

// An enabled repository without a single active Server line, and the
// Include files it was looked for in.
struct MirrorGap
{
    QString repository;
    QStringList files;
};

struct Snapshot
{
    QString configPath;
    bool configRead = false;
    QString gpgDir;
    bool keyringPresent = false;
    QString lockPath;
    bool lockPresent = false;
    // A process called "pacman" is running.
    bool pacmanRunning = false;
    int repositoryCount = 0;
    QList<Database> databases;
    QList<MirrorGap> mirrorGaps;
};

// Reads pacman.conf, its Include files, the keyring, lock and sync
// databases, and /proc. Blocking; safe on any thread (touches no shared
// state).
[[nodiscard]] Snapshot takeSnapshot(const Paths& paths = Paths());

enum class Check
{
    Keyring,
    Lock,
    Databases,
    Mirrors,
};

enum class Level
{
    // Still checking, or waiting for something to finish (spinner).
    // Blocks package actions until it is decided.
    Pending,
    Ok,
    // Worth acting on; does not block package actions.
    Warning,
    Blocking,
};

// What the GUI offers to fix a check.
enum class Action
{
    None,
    // explorer-helper InitializeKeyring
    SetUpKeys,
    // explorer-helper RemoveStaleLock
    RemoveStaleLock,
    // The full system upgrade (pacman -Syu), never -Sy alone.
    UpdateSystem,
    // Archer's mirror list page.
    OpenMirrorlist,
};

// The package actions a failing check can block.
enum class Operation
{
    Install,
    Remove,
    Upgrade,
};

struct Result
{
    Check check = Check::Keyring;
    Level level = Level::Pending;
    QString text;  // user-facing, translated; plain text
    Action action = Action::None;
};

[[nodiscard]] Result keyringResult(bool keyringPresent, SystemdUnit::State pacmanInit);
[[nodiscard]] Result lockResult(bool lockPresent, bool pacmanRunning);
// Missing databases block (never synced); otherwise the newest one older
// than staleHours is a warning (pacman -Sy refreshes them all together, but
// leaves a repository that did not change on the mirror alone).
[[nodiscard]] Result databasesResult(const QList<Database>& databases, const QDateTime& now, int staleHours);
[[nodiscard]] Result
mirrorsResult(bool configRead, const QString& configPath, int repositoryCount, const QList<MirrorGap>& gaps);

// One Result per Check, in Check order.
[[nodiscard]] QList<Result>
evaluate(const Snapshot& snapshot, SystemdUnit::State pacmanInit, const QDateTime& now, int staleHours);
// One Pending "Checking ..." Result per Check, before the first run.
[[nodiscard]] QList<Result> pendingResults();

// Why `operation` must not run now (the first blocking or pending result's
// text), or empty. Package lists that were never downloaded do not block
// Upgrade: pacman -Syu is what downloads them.
[[nodiscard]] QString blockingReason(const QList<Result>& results, Operation operation);
[[nodiscard]] bool allOk(const QList<Result>& results);
// A lock or a keyring being prepared goes away by itself: check again soon.
[[nodiscard]] bool shouldRecheckSoon(const QList<Result>& results);

}  // namespace SystemChecks

#endif  // SYSTEM_CHECKS_H
