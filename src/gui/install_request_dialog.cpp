#include "install_request_dialog.h"

#include "../core/alpm_wrapper.h"
#include "../core/package_manager.h"
#include "../core/partial_upgrade.h"
#include "../utils/logging.h"
#include "failure_explanation.h"
#include "operation_log_view.h"
#include "plain_text_log.h"
#include "progress_view.h"
#include "transaction_preview_dialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>

InstallRequestDialog::InstallRequestDialog(const QStringList& packages, QWidget* parent)
    : QDialog(parent)
    , m_requested(packages)
    , m_statusLabel(new QLabel(this))
    , m_missingLabel(new QLabel(this))
    , m_progressBar(new QProgressBar(this))
    , m_progressLabel(new QLabel(this))
    , m_failureExplanation(new FailureExplanation(this))
    , m_logView(new OperationLogView(this))
    , m_logButton(new QPushButton(tr("Show Log"), this))
    , m_settingsButton(new QPushButton(tr("Open Settings"), this))
    , m_closeButton(new QPushButton(tr("Close"), this))
    , m_lookup(new QFutureWatcher<Lookup>(this))
{
    setWindowTitle(tr("Install Packages"));
    setWindowModality(Qt::WindowModal);
    resize(640, 220);

    auto* layout = new QVBoxLayout(this);

    // Package names come from another program: always plain text.
    m_statusLabel->setTextFormat(Qt::PlainText);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setText(tr("Looking up %1...").arg(packages.join(QStringLiteral(", "))));
    layout->addWidget(m_statusLabel);

    m_missingLabel->setTextFormat(Qt::PlainText);
    m_missingLabel->setWordWrap(true);
    m_missingLabel->hide();
    layout->addWidget(m_missingLabel);

    m_progressLabel->setTextFormat(Qt::PlainText);
    m_progressLabel->setAlignment(Qt::AlignCenter);
    m_progressLabel->hide();
    layout->addWidget(m_progressLabel);
    m_progressBar->setTextVisible(true);
    m_progressBar->setFormat(QStringLiteral("%p%"));
    m_progressBar->hide();
    layout->addWidget(m_progressBar);

    layout->addWidget(m_failureExplanation);
    m_logView->setMaximumLogHeight(220);
    m_logView->hide();
    layout->addWidget(m_logView, 1);

    auto* buttons = new QHBoxLayout();
    m_logButton->setProperty("class", "link-button");
    m_logButton->hide();
    buttons->addWidget(m_logButton);
    buttons->addStretch();
    m_settingsButton->hide();
    buttons->addWidget(m_settingsButton);
    buttons->addWidget(m_closeButton);
    layout->addLayout(buttons);

    connect(m_logButton, &QPushButton::clicked, this, &InstallRequestDialog::showLog);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_settingsButton,
            &QPushButton::clicked,
            this,
            [this]()
            {
                emit settingsRequested();
                accept();
            });

    auto& manager = PackageManager::instance();
    connect(&manager, &PackageManager::operationStarted, this, &InstallRequestDialog::onOperationStarted);
    connect(&manager, &PackageManager::operationOutput, this, &InstallRequestDialog::onOperationOutput);
    connect(&manager, &PackageManager::operationProgress, this, &InstallRequestDialog::onOperationProgress);
    connect(&manager, &PackageManager::operationCompleted, this, &InstallRequestDialog::onOperationCompleted);
    connect(&manager, &PackageManager::operationError, this, &InstallRequestDialog::onOperationError);

    // libalpm blocks while it reads the databases: off the GUI thread. The
    // worker only touches AlpmWrapper.
    connect(m_lookup, &QFutureWatcher<Lookup>::finished, this, &InstallRequestDialog::onLookupDone);
    m_lookup->setFuture(QtConcurrent::run(
        [packages]()
        {
            Lookup lookup;
            auto& alpm = AlpmWrapper::instance();
            for (const QString& name : packages)
            {
                // By name, then by provides, like pacman -S name.
                (alpm.findSyncSatisfier(name).isEmpty() ? lookup.missing : lookup.found).append(name);
            }
            lookup.updates = alpm.getAvailableUpdates();
            return lookup;
        }));
}

void InstallRequestDialog::reject()
{
    // Not while pacman runs; the log and the result stay available.
    if (m_running)
    {
        return;
    }
    QDialog::reject();
}

