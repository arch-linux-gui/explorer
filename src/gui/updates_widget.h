#ifndef UPDATES_WIDGET_H
#define UPDATES_WIDGET_H

#include "../core/combined_request.h"
#include "../core/operation_progress.h"
#include "../core/progress_tracker.h"
#include "../utils/types.h"
#include "operation_log_view.h"
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

class AurHelper;
class FailureExplanation;
class UpdateItem;

/**
 * @brief Widget for displaying and managing package updates.
 *
 * Memory Management:
 * - All Qt widget members use Qt parent-child ownership (raw pointers are non-owning)
 * - UpdateItem widgets are dynamically created/destroyed in displayUpdates/clearUpdates
 * - m_repoScanWatcher (Qt child) watches the libalpm part of a check, which
 *   runs on the global thread pool and captures nothing of this widget; its
 *   result is applied on the GUI thread via the watcher's finished signal.
 * - m_aurHelper (Qt child) does the AUR part asynchronously.
 * - A new check starts a new CombinedRequest generation and cancels the AUR
 *   request of the previous one, so a stale answer is never shown.
 */
class UpdatesWidget : public QWidget
{
    Q_OBJECT

public:
    explicit UpdatesWidget(QWidget* parent = nullptr);
    ~UpdatesWidget() override = default;

    void checkForUpdates();

private:
    // Result of the libalpm part of a check, computed on a worker thread.
    struct RepoScan
    {
        quint64 generation = 0;
        QVector<UpdateInfo> updates;
        QVector<PackageInfo> foreignPackages;  // for the AUR part
    };

    void setupUi();
    void onRepoScanFinished();
    void onAurUpdatesChecked(quint64 requestId, const QVector<UpdateInfo>& updates);
    void onAurUpdatesFailed(quint64 requestId, const QString& message);
    void applyCheckResults();
    void displayUpdates(const QVector<UpdateInfo>& updates);
    void clearUpdates();
    void filterUpdates(const QString& searchText);
    QString formatSize(qint64 bytes);
    void showProgress(const QString& message);
    void hideProgress();
    void toggleLogViewer();

    // Qt parent-child managed widgets (non-owning pointers)
    QLineEdit* m_searchInput = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    QWidget* m_contentWidget = nullptr;
    QVBoxLayout* m_contentLayout = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_countLabel = nullptr;
    QPushButton* m_updateAllButton = nullptr;
    QPushButton* m_checkButton = nullptr;
    // Shown while an AUR-inclusive upgrade runs.
    QPushButton* m_cancelButton = nullptr;

    // Progress bar and log viewer (Qt parent-child managed)
    QWidget* m_progressWidget = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;
    QPushButton* m_toggleLogButton = nullptr;
    QWidget* m_logWidget = nullptr;
    OperationLogView* m_logViewer = nullptr;
    bool m_logVisible = false;
    // Why the last operation failed, above the log.
    FailureExplanation* m_failureExplanation = nullptr;
    // What the progress label and bar show.
    ProgressTracker m_progress;

    QVector<UpdateInfo> m_updates;
    QVector<UpdateInfo> m_filteredUpdates;

    QFutureWatcher<RepoScan>* m_repoScanWatcher = nullptr;
    AurHelper* m_aurHelper = nullptr;
    CombinedRequest<UpdateInfo> m_check;
    quint64 m_aurRequestId = 0;  // 0: no AUR request in flight

private slots:
    void onUpdateAll();
    void onUpdateSingle(const UpdateInfo& info);
    void onSearchTextChanged(const QString& text);
    void onOperationStarted(const QString& message);
    void onOperationOutput(const QString& output);
    void onOperationProgress(const OperationProgress& progress);
    void onOperationStatus(const QString& text, int percent);
    void onOperationCompleted(bool success, const QString& message);
    void onOperationError(const QString& error);
};

#endif  // UPDATES_WIDGET_H
