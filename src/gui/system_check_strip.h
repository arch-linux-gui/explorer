#ifndef SYSTEM_CHECK_STRIP_H
#define SYSTEM_CHECK_STRIP_H

#include "../core/helper_client.h"
#include "../core/system_checks.h"

#include <QElapsedTimer>
#include <QFrame>
#include <QFutureWatcher>
#include <QList>

class QLabel;
class QPushButton;
class QToolButton;
class QTimer;
class StatusIcon;

/**
 * @brief The status strip below the menu bar: one row per system check
 * (SystemChecks), with a spinner, tick or warning, the result, and a button
 * that fixes it where Explorer can.
 *
 * Runs the checks at startup, after every package operation (PackageManager)
 * and every operation of its own, on window activation when the last run is
 * more than five minutes old, every few seconds while a lock is held or the
 * keyring is being prepared, and when recheck() is called. File reads run on
 * the thread pool and the systemd query is asynchronous, so the GUI thread
 * never waits. Results go to ActionGate, which disables package actions
 * while a check blocks them. The strip hides itself a few seconds after
 * every check passes, and can be dismissed when nothing blocks.
 *
 * Fixes: "Set up keys" (explorer-helper InitializeKeyring), "Remove stale
 * lock" (RemoveStaleLock), "Update system" (PackageManager's pacman -Syu)
 * and "Open mirror settings" (starts Archer).
 */
class SystemCheckStrip : public QFrame
{
    Q_OBJECT

public:
    explicit SystemCheckStrip(QWidget* parent = nullptr);
    // `paths`: where pacman's files are (tests use a temporary tree).
    SystemCheckStrip(const SystemChecks::Paths& paths, QWidget* parent);
    ~SystemCheckStrip() override = default;

    // Runs the checks again (once more after a run in progress).
    void recheck();
    // "Set up keys": explorer-helper InitializeKeyring. Also what a failed
    // operation's "Set Up Keys" button runs (PackageManager::keyringSetupRequested).
    void setUpKeys();

signals:
    // "Update system" started the upgrade; its progress is on the Updates page.
    void systemUpdateStarted();

private:
    struct Row
    {
        QWidget* widget = nullptr;
        StatusIcon* icon = nullptr;
        QLabel* text = nullptr;
        QPushButton* button = nullptr;
        SystemChecks::Action action = SystemChecks::Action::None;
    };

    void setupUi();
    void startRun();
    void finishRunIfDone();
    void showResults();
    void updateVisibility();
    void onRowButton(int row);

    void removeStaleLock();
    void updateSystem();
    void openMirrorSettings();

    void onHelperStarted(HelperClient::RequestId request, const QString& operationId);
    void onHelperFinished(const QString& operationId, bool success, const QString& message);
    void
    onHelperRequestFailed(HelperClient::RequestId request, HelperClient::RequestError error, const QString& message);
    void onStaleLockChecked(HelperClient::RequestId request, bool removed);

    [[nodiscard]] static QString buttonText(SystemChecks::Action action);

    SystemChecks::Paths m_paths;
    QList<Row> m_rows;  // in SystemChecks::Check order
    QToolButton* m_dismissButton = nullptr;
    QTimer* m_hideTimer = nullptr;
    QTimer* m_pollTimer = nullptr;
    HelperClient* m_helper = nullptr;
    QFutureWatcher<SystemChecks::Snapshot>* m_snapshotWatcher = nullptr;

    QList<SystemChecks::Result> m_results;
    // The run in progress: both halves arrive in any order.
    quint64 m_generation = 0;
    bool m_running = false;
    bool m_rerunRequested = false;
    bool m_snapshotReady = false;
    bool m_unitReady = false;
    SystemdUnit::State m_pacmanInit = SystemdUnit::State::NotFound;
    QElapsedTimer m_lastRun;
    bool m_dismissed = false;

    // Our own helper calls.
    HelperClient::RequestId m_keyringRequest = 0;
    QString m_keyringOperation;
    HelperClient::RequestId m_lockRequest = 0;
};

#endif  // SYSTEM_CHECK_STRIP_H