void InstallRequestDialog::onLookupDone()
{
    const Lookup lookup = m_lookup->result();
    m_found = lookup.found;

    if (!lookup.missing.isEmpty())
    {
        spdlog::info("Install request: not in any repository: {}", lookup.missing.join(' ').toStdString());
        m_missingLabel->setText(
            tr("Not found in the enabled repositories, left out: %1").arg(lookup.missing.join(QStringLiteral(", "))));
        m_missingLabel->show();
    }
    if (m_found.isEmpty())
    {
        // Some drivers (e.g. the legacy NVIDIA ones) come from Chaotic-AUR.
        m_settingsButton->show();
        finish(tr("Nothing was installed: no enabled repository has these packages. If they come from a repository "
                  "that is turned off, such as Chaotic-AUR, enable it in Settings and try again."));
        return;
    }

    // While updates are pending, installing from the newer sync databases
    // alone would be a partial upgrade: the system is updated in the same
    // transaction (pacman -Syu --needed -- packages).
    const auto plan = PartialUpgrade::planRepoInstall(m_found, lookup.updates);
    m_upgradeSystem = plan.upgradeFirst;
    spdlog::info(
        "Install request: {}{}", m_found.join(' ').toStdString(), m_upgradeSystem ? " (with the pending updates)" : "");
    openPreview();
}

void InstallRequestDialog::openPreview()
{
    m_statusLabel->setText(tr("Review the changes to install %1.").arg(m_found.join(QStringLiteral(", "))));

    InstallPreviewRequest request;
    request.targets = m_found;
    request.upgradeSystem = m_upgradeSystem;
    request.needed = true;
    request.removeConflicts = true;

    auto* preview = new TransactionPreviewDialog(request, this);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    m_preview = preview;
    connect(preview, &QDialog::accepted, this, [this, preview]() { start(preview->conflictRemovals()); });
    connect(preview, &QDialog::rejected, this, [this]() { finish(tr("Cancelled. Nothing was installed.")); });
    preview->open();
}

void InstallRequestDialog::start(const QStringList& conflictRemovals)
{
    if (PackageManager::instance().isOperationRunning())
    {
        finish(tr("Another operation is running. Nothing was installed; try again once it has finished."));
        return;
    }
    m_running = true;
    m_closeButton->setEnabled(false);
    PackageManager::instance().installRepoPackages(m_found, m_upgradeSystem, conflictRemovals);
}

void InstallRequestDialog::finish(const QString& status)
{
    m_running = false;
    m_busy = false;
    m_statusLabel->setText(status);
    m_closeButton->setEnabled(true);
    m_closeButton->setDefault(true);
}

void InstallRequestDialog::showLog()
{
    m_logView->setVisible(!m_logView->isVisible());
    m_logButton->setText(m_logView->isVisible() ? tr("Hide Log") : tr("Show Log"));
}

void InstallRequestDialog::onOperationStarted(const QString& message)
{
    if (!m_running)
    {
        return;
    }
    m_failureExplanation->reset();
    m_logView->clear();
    m_progress.start(message);
    showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    m_statusLabel->setText(message);
    m_progressLabel->show();
    m_progressBar->show();
    m_logButton->show();
}

void InstallRequestDialog::onOperationOutput(const QString& output)
{
    if (!m_running || output.trimmed().isEmpty())
    {
        return;
    }
    m_failureExplanation->addOutput(output);
    appendPlainText(m_logView, output.trimmed());
    if (m_progress.onOutput(output))
    {
        showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    }
}

void InstallRequestDialog::onOperationProgress(const OperationProgress& progress)
{
    if (m_running && m_progress.onProgress(progress))
    {
        showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    }
}

void InstallRequestDialog::onOperationCompleted(bool success, const QString& message)
{
    if (!m_running)
    {
        return;
    }
    // Later queries see the change.
    AlpmWrapper::instance().release();
    AlpmWrapper::instance().initialize();
    m_progressLabel->hide();
    m_progressBar->hide();

    if (success)
    {
        finish(tr("Installed: %1.").arg(m_found.join(QStringLiteral(", "))));
        return;
    }
    finish(tr("The installation failed."));
    if (!m_failureExplanation->showFailure(message))
    {
        appendPlainText(m_logView, message);
    }
    if (!m_logView->isVisible())
    {
        showLog();
    }
}

void InstallRequestDialog::onOperationError(const QString& error)
{
    if (!m_running)
    {
        return;
    }
    m_progressLabel->hide();
    m_progressBar->hide();
    finish(tr("Nothing was installed: %1").arg(error));
}
