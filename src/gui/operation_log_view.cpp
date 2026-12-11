#include "operation_log_view.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

OperationLogView::OperationLogView(QWidget* parent)
    : QWidget(parent)
    , m_view(new QPlainTextEdit(this))
    , m_copyButton(new QPushButton(tr("Copy Log"), this))
    , m_saveButton(new QPushButton(tr("Save Log..."), this))
    , m_flushTimer(new QTimer(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    m_view->setReadOnly(true);
    m_view->setMaximumBlockCount(MaxVisibleLines);
    m_view->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_view->setObjectName("log-viewer");
    layout->addWidget(m_view);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    m_copyButton->setProperty("class", "link-button");
    m_copyButton->setToolTip(tr("Copy the whole log of the last operation"));
    buttons->addWidget(m_copyButton);
    m_saveButton->setProperty("class", "link-button");
    m_saveButton->setToolTip(tr("Save the whole log of the last operation to a file"));
    buttons->addWidget(m_saveButton);
    layout->addLayout(buttons);

    m_flushTimer->setSingleShot(true);
    m_flushTimer->setInterval(FlushIntervalMs);
    connect(m_flushTimer, &QTimer::timeout, this, &OperationLogView::flush);
    connect(m_copyButton, &QPushButton::clicked, this, &OperationLogView::copyLog);
    connect(m_saveButton, &QPushButton::clicked, this, &OperationLogView::saveLog);
    updateButtons();
}

void OperationLogView::appendOutput(const QString& text)
{
    m_log.append(text);
    if (m_log.hasPending() && !m_flushTimer->isActive())
    {
        m_flushTimer->start();
    }
}

void OperationLogView::clear()
{
    m_flushTimer->stop();
    m_log.clear();
    m_view->clear();
    updateButtons();
}

void OperationLogView::setMaximumLogHeight(int height)
{
    m_view->setMaximumHeight(height);
}

void OperationLogView::flush()
{
    const QStringList lines = m_log.takePending(MaxVisibleLines);
    if (lines.isEmpty())
    {
        return;
    }
    QScrollBar* scrollBar = m_view->verticalScrollBar();
    const bool atBottom = scrollBar->value() >= scrollBar->maximum();
    const int scrollValue = scrollBar->value();

    // One insertion per batch. appendPlainText() never interprets HTML.
    m_view->appendPlainText(lines.join(QLatin1Char('\n')));

    if (atBottom)
    {
        scrollBar->setValue(scrollBar->maximum());
    }
    else
    {
        // appendPlainText() may scroll; keep the user's place (it shifts
        // only when the oldest lines are dropped).
        scrollBar->setValue(scrollValue);
    }
    updateButtons();
}

void OperationLogView::copyLog()
{
    QApplication::clipboard()->setText(m_log.text());
}

void OperationLogView::saveLog()
{
    const QString name = QStringLiteral("explorer-%1.log")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    QString directory = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (directory.isEmpty())
    {
        directory = QDir::homePath();
    }

    // Not the static getSaveFileName(): no nested event loop.
    auto* dialog = new QFileDialog(this, tr("Save Log"), QDir(directory).filePath(name), tr("Log files (*.log *.txt)"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setFileMode(QFileDialog::AnyFile);
    // Saved now, so the file holds the log as it was when the user asked.
    const QString text = m_log.text();
    connect(dialog,
            &QFileDialog::fileSelected,
            this,
            [this, text](const QString& path)
            {
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly | QIODevice::Text) || file.write(text.toUtf8()) < 0
                    || !file.commit())
                {
                    auto* box = new QMessageBox(QMessageBox::Warning,
                                                tr("Save Log"),
                                                tr("Could not save the log to %1: %2").arg(path, file.errorString()),
                                                QMessageBox::Ok,
                                                this);
                    box->setTextFormat(Qt::PlainText);
                    box->setAttribute(Qt::WA_DeleteOnClose);
                    box->open();
                }
            });
    dialog->open();
}

void OperationLogView::updateButtons()
{
    const bool hasText = !m_log.isEmpty();
    m_copyButton->setEnabled(hasText);
    m_saveButton->setEnabled(hasText);
}
