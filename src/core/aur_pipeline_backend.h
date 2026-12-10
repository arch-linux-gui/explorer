#ifndef AUR_PIPELINE_BACKEND_H
#define AUR_PIPELINE_BACKEND_H

#include "aur_backend.h"
#include "aur_build_job.h"
#include "aur_dependency_plan.h"
#include "aur_progress.h"
#include "output_tail.h"
#include "partial_upgrade.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

class AurHelper;
class HelperOperations;

/**
 * @brief Everything the AUR pipeline needs from the system, injectable for
 * tests. AurPipelineBackend's default constructor wires these to libalpm
 * (AlpmWrapper), the AUR RPC (AurHelper) and the real git and makepkg.
 */
struct AurPipelineServices
{
    // pkgbase of each name the AUR has (names it doesn't have are absent),
    // or an error message if the lookup failed.
    using PackageBasesDone = std::function<void(const QHash<QString, QString>& pkgbaseByName, const QString& error)>;
    // Names of installed AUR packages with a newer version in the AUR.
    using UpdatesDone = std::function<void(const QStringList& names, const QString& error)>;
    // The pending repository (and AUR) updates, as the update check finds them.
    using PendingUpdatesDone = std::function<void(const QVector<UpdateInfo>& updates)>;

    // Dependency lookups, as for planAurBuild.
    std::function<bool(const QString& dependency)> isSatisfiedLocally;
    std::function<QString(const QString& dependency)> findSyncSatisfier;
    // Re-reads the package databases after the helper changed them.
    std::function<void()> refreshDatabases;
    // Asynchronous: `done` is called later, never from inside the call.
    std::function<void(const QStringList& names, const PackageBasesDone& done)> lookupPackageBases;
    std::function<void(const UpdatesDone& done)> findAurUpdates;
    // Pending updates from the local sync databases against the installed
    // packages (no download), off the GUI thread; asynchronous like
    // lookupPackageBases. Unset: none are assumed.
    std::function<void(const PendingUpdatesDone& done)> findPendingUpdates;

    AurBuildJobConfig buildJobConfig;
    QString arch = DefaultArch;
};

/**
 * @brief One PKGBUILD the user must approve before anything is built.
 */
struct AurReview
{
    // Pass back to acceptReview()/rejectReview().
    quint64 id = 0;
    QString pkgbase;
    // The packages of this base that will be installed.
    QStringList packageNames;
    QString version;
    bool asDependency = false;
    QString pkgbuild;
    // Changes since the last fetch of this base; empty on a fresh clone.
    QString diff;
    // 1-based position among the PKGBUILDs to review.
    int step = 1;
    int stepCount = 1;
    // describeAurPlan() of the whole operation; set for the first review only.
    QString planSummary;
};

/**
 * @brief The plan needs repository packages while repository updates are
 * pending: installing them needs a system upgrade in the same operation.
 */
struct AurUpgradeConfirmation
{
    // Pass back to acceptUpgrade()/rejectUpgrade().
    quint64 id = 0;
    // The AUR packages being installed or updated.
    QStringList targets;
    // What the plan installs from the repositories.
    QStringList repoPackages;
    // The pending updates (upgradeFirst is set).
    PartialUpgrade::RepoInstallPlan plan;
};

// Human-readable summary of a plan: repository dependencies and the AUR
// bases in build order.
[[nodiscard]] QString describeAurPlan(const AurDependencyPlan& plan);

// The package name of a pacman package file:
// "/x/foo-bar-1:2.0-1-x86_64.pkg.tar.zst" -> "foo-bar". Empty if the file
// name doesn't look like one.
[[nodiscard]] QString packageNameFromFile(const QString& path);

// The files (from makepkg --packagelist) that hold `packageNames`, in that
// order. Others, such as split packages nobody asked for and -debug
// packages, are left out. A name without a file is skipped.
[[nodiscard]] QStringList selectPackageFiles(const QStringList& files, const QStringList& packageNames);

/**
 * @brief Installs and upgrades AUR packages without an AUR helper.
 *
 * The steps of install(name):
 *  1. Resolving: look up pkgbases in the AUR RPC (by exact name), fetch each
 *     needed base with an AurBuildJob (git clone/pull, read .SRCINFO; nothing
 *     from the AUR runs yet) and plan with planAurBuild(), repeating until the
 *     plan needs nothing more. Unresolvable dependencies end the operation.
 *  2. If the plan needs repository packages and repository updates are
 *     pending (findPendingUpdates; PartialUpgrade::planAurDependencies),
 *     installing them with pacman -S would be a partial upgrade:
 *     ConfirmingUpgrade asks with upgradeConfirmationRequested(), before any
 *     review. acceptUpgrade() continues, rejectUpgrade() ends the operation.
 *     Not during upgradeAll(), which has just run pacman -Syu.
 *  3. Reviewing: reviewRequested() for every base, in build order; the first
 *     review carries the plan summary. Nothing is installed or built until
 *     the GUI has called acceptReview() for all of them; rejectReview()
 *     ends the operation.
 *  4. InstallingRepoDeps: one helper Install(repoPackages, asDeps=true), or,
 *     after an accepted upgrade confirmation, UpgradeAndInstallDeps
 *     (pacman -Syu --needed -- repoPackages, then -D --asdeps).
 *  5. For each base in order: re-check its dependencies, Building (makepkg
 *     as the user, no -s), then InstallingBuilt: InstallBuilt(open files of
 *     the wanted packages, asDeps = step.asDependency).
 * upgradeAll() runs the helper Upgrade() first, then the same steps for the
 * installed AUR packages that have updates.
 *
 * Each stage also updates an AurProgress, sent on as progress() (with the
 * helper's progress reports during the helper steps and makepkg's stage
 * lines during a build).
 *
 * One process or helper operation at a time. cancel() stops the current
 * step (the build job's process, or Cancel() of the helper operation) and
 * the operation ends with finished(false, ...).
 */
