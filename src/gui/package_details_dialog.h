#ifndef PACKAGE_DETAILS_DIALOG_H
#define PACKAGE_DETAILS_DIALOG_H

#include "../core/operation_progress.h"
#include "../core/package_commands.h"
#include "../core/progress_tracker.h"
#include "../utils/types.h"
#include "operation_log_view.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTextEdit>
#include <QVector>

/**
 * @brief Dialog showing detailed package information and actions.
 * 
 * Memory Management:
 * - All Qt widget members use Qt parent-child ownership (raw pointers are non-owning)
 */
class FailureExplanation;

class PackageDetailsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PackageDetailsDialog(const PackageInfo& info, QWidget* parent = nullptr);
    ~PackageDetailsDialog() override = default;

private:
    void setupUi();
    void updateButtonStates();
    void checkInstallStatus();
    void showProgress(const QString& message);
    void hideProgress();
    void toggleLogViewer();
    QString findDesktopFile() const;
    bool verifyDesktopFile(const QString& desktopFilePath, const QStringList& nameVariants) const;
    void launchApplication();
    [[nodiscard]] bool confirmForceRemove();
    // Repository install: transaction preview, then startInstall() with the
    // conflicting packages the user agreed to remove there (if any).
    void previewInstall();
    void startInstall(const QStringList& conflictRemovals = { });
    // Removal: transaction preview, then startUninstall(mode).
    void previewRemove(PackageCommands::RemoveMode mode);
    void startUninstall(PackageCommands::RemoveMode mode);

    PackageInfo m_info;
    bool m_isInstalled = false;

    // Qt parent-child managed widgets (non-owning pointers)
    QLabel* m_nameLabel = nullptr;
    QLabel* m_versionLabel = nullptr;
    QLabel* m_repositoryLabel = nullptr;
    QLabel* m_maintainerLabel = nullptr;
    QLabel* m_urlLabel = nullptr;
    QTextEdit* m_descriptionText = nullptr;
    QTextEdit* m_dependenciesText = nullptr;
    QLabel* m_lastUpdatedLabel = nullptr;

    QPushButton* m_installButton = nullptr;
    QPushButton* m_uninstallButton = nullptr;
    QPushButton* m_launchButton = nullptr;
    QPushButton* m_closeButton = nullptr;
    // Shown while an AUR build runs.
    QPushButton* m_cancelAurButton = nullptr;

    QLabel* m_statusBadge = nullptr;

    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;
    QWidget* m_progressWidget = nullptr;

    // Log viewer (Qt parent-child managed)
    OperationLogView* m_logViewer = nullptr;
    QPushButton* m_toggleLogButton = nullptr;
    QWidget* m_logWidget = nullptr;
    bool m_logVisible = false;
    // Why the last operation failed, above the log.
    FailureExplanation* m_failureExplanation = nullptr;

    // Pending-update check for the partial-upgrade guardrail.
    QFutureWatcher<QVector<UpdateInfo>>* m_updatesWatcher = nullptr;

    // What the progress label and bar show.
    ProgressTracker m_progress;

private slots:
    void onInstall();
    void onPendingUpdatesChecked();
    void onUninstall();
    void onOperationStarted(const QString& message);
    void onOperationOutput(const QString& output);
    void onOperationProgress(const OperationProgress& progress);
    void onOperationStatus(const QString& text, int percent);
    void onOperationCompleted(bool success, const QString& message);
    void onOperationError(const QString& error);
};

#endif  // PACKAGE_DETAILS_DIALOG_H
