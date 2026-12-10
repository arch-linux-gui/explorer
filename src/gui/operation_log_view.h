#ifndef OPERATION_LOG_VIEW_H
#define OPERATION_LOG_VIEW_H

#include "../core/operation_log.h"

#include <QString>
#include <QWidget>

class QPlainTextEdit;
class QPushButton;
class QTimer;

/**
 * @brief The operation log of a page: the newest output lines, and buttons to
 * copy or save the whole log.
 *
 * Shows at most MaxVisibleLines lines (QPlainTextEdit::setMaximumBlockCount
 * drops the oldest); the OperationLog behind it keeps every line for
 * "Copy Log" and "Save Log...". Output is collected and added every
 * FlushIntervalMs as one block of text, not line by line. It scrolls to the
 * newest line only if the view was already at the bottom, so reading
 * earlier output while an operation runs is not interrupted.
 * Text is always plain (AUR builds print what they like).
 *
 * Memory Management:
 * - Child widgets and the timer use Qt parent-child ownership (raw pointers
 *   are non-owning).
 */
class OperationLogView : public QWidget
{
    Q_OBJECT

public:
    static constexpr int MaxVisibleLines = 5000;
    static constexpr int FlushIntervalMs = 100;

    explicit OperationLogView(QWidget* parent = nullptr);
    ~OperationLogView() override = default;

    // One or more lines (see OperationLog::append).
    void appendOutput(const QString& text);
    void clear();
    // The text area's maximum height (the buttons are below it).
    void setMaximumLogHeight(int height);

private:
    void flush();
    void copyLog();
    void saveLog();
    void updateButtons();

    OperationLog m_log;
    QPlainTextEdit* m_view = nullptr;
    QPushButton* m_copyButton = nullptr;
    QPushButton* m_saveButton = nullptr;
    QTimer* m_flushTimer = nullptr;
};

#endif  // OPERATION_LOG_VIEW_H
