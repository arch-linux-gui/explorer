#ifndef AUR_PROGRESS_H
#define AUR_PROGRESS_H

#include "operation_progress.h"
#include "progress_tracker.h"

#include <QString>
#include <QStringList>

/**
 * @brief The progress label and bar of an AUR operation, from the stages of
 * AurPipelineBackend and the helper's progress reports.
 *
 * Once the build plan is known the operation is divided into weighted
 * segments: resolving (fetching the PKGBUILDs and reviewing them), installing
 * the repository dependencies (if any), then for each AUR base building it
 * and installing the result. The helper steps (dependencies, built packages,
 * and the repository upgrade of upgradeAll()) move the bar with the helper's
 * own percentage. Fetching with git and building with makepkg have no known
 * length: the bar is indeterminate there, and a build shows makepkg's
 * current stage ("Starting build()...") instead. upgradeAll() gives the
 * repository upgrade the first RepoUpgradeShare percent and the AUR part the
 * rest. Like ProgressTracker, the value never goes back and stays below 100.
 *
 * Pure: AurPipelineBackend calls the stage functions, and sends state() on.
 */
class AurProgress
{
public:
    using State = ProgressTracker::State;

    // Relative weights of the segments of a plan. A build usually takes far
    // longer than installing its result; the weights only decide where the
    // bar stands between steps.
    static constexpr int ResolveWeight = 1;
    static constexpr int RepoDepsWeight = 2;
    static constexpr int BuildWeight = 6;
    static constexpr int InstallBuiltWeight = 1;
    // upgradeAll(): percent of the bar for pacman -Syu.
    static constexpr int RepoUpgradeShare = 50;

    // A new operation: install() or upgradeAll().
    void startInstall();
    void startUpgrade();

    void upgradingRepositories();
    void checkingUpdates();
    void resolving(const QStringList& targets);
    void fetching(const QString& pkgbase);
    // The plan is complete: the AUR bases in build order.
    void planned(bool hasRepoDependencies, const QStringList& pkgbases);
    // index into the planned bases.
    void reviewing(int index);
    void installingRepoDependencies();
    void building(int index);
    // A line of makepkg's output while building; its "==> " stage lines
    // become the detail text.
    void buildOutput(const QString& line);
    void installingBuilt(int index);
    // A progress report of the current helper operation.
    void helperProgress(const OperationProgress& progress);

    [[nodiscard]] const State& state() const { return m_state; }

    // makepkg's stage message in `line` ("==> Starting build()..." gives
    // "Starting build()..."), or an empty string for other lines, warnings
    // and errors.
    [[nodiscard]] static QString makepkgStage(const QString& line);

private:
    enum class Stage
    {
        Idle,
        UpgradingRepositories,
        CheckingUpdates,
        Resolving,
        Fetching,
        Reviewing,
        InstallingRepoDependencies,
        Building,
        InstallingBuilt,
    };

    void enter(Stage stage, int index = 0);
    void update();
    [[nodiscard]] int computeValue() const;
    [[nodiscard]] QString computeText() const;
    [[nodiscard]] QString stepText() const;
    [[nodiscard]] QString baseName() const;

    Stage m_stage = Stage::Idle;
    bool m_upgrade = false;
    bool m_planned = false;
    bool m_hasRepoDependencies = false;
    QStringList m_bases;
    QStringList m_targets;
    QString m_fetching;
    int m_index = 0;
    // The current helper operation's last report, if any.
    bool m_hasHelperProgress = false;
    OperationProgress m_helperProgress;
    // makepkg's current stage.
    QString m_buildStage;
    int m_highest = -1;
    State m_state;
};

#endif  // AUR_PROGRESS_H