class AurPipelineBackend : public AurBackend
{
    Q_OBJECT

public:
    enum class State
    {
        Idle,
        UpgradingRepositories,
        CheckingUpdates,
        Resolving,
        Fetching,
        CheckingPendingUpdates,
        ConfirmingUpgrade,
        Reviewing,
        InstallingRepoDeps,
        Building,
        InstallingBuilt,
    };
    Q_ENUM(State)

    // The real helper, libalpm, the AUR and ~/.cache/explorer/aur.
    explicit AurPipelineBackend(QObject* parent = nullptr);
    // Takes Qt ownership of `helper`.
    AurPipelineBackend(HelperOperations* helper, const AurPipelineServices& services, QObject* parent = nullptr);
    ~AurPipelineBackend() override;

    AurPipelineBackend(const AurPipelineBackend&) = delete;
    AurPipelineBackend& operator=(const AurPipelineBackend&) = delete;

    [[nodiscard]] QString name() const override;
    void install(const QString& packageName) override;
    void upgradeAll() override;
    void cancel() override;
    [[nodiscard]] bool isRunning() const override { return m_state != State::Idle; }
    [[nodiscard]] State state() const { return m_state; }

    // Answers the pending review with this id; other ids are ignored.
    void acceptReview(quint64 reviewId);
    void rejectReview(quint64 reviewId);
    // Answers the pending upgrade confirmation with this id ("Update and
    // Install" or Cancel); other ids are ignored.
    void acceptUpgrade(quint64 confirmationId);
    void rejectUpgrade(quint64 confirmationId);

signals:
    void reviewRequested(const AurReview& review);
    // The pending review is void (the operation was cancelled): close it.
    void reviewWithdrawn(quint64 reviewId);
    void upgradeConfirmationRequested(const AurUpgradeConfirmation& confirmation);
    // The pending confirmation is void (the operation was cancelled).
    void upgradeConfirmationWithdrawn(quint64 confirmationId);
    void stateChanged(AurPipelineBackend::State state);

private:
    enum class HelperStep
    {
        RepoUpgrade,
        RepoDeps,
        InstallBuilt,
    };

    struct FetchedBase
    {
        AurBuildJob* job = nullptr;
        QString pkgbuild;
        QString diff;
        SrcInfo srcinfo;
    };

    static AurPipelineServices systemServices(AurHelper* aur);

    void setState(State state);
    [[nodiscard]] bool begin();
    void say(const QString& text);
    void finish(bool success, const QString& message);
    void finishCancelled();
    void fail(const QString& message, bool withOutput = false);

    void startHelper(quint64 request, HelperStep step);
    void onHelperStarted(quint64 request, const QString& operationId);
    void onHelperOutput(const QString& operationId, const QString& line);
    void onHelperProgress(const QString& operationId, const OperationProgress& progress);
    // Emits progress() if m_progress changed since the last one.
    void reportProgress();
    void onHelperFinished(const QString& operationId, bool success, const QString& message);
    void onHelperRequestFailed(quint64 request, const QString& message);
    void onHelperStepDone();

    void checkUpdates();
    void startResolving();
    void replan();
    std::optional<SrcInfo> cachedSrcInfo(const QString& name);
    void fetchNext();
    void onPlanComplete();
    void checkPendingUpdates();
    void onPendingUpdates(const QVector<UpdateInfo>& pending);
    void startReview(int index);
    void installRepoDeps();
    void startBuild(int index);
    void onBuilt(const QStringList& files);

    HelperOperations* m_helper;
    AurPipelineServices m_services;

    State m_state = State::Idle;
    // Bumped when an operation ends, so late asynchronous answers are dropped.
    quint64 m_generation = 0;
    bool m_upgrading = false;
    bool m_cancelRequested = false;
    QStringList m_targets;
    OutputTail m_outputTail;
    AurProgress m_progress;
    AurProgress::State m_reportedProgress;

    // Resolving
    QHash<QString, QString> m_pkgbaseByName;
    QSet<QString> m_notInAur;
    QHash<QString, FetchedBase> m_fetched;
    QStringList m_missingNames;
    QStringList m_missingBases;
    QStringList m_fetchQueue;
    AurBuildJob* m_currentJob = nullptr;
    AurDependencyPlan m_plan;
    QString m_planSummary;

    // Upgrade confirmation
    quint64 m_nextConfirmationId = 1;
    quint64 m_confirmationId = 0;
    // Install the repository packages with UpgradeAndInstallDeps.
    bool m_upgradeForDeps = false;

    // Reviewing and building
    quint64 m_nextReviewId = 1;
    quint64 m_reviewId = 0;
    int m_reviewIndex = 0;
    int m_buildIndex = 0;

    // Helper step
    HelperStep m_helperStep = HelperStep::RepoUpgrade;
    quint64 m_request = 0;
    quint64 m_cancelRequest = 0;
    QString m_operationId;
};

#endif  // AUR_PIPELINE_BACKEND_H
