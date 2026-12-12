#include "transaction_preview_dialog.h"
#include "../core/alpm_wrapper.h"
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace
{

enum Column
{
    PackageColumn,
    ActionColumn,
    VersionColumn,
    RepositoryColumn,
    DownloadColumn,
    SizeColumn,
    ColumnCount,
};

QTableWidgetItem* item(const QString& text, Qt::Alignment alignment = Qt::AlignLeft | Qt::AlignVCenter)
{
    // QTableWidgetItem text is never interpreted as rich text.
    auto* cell = new QTableWidgetItem(text);
    cell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    cell->setTextAlignment(alignment);
    return cell;
}

}  // namespace

namespace
{

InstallPreviewRequest installOf(const QStringList& targets)
{
    InstallPreviewRequest request;
    request.targets = targets;
    request.removeConflicts = true;
    return request;
}

}  // namespace

TransactionPreviewDialog::TransactionPreviewDialog(Operation operation, const QStringList& targets, QWidget* parent)
    : TransactionPreviewDialog(operation, installOf(targets), parent)
{
}

TransactionPreviewDialog::TransactionPreviewDialog(const InstallPreviewRequest& request, QWidget* parent)
    : TransactionPreviewDialog(Operation::Install, request, parent)
{
}

TransactionPreviewDialog::TransactionPreviewDialog(Operation operation,
                                                   const InstallPreviewRequest& request,
                                                   QWidget* parent)
    : QDialog(parent)
    , m_operation(operation)
    , m_upgradeSystem(operation == Operation::Install && request.upgradeSystem)
    , m_summaryLabel(new QLabel(this))
    , m_conflictBox(new QFrame(this))
    , m_conflictLabel(new QLabel(m_conflictBox))
    , m_conflictConfirm(new QCheckBox(m_conflictBox))
    , m_table(new QTableWidget(0, ColumnCount, this))
    , m_messages(new QPlainTextEdit(this))
    , m_continueButton(new QPushButton(tr("Continue"), this))
    , m_cancelButton(new QPushButton(tr("Cancel"), this))
    , m_watcher(new QFutureWatcher<TransactionPreview>(this))
{
    const QStringList& targets = request.targets;
    const QString names = targets.join(QStringLiteral(", "));
    switch (m_operation)
    {
    case Operation::Install:
        setWindowTitle(m_upgradeSystem ? tr("Update the System and Install %1").arg(names)
                                       : tr("Install %1").arg(names));
        break;
    case Operation::Remove:
        setWindowTitle(tr("Uninstall %1").arg(names));
        break;
    case Operation::ForceRemove:
        setWindowTitle(tr("Force Remove %1").arg(names));
        break;
    }
    setWindowModality(Qt::WindowModal);
    resize(720, 420);

    auto* layout = new QVBoxLayout(this);

    m_summaryLabel->setTextFormat(Qt::PlainText);
    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setText(tr("Working out what will change..."));
    layout->addWidget(m_summaryLabel);

    m_table->setHorizontalHeaderLabels(
        { tr("Package"), tr("Action"), tr("Version"), tr("Repository"), tr("Download"), tr("Size Change") });
    m_table->verticalHeader()->hide();
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setWordWrap(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(PackageColumn, QHeaderView::Stretch);
    m_table->hide();
    layout->addWidget(m_table, 3);

    m_conflictBox->setFrameShape(QFrame::StyledPanel);
    auto* conflictLayout = new QVBoxLayout(m_conflictBox);
    m_conflictLabel->setTextFormat(Qt::PlainText);
    m_conflictLabel->setWordWrap(true);
    conflictLayout->addWidget(m_conflictLabel);
    conflictLayout->addWidget(m_conflictConfirm);
    m_conflictBox->hide();
    layout->addWidget(m_conflictBox);

    m_messages->setReadOnly(true);
    m_messages->hide();
    layout->addWidget(m_messages, 1);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    buttons->addWidget(m_cancelButton);
    buttons->addWidget(m_continueButton);
    layout->addLayout(buttons);

    m_continueButton->setEnabled(false);
    m_continueButton->setProperty("class", m_operation == Operation::Install ? "primary-btn" : "danger-btn");
    m_cancelButton->setDefault(true);
    connect(m_continueButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_watcher, &QFutureWatcher<TransactionPreview>::finished, this, &TransactionPreviewDialog::onPreviewReady);

    connect(m_conflictConfirm,
            &QCheckBox::toggled,
            this,
            [this](bool checked)
            {
                m_continueButton->setEnabled(checked);
                m_continueButton->setDefault(checked);
            });

    const bool install = m_operation == Operation::Install;
    const bool force = m_operation == Operation::ForceRemove;
    m_watcher->setFuture(QtConcurrent::run(
        [request, install, force]()
        {
            return install ? AlpmWrapper::instance().previewInstall(request)
                           : AlpmWrapper::instance().previewRemove(request.targets, force);
        }));
}

void TransactionPreviewDialog::onPreviewReady()
{
    const TransactionPreview preview = m_watcher->result();
    QString summary = TransactionPreviewText::summary(preview);

    QStringList messages;
    for (const QString& error : preview.errors)
    {
        messages.append(QStringLiteral("- ") + error);
    }
    if (!preview.skipped.isEmpty())
    {
        if (!messages.isEmpty())
        {
            messages.append(QString());
        }
        messages.append(
            QStringLiteral("- ")
            + tr("Already installed and up to date, left alone: %1").arg(preview.skipped.join(QStringLiteral(", "))));
    }
    if (!preview.notes.isEmpty())
    {
        if (!messages.isEmpty())
        {
            messages.append(QString());
        }
        for (const QString& note : preview.notes)
        {
            messages.append(QStringLiteral("- ") + note);
        }
    }

    switch (preview.outcome)
    {
    case TransactionPreview::Outcome::Ready:
        fillTable(preview);
        if (m_upgradeSystem)
        {
            summary += QLatin1Char('\n')
                + tr("Updates are pending, so the system is updated in the same step (pacman -Syu). This list uses "
                     "the package lists on this computer; pacman refreshes them first.");
        }
        if (!preview.conflictRemovals.isEmpty())
        {
            showConflictRemovals(preview);
            break;
        }
        m_continueButton->setEnabled(true);
        m_continueButton->setDefault(true);
        m_continueButton->setFocus();
        break;
    case TransactionPreview::Outcome::WillFail:
        // pacman would refuse with the same databases: nothing to continue to.
        m_continueButton->hide();
        m_cancelButton->setText(tr("Close"));
        break;
    case TransactionPreview::Outcome::Unavailable:
        // Don't block the operation on a failed preview; pacman checks again.
        summary += QLatin1Char('\n')
            + tr("You can still continue; pacman checks everything again before changing "
                 "anything.");
        m_continueButton->setEnabled(true);
        break;
    }

    m_summaryLabel->setText(summary);
    if (!messages.isEmpty())
    {
        m_messages->setPlainText(messages.join(QLatin1Char('\n')));
        m_messages->show();
    }
}

void TransactionPreviewDialog::showConflictRemovals(const TransactionPreview& preview)
{
    m_conflictRemovals = preview.conflictRemovals;
    QStringList lines;
    for (const auto& entry : preview.removals)
    {
        if (!entry.conflictsWith.isEmpty())
        {
            lines.append(QStringLiteral("    ") + tr("%1 (conflicts with %2)").arg(entry.name, entry.conflictsWith));
        }
    }
    QString text = tr("Will be removed:") + QLatin1Char('\n') + lines.join(QLatin1Char('\n')) + QStringLiteral("\n\n")
        + tr("These installed packages conflict with the packages being installed, so they cannot stay. pacman "
             "removes them and installs the new packages in one step.");
    if (m_upgradeSystem)
    {
        text += QLatin1Char(' ')
            + tr("If the refreshed package lists would remove anything else, nothing is installed and Explorer "
                 "says so.");
    }
    m_conflictLabel->setText(text);
    m_conflictConfirm->setText(m_conflictRemovals.size() == 1
                                   ? tr("Remove %1").arg(m_conflictRemovals.first())
                                   : tr("Remove these %1 packages").arg(m_conflictRemovals.size()));
    m_conflictConfirm->setChecked(false);
    m_conflictBox->show();
    m_continueButton->setText(tr("Remove and Install"));
    m_continueButton->setProperty("class", "danger-btn");
    m_continueButton->style()->unpolish(m_continueButton);
    m_continueButton->style()->polish(m_continueButton);
    m_continueButton->setEnabled(false);
    m_conflictConfirm->setFocus();
}

void TransactionPreviewDialog::fillTable(const TransactionPreview& preview)
{
    using namespace TransactionPreviewText;

    const Qt::Alignment right = Qt::AlignRight | Qt::AlignVCenter;
    const auto addRow = [this, right](const PreviewEntry& entry, bool removal)
    {
        QString action = actionLabel(entry.action);
        if (!entry.conflictsWith.isEmpty())
        {
            action += QStringLiteral(" ") + tr("(conflicts with %1)").arg(entry.conflictsWith);
        }
        else if (!entry.target)
        {
            action += QStringLiteral(" ")
                + (removal                          ? tr("(no longer needed)")
                       : entry.oldVersion.isEmpty() ? tr("(dependency)")
                                                    : tr("(system update)"));
        }

        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, PackageColumn, item(entry.name));
        m_table->setItem(row, ActionColumn, item(action));
        m_table->setItem(row, VersionColumn, item(versionText(entry)));
        m_table->setItem(row, RepositoryColumn, item(entry.repository));
        m_table->setItem(row, DownloadColumn, item(removal ? QString() : formatSize(entry.downloadSize), right));
        m_table->setItem(row, SizeColumn, item(formatSize(entry.installedSizeDelta, true), right));
    };

    // What was asked for first, then what it pulls in.
    for (const bool targets : { true, false })
    {
        for (const auto& entry : preview.installs)
        {
            if (entry.target == targets)
            {
                addRow(entry, false);
            }
        }
        for (const auto& entry : preview.removals)
        {
            if (entry.target == targets)
            {
                addRow(entry, true);
            }
        }
    }
    m_table->setColumnHidden(DownloadColumn, preview.installs.isEmpty());
    m_table->setVisible(m_table->rowCount() > 0);
}
