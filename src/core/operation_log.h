#ifndef OPERATION_LOG_H
#define OPERATION_LOG_H

#include <QString>
#include <QStringList>

/**
 * @brief The output of package operations, for a log view.
 *
 * A view shows only its newest lines and appends in batches: output comes in
 * bursts (a pacman -Syu or a compiler prints thousands of lines), and adding
 * every line to a text widget as it arrives re-lays it out each time. This
 * keeps every line (up to maxLines, for "Save Log...") and the lines the view
 * has not shown yet, which it takes with takePending().
 *
 * Each append() ends its own line(s), as each operationOutput() chunk is one
 * or more complete lines: the text is split at '\n', a '\r' inside a line
 * redraws it (only the text after the last one is kept, as a terminal would
 * show it), trailing whitespace is dropped and blank lines are skipped.
 * Pure Qt Core, so unit-tested.
 */
class OperationLog
{
public:
    // Far more than any operation prints (a full upgrade with hooks is a few
    // thousand lines); bounds memory if a build loops printing.
    static constexpr qsizetype DefaultMaxLines = 200000;

    explicit OperationLog(qsizetype maxLines = DefaultMaxLines);

    void append(const QString& text);
    void clear();

    // The lines appended since the last call, oldest first; at most the
    // newest `limit` of them (a view never shows more), all if limit < 0.
    [[nodiscard]] QStringList takePending(qsizetype limit = -1);
    [[nodiscard]] bool hasPending() const { return !m_pending.isEmpty(); }

    // Every kept line, oldest first.
    [[nodiscard]] const QStringList& lines() const { return m_lines; }
    // Lines dropped from the start because there were more than maxLines.
    [[nodiscard]] qsizetype droppedLines() const { return m_dropped; }
    [[nodiscard]] bool isEmpty() const { return m_lines.isEmpty() && m_dropped == 0; }
    // lines() joined with '\n' and ending with one, after a note saying how
    // many lines were dropped, if any. For saving or copying the whole log.
    [[nodiscard]] QString text() const;

    // The lines `text` adds, as described above.
    [[nodiscard]] static QStringList splitLines(const QString& text);

private:
    qsizetype m_maxLines;
    QStringList m_lines;
    QStringList m_pending;
    qsizetype m_dropped = 0;
};

#endif  // OPERATION_LOG_H
