#ifndef PLAIN_TEXT_LOG_H
#define PLAIN_TEXT_LOG_H

#include "operation_log_view.h"

#include <QString>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>

// Appends `text` as a new paragraph of plain text. QTextEdit::append() would
// render anything that looks like HTML, and operation output includes text
// from the AUR (makepkg runs the PKGBUILD, which prints what it likes).
// Trailing line breaks are dropped.
inline void appendPlainText(QTextEdit* view, QString text)
{
    while (text.endsWith('\n') || text.endsWith('\r'))
    {
        text.chop(1);
    }
    QTextCursor cursor(view->document());
    cursor.movePosition(QTextCursor::End);
    if (!view->document()->isEmpty())
    {
        cursor.insertBlock();
    }
    cursor.insertText(text);
}

// The same for an operation log view, which batches and caps what it shows.
inline void appendPlainText(OperationLogView* view, const QString& text)
{
    view->appendOutput(text);
}

#endif  // PLAIN_TEXT_LOG_H
