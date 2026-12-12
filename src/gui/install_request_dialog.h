#ifndef INSTALL_REQUEST_DIALOG_H
#define INSTALL_REQUEST_DIALOG_H

#include "../core/operation_progress.h"
#include "../core/progress_tracker.h"
#include "../utils/types.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QPointer>
#include <QStringList>
#include <QVector>

class FailureExplanation;
class OperationLogView;
class QLabel;
class QProgressBar;
class QPushButton;
class TransactionPreviewDialog;

/**
 * @brief Installs the repository packages of `explorer --install <pkg>...`,
 * e.g. the drivers picked on archer's "Hardware and Drivers" page.
 *
 * 1. Looks the names up in the sync databases (by name or provides, as
 *    pacman -S does) and checks for pending updates, on a worker thread.
 *    Names no enabled repository has are listed and left out; if none is
 *    left, nothing starts and the Settings tab is offered (Chaotic-AUR).
 * 2. Opens the transaction preview for the rest: --needed (installed and up
 *    to date: left alone), conflict removals to confirm, and, while updates
 *    are pending, the system update in the same transaction (-Syu, never a
 *    partial upgrade).
 * 3. On Continue: PackageManager::installRepoPackages() with what the user
 *    confirmed, showing progress, the log and the failure explanation.
 *
 * Memory: widgets and the watcher are Qt children.
 */
class InstallRequestDialog : public QDialog
{
    Q_OBJECT

public:
    explicit InstallRequestDialog(const QStringList& packages, QWidget* parent = nullptr);
    ~InstallRequestDialog() override = default;

    // From the lookup until the operation has finished: a new request has
    // to wait.
    [[nodiscard]] bool isBusy() const { return m_busy; }

signals:
    // "Open Settings" (to enable a repository such as Chaotic-AUR).
    void settingsRequested();

protected:
    void reject() override;

private:
    struct Lookup
    {
        QStringList found;
        QStringList missing;
        QVector<UpdateInfo> updates;
    };

    void onLookupDone();
    void openPreview();
    void start(const QStringList& conflictRemovals);
    void finish(const QString& status);
    void showLog();

    void onOperationStarted(const QString& message);
    void onOperationOutput(const QString& output);
    void onOperationProgress(const OperationProgress& progress);
    void onOperationCompleted(bool success, const QString& message);
    void onOperationError(const QString& error);

    QStringList m_requested;
    QStringList m_found;
    bool m_upgradeSystem = false;
    bool m_busy = true;
    // True while our operation runs (PackageManager's signals are global).
    bool m_running = false;

    QLabel* m_statusLabel = nullptr;
    QLabel* m_missingLabel = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;
    FailureExplanation* m_failureExplanation = nullptr;
    OperationLogView* m_logView = nullptr;
    QPushButton* m_logButton = nullptr;
    QPushButton* m_settingsButton = nullptr;
    QPushButton* m_closeButton = nullptr;
    QFutureWatcher<Lookup>* m_lookup = nullptr;
    QPointer<TransactionPreviewDialog> m_preview;
    ProgressTracker m_progress;
};

#endif  // INSTALL_REQUEST_DIALOG_H
