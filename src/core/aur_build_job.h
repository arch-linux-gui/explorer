#ifndef AUR_BUILD_JOB_H
#define AUR_BUILD_JOB_H

#include "srcinfo.h"

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <functional>
#include <unistd.h>

/**
 * @brief Programs and paths an AurBuildJob uses. Defaults are the real ones;
 * tests point them at fake scripts and a temporary cache.
 */
struct AurBuildJobConfig
{
    QString gitProgram = QStringLiteral("git");
    QString makepkgProgram = QStringLiteral("makepkg");
    QString gpgProgram = QStringLiteral("gpg");
    // Keyservers tried, in order, for validpgpkeys that the clone's keys/pgp
    // doesn't have. Empty string: gpg's own (dirmngr.conf, else its default,
    // keys.openpgp.org, which serves keys without user IDs unless their
    // owner verified them, and gpg won't import those).
    QStringList keyservers { QString(), QStringLiteral("hkps://keyserver.ubuntu.com") };
    // Parent of the per-pkgbase clones. Empty: AurBuildJob::defaultCacheRoot().
    QString cacheRoot;
    QString aurUrl = QStringLiteral("https://aur.archlinux.org");
    // Whether the job runs as root, which it refuses. Tests replace it, so
    // they behave the same whoever runs them (CI containers run as root).
    std::function<bool()> runningAsRoot = [] { return geteuid() == 0; };
};

/**
 * @brief Fetches and builds one AUR pkgbase as the user, never as root.
 *
 * Steps, each an asynchronous QProcess with an argv (no shell):
 *  1. Fetching: `git clone --depth=1 -- <aur>/<pkgbase>.git <dir>`, or, if
 *     <dir> exists, `git -C <dir> pull --ff-only` and, when HEAD moved,
 *     `git -C <dir> diff <old> <new> --`.
 *  2. ReadingSrcInfo: the clone's committed .SRCINFO, parsed with
 *     parseSrcInfo(). Read as data: nothing from the AUR runs before review.
 *  3. AwaitingReview: reviewRequested() carries the PKGBUILD and the diff.
 *     Nothing is built until continueBuild() is called.
 *  4. ImportingKeys, only when .SRCINFO has validpgpkeys: makepkg verifies
 *     signatures against the user's GnuPG keyring and never imports keys
 *     (see pgp_keys.h). Missing keys are imported with `gpg --batch --import`
 *     from the clone's keys/pgp/<FINGERPRINT>.asc, then received with
 *     `gpg --batch --recv-keys` from each of AurBuildJobConfig::keyservers,
 *     each step followed by `gpg --batch --with-colons --list-keys`. If a key
 *     is still missing the job fails and says how to import it by hand.
 *  5. Building: `makepkg --noconfirm` (no -s: dependencies must already be
 *     installed; see planAurBuild). An "already built" exit is accepted.
 *  6. ListingPackages: `makepkg --packagelist`; finished() gets the files
 *     that exist.
 * Errors end in failed(); cancel() ends in cancelled(). Exactly one of
 * finished/failed/cancelled is emitted per start().
 */
class AurBuildJob : public QObject
{
    Q_OBJECT

public:
    enum class Stage
    {
        Idle,
        Fetching,
        ReadingSrcInfo,
        AwaitingReview,
        ImportingKeys,
        Building,
        ListingPackages,
        Finished,
        Failed,
        Cancelled
    };
    Q_ENUM(Stage)

    explicit AurBuildJob(const QString& pkgbase, QObject* parent = nullptr);
    AurBuildJob(const QString& pkgbase, const AurBuildJobConfig& config, QObject* parent = nullptr);
    ~AurBuildJob() override;

    AurBuildJob(const AurBuildJob&) = delete;
    AurBuildJob& operator=(const AurBuildJob&) = delete;

    // Starts fetching. Fails at once (asynchronously) when running as root
    // or when pkgbase is not a valid package name. Only valid when Idle.
    void start();
    // Approves the reviewed PKGBUILD and starts makepkg. Only valid in
    // AwaitingReview; ignored otherwise.
    void continueBuild();
    // Stops the running step (SIGTERM to its process group, SIGKILL after
    // 5 s) or the pending review. Ignored once finished.
    void cancel();

    [[nodiscard]] Stage stage() const { return m_stage; }
    [[nodiscard]] QString pkgbase() const { return m_pkgbase; }
    // GenericCacheLocation + "/explorer/aur", normally ~/.cache/explorer/aur.
    [[nodiscard]] static QString defaultCacheRoot();
    // <cacheRoot>/<pkgbase>
    [[nodiscard]] QString buildDirectory() const;
    // Valid from AwaitingReview on.
    [[nodiscard]] const SrcInfo& srcinfo() const { return m_srcinfo; }

signals:
    void stageChanged(AurBuildJob::Stage stage);
    // stderr of every step, and stdout of git clone/pull and makepkg.
    void outputLine(const QString& line);
    // `diff` is empty on a fresh clone or when nothing changed upstream.
    void reviewRequested(const QString& pkgbuild, const QString& diff);
    void finished(const QStringList& packageFiles);
    void failed(const QString& message);
    void cancelled();

private:
    using Continuation = std::function<void(const QByteArray& stdoutData)>;

    void setStage(Stage stage);
    void fail(const QString& message);
    // Runs program/args in workingDirectory. stdout is passed to onSuccess
    // when captureStdout, otherwise forwarded as output lines. extraOkCode
    // is another exit code that counts as success (-1: none).
    void run(const QString& program,
             const QStringList& args,
             const QString& workingDirectory,
             bool captureStdout,
             const Continuation& onSuccess,
             int extraOkCode = -1);
    void forwardLines(QByteArray& buffer, const QByteArray& data, bool flush);

    void fetch();
    void pull();
    void readSrcInfo();
    // Lists m_pgpKeys; imports or receives the missing ones (attempt 0: the
    // clone's key files, then keyservers[attempt - 1]) and checks again.
    void checkKeys(int attempt);
    void build();
    void listPackages();

    QString m_pkgbase;
    AurBuildJobConfig m_config;
    Stage m_stage = Stage::Idle;
    QProcess* m_process = nullptr;
    QByteArray m_stdoutBuffer;
    QByteArray m_stderrBuffer;
    QByteArray m_captured;
    QString m_oldHead;
    QString m_diff;
    SrcInfo m_srcinfo;
    // Valid validpgpkeys of m_srcinfo.
    QStringList m_pgpKeys;
};

#endif  // AUR_BUILD_JOB_H
