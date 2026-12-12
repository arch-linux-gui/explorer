#ifndef TRANSACTION_PREVIEW_DIALOG_H
#define TRANSACTION_PREVIEW_DIALOG_H

#include "../core/transaction_preview.h"
#include <QDialog>
#include <QFutureWatcher>
#include <QStringList>

class QCheckBox;
class QFrame;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

/**
 * @brief Shows what libalpm will do for a repository install or a removal
 * (AlpmWrapper::previewInstall/previewRemove, computed on a worker thread)
 * and asks to continue.
 *
 * Use open(): accepted() means "Continue", rejected() means cancelled. If
 * pacman would refuse the operation, only Close is offered; if the preview
 * could not be computed, the user may still continue.
 *
 * Installs are previewed with conflict removals (InstallPreviewRequest::
 * removeConflicts): if the packages to install conflict with installed
 * ones, those are listed under "Will be removed", and Continue ("Remove and
 * Install") stays disabled until the user ticks that they want them removed.
 * conflictRemovals() then says what was confirmed, for
 * PackageManager::installRepoPackages(); the helper checks it again.
 *
 * Memory Management:
 * - Widgets and the watcher use Qt parent-child ownership (raw pointers are
 *   non-owning). The worker only touches AlpmWrapper, never the dialog, so
 *   closing the dialog while it runs is safe.
 */
class TransactionPreviewDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Operation
    {
        Install,
        Remove,
        ForceRemove,
    };

    // Operation::Install previews {targets} with removeConflicts.
    TransactionPreviewDialog(Operation operation, const QStringList& targets, QWidget* parent = nullptr);
    // An install as the request describes it (--needed, -Syu, conflicts).
    explicit TransactionPreviewDialog(const InstallPreviewRequest& request, QWidget* parent = nullptr);
    ~TransactionPreviewDialog() override = default;

    // After accepted(): the installed packages the user agreed to remove
    // because they conflict (empty if none, or if the preview failed).
    [[nodiscard]] QStringList conflictRemovals() const { return m_conflictRemovals; }

private:
    TransactionPreviewDialog(Operation operation, const InstallPreviewRequest& request, QWidget* parent);

    void onPreviewReady();
    void fillTable(const TransactionPreview& preview);
    void showConflictRemovals(const TransactionPreview& preview);

    Operation m_operation;
    bool m_upgradeSystem = false;
    QStringList m_conflictRemovals;
    QLabel* m_summaryLabel = nullptr;
    // "Will be removed: ..." and its confirmation, for conflict removals.
    QFrame* m_conflictBox = nullptr;
    QLabel* m_conflictLabel = nullptr;
    QCheckBox* m_conflictConfirm = nullptr;
    QTableWidget* m_table = nullptr;
    QPlainTextEdit* m_messages = nullptr;
    QPushButton* m_continueButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QFutureWatcher<TransactionPreview>* m_watcher = nullptr;
};

#endif  // TRANSACTION_PREVIEW_DIALOG_H
