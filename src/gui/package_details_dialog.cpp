#include "package_details_dialog.h"
#include "../core/alpm_wrapper.h"
#include "../core/package_manager.h"
#include "../core/partial_upgrade.h"
#include "../core/safe_link.h"
#include "../utils/logging.h"
#include "action_gate.h"
#include "failure_explanation.h"
#include "partial_upgrade_prompt.h"
#include "plain_text_log.h"
#include "progress_view.h"
#include "transaction_preview_dialog.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QTextCursor>
#include <QTextEdit>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

PackageDetailsDialog::PackageDetailsDialog(const PackageInfo& info, QWidget* parent)
    : QDialog(parent)
    , m_info(info)
    , m_nameLabel(new QLabel(this))
    , m_versionLabel(new QLabel(this))
    , m_repositoryLabel(new QLabel(this))
    , m_maintainerLabel(new QLabel(this))
    , m_urlLabel(new QLabel(this))
    , m_descriptionText(new QTextEdit(this))
    , m_dependenciesText(new QTextEdit(this))
    , m_lastUpdatedLabel(new QLabel(this))
    , m_installButton(new QPushButton("Install", this))
    , m_uninstallButton(new QPushButton("Uninstall", this))
    , m_launchButton(new QPushButton("Launch", this))
    , m_closeButton(new QPushButton("Close", this))
    , m_statusBadge(new QLabel(this))
    , m_progressBar(new QProgressBar(this))
    , m_progressLabel(new QLabel(this))
    , m_progressWidget(new QWidget(this))
    , m_logViewer(new QTextEdit(this))
    , m_toggleLogButton(new QPushButton("Show Logs", this))
    , m_logWidget(new QWidget(this))
    , m_updatesWatcher(new QFutureWatcher<QVector<UpdateInfo>>(this))
{

    setupUi();
    checkInstallStatus();
    updateButtonStates();

    // Connect to PackageManager signals
    connect(&PackageManager::instance(),
            &PackageManager::operationStarted,
            this,
            &PackageDetailsDialog::onOperationStarted);
    connect(
        &PackageManager::instance(), &PackageManager::operationOutput, this, &PackageDetailsDialog::onOperationOutput);
    connect(&PackageManager::instance(),
            &PackageManager::operationProgress,
            this,
            &PackageDetailsDialog::onOperationProgress);
    connect(&PackageManager::instance(),
            &PackageManager::operationCompleted,
            this,
            &PackageDetailsDialog::onOperationCompleted);
    connect(
        &PackageManager::instance(), &PackageManager::operationError, this, &PackageDetailsDialog::onOperationError);
    connect(m_updatesWatcher,
            &QFutureWatcher<QVector<UpdateInfo>>::finished,
            this,
            &PackageDetailsDialog::onPendingUpdatesChecked);
}

void PackageDetailsDialog::setupUi()
{
    setWindowTitle("Package Details");
    setMinimumSize(700, 600);
    setModal(true);

    // Remove window icon
    setWindowIcon(QIcon());

    auto* dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(0, 0, 0, 0);
    dialogLayout->setSpacing(0);

    // Create scroll area for content
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setFrameShape(QFrame::NoFrame);

    // Content widget
    auto* contentWidget = new QWidget();
    auto* mainLayout = new QVBoxLayout(contentWidget);
    mainLayout->setContentsMargins(20, 30, 20, 20);
    mainLayout->setSpacing(20);

    // Header with name and repository badge
    auto* headerLayout = new QHBoxLayout();
    m_nameLabel->setTextFormat(Qt::PlainText);
    m_nameLabel->setText(m_info.name);
    m_nameLabel->setObjectName("details-title");
    headerLayout->addWidget(m_nameLabel);
    headerLayout->addStretch();

    // Repository badge (member so we can update it later)
    m_repositoryLabel->setTextFormat(Qt::PlainText);
    m_repositoryLabel->setText(m_info.repository);
    m_repositoryLabel->setProperty("class", "repo-badge");
    headerLayout->addWidget(m_repositoryLabel);

    // Installed status badge (hidden by default)
    m_statusBadge->setText("Installed");
    m_statusBadge->setProperty("class", "status-badge");
    m_statusBadge->hide();
    headerLayout->addWidget(m_statusBadge);

    mainLayout->addLayout(headerLayout);

    // Description right under the name
    auto* descLabel = new QLabel(this);
    descLabel->setTextFormat(Qt::PlainText);
    descLabel->setText(m_info.description);
    descLabel->setObjectName("details-desc");
    descLabel->setWordWrap(true);
    mainLayout->addWidget(descLabel);

    // Separator line
    auto* line1 = new QFrame(this);
    line1->setFrameShape(QFrame::HLine);
    line1->setObjectName("details-separator");
    mainLayout->addWidget(line1);

    // Package Details section - 2x2 grid layout
    auto* detailsTitle = new QLabel("Package Details", this);
    detailsTitle->setObjectName("section-header");
    mainLayout->addWidget(detailsTitle);

    auto* infoWidget = new QWidget(this);
    auto* infoGrid = new QGridLayout(infoWidget);
    infoGrid->setSpacing(15);
    infoGrid->setContentsMargins(0, 10, 0, 10);
    infoGrid->setColumnStretch(1, 1);
    infoGrid->setColumnStretch(3, 1);

    // Version (top-left)
    auto* versionTitle = new QLabel("Version", this);
    versionTitle->setProperty("class", "detail-label");
    m_versionLabel->setTextFormat(Qt::PlainText);
    m_versionLabel->setText(m_info.version);
    m_versionLabel->setProperty("class", "detail-value");
    infoGrid->addWidget(versionTitle, 0, 0, Qt::AlignTop);
    infoGrid->addWidget(m_versionLabel, 0, 1);

    // Maintainer (top-right)
    if (!m_info.maintainer.isEmpty())
    {
        auto* maintainerTitle = new QLabel("Maintainer", this);
        maintainerTitle->setProperty("class", "detail-label");
        m_maintainerLabel->setTextFormat(Qt::PlainText);
        m_maintainerLabel->setText(m_info.maintainer);
        m_maintainerLabel->setProperty("class", "detail-value");
        infoGrid->addWidget(maintainerTitle, 0, 2, Qt::AlignTop);
        infoGrid->addWidget(m_maintainerLabel, 0, 3);
    }

    // Upstream URL (bottom-left)
    if (!m_info.upstreamUrl.isEmpty())
    {
        auto* urlTitle = new QLabel("Upstream URL", this);
        urlTitle->setProperty("class", "detail-label");
        // The URL comes from the AUR or a sync DB: only http(s) becomes a
        // link, escaped; anything else is shown as inert plain text.
        const QString anchor = SafeLink::anchorHtml(m_info.upstreamUrl, "color: #3b82f6;");
        if (anchor.isEmpty())
        {
            m_urlLabel->setTextFormat(Qt::PlainText);
            m_urlLabel->setText(m_info.upstreamUrl);
            m_urlLabel->setOpenExternalLinks(false);
            m_urlLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        }
        else
        {
            m_urlLabel->setTextFormat(Qt::RichText);
            m_urlLabel->setText(anchor);
            m_urlLabel->setOpenExternalLinks(true);
            m_urlLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
        }
        m_urlLabel->setWordWrap(true);
        m_urlLabel->setProperty("class", "detail-value");
        infoGrid->addWidget(urlTitle, 1, 0, Qt::AlignTop);
        infoGrid->addWidget(m_urlLabel, 1, 1);
    }

    // Last Updated (bottom-right)
    if (!m_info.lastUpdated.isNull())
    {
        auto* updatedTitle = new QLabel("Last Updated", this);
        updatedTitle->setProperty("class", "detail-label");
        m_lastUpdatedLabel->setText(m_info.lastUpdated.toString("MMM. d, yyyy, h a"));
        m_lastUpdatedLabel->setProperty("class", "detail-value");
        infoGrid->addWidget(updatedTitle, 1, 2, Qt::AlignTop);
        infoGrid->addWidget(m_lastUpdatedLabel, 1, 3);
    }

    mainLayout->addWidget(infoWidget);

    // Separator line
    auto* line2 = new QFrame(this);
    line2->setFrameShape(QFrame::HLine);
    line2->setObjectName("details-separator");
    mainLayout->addWidget(line2);

    // Dependencies section
    if (!m_info.dependList.isEmpty())
    {
        auto* depsTitle = new QLabel("Dependencies", this);
        depsTitle->setObjectName("section-header");
        mainLayout->addWidget(depsTitle);

        m_dependenciesText->setPlainText(m_info.dependList.join("\n"));
        m_dependenciesText->setReadOnly(true);
        m_dependenciesText->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_dependenciesText->setObjectName("details-text-area");

        // Adjust height to fit all dependencies without scrolling
        QFontMetrics fm(m_dependenciesText->font());
        int lineHeight = fm.lineSpacing();
        int numLines = m_info.dependList.size();
        int contentHeight = (numLines * lineHeight) + 20;  // +20 for padding
        m_dependenciesText->setMinimumHeight(contentHeight);
        m_dependenciesText->setMaximumHeight(contentHeight);

        mainLayout->addWidget(m_dependenciesText);

        // Separator line
        auto* line3 = new QFrame(this);
        line3->setFrameShape(QFrame::HLine);
        line3->setObjectName("details-separator");
        mainLayout->addWidget(line3);
    }

    // Command section
    auto* commandTitle = new QLabel("Command", this);
    commandTitle->setObjectName("section-header");
    mainLayout->addWidget(commandTitle);

    // Command buttons and text
    auto* commandWidget = new QWidget(this);
    auto* commandLayout = new QVBoxLayout(commandWidget);
    commandLayout->setContentsMargins(0, 0, 0, 0);
    commandLayout->setSpacing(10);

    // Determine which package managers to show
    bool isAUR = (m_info.repository.toLower() == "aur");
    QString command;

    if (isAUR)
    {
        // Show yay and paru for AUR
        auto* buttonLayout = new QHBoxLayout();

        auto* yayButton = new QPushButton("yay", this);
        yayButton->setCheckable(true);
        yayButton->setChecked(true);
        yayButton->setProperty("class", "command-selector-btn");

        auto* paruButton = new QPushButton("paru", this);
        paruButton->setCheckable(true);
        paruButton->setProperty("class", "command-selector-btn");

        buttonLayout->addWidget(yayButton);
        buttonLayout->addWidget(paruButton);
        buttonLayout->addStretch();

        commandLayout->addLayout(buttonLayout);

        command = QString("yay -S %1").arg(m_info.name);
        auto* commandText = new QLabel(this);
        commandText->setTextFormat(Qt::PlainText);
        commandText->setText(command);
        commandText->setObjectName("command-display");
        commandText->setTextInteractionFlags(Qt::TextSelectableByMouse);
        commandLayout->addWidget(commandText);

        // Connect buttons to update command
        connect(yayButton,
                &QPushButton::clicked,
                [yayButton, paruButton, commandText, this]()
                {
                    yayButton->setChecked(true);
                    paruButton->setChecked(false);
                    commandText->setText(QString("yay -S %1").arg(m_info.name));
                });

        connect(paruButton,
                &QPushButton::clicked,
                [yayButton, paruButton, commandText, this]()
                {
                    paruButton->setChecked(true);
                    yayButton->setChecked(false);
                    commandText->setText(QString("paru -S %1").arg(m_info.name));
                });
    }
    else
    {
        // Show pacman for official repos
        auto* buttonLayout = new QHBoxLayout();

        auto* pacmanButton = new QPushButton("pacman", this);
        pacmanButton->setCheckable(true);
        pacmanButton->setChecked(true);
        pacmanButton->setProperty("class", "command-selector-btn");

        buttonLayout->addWidget(pacmanButton);
        buttonLayout->addStretch();

        commandLayout->addLayout(buttonLayout);

        command = QString("sudo pacman -S %1").arg(m_info.name);
        auto* commandText = new QLabel(this);
        commandText->setTextFormat(Qt::PlainText);
        commandText->setText(command);
        commandText->setObjectName("command-display");
        commandText->setTextInteractionFlags(Qt::TextSelectableByMouse);
        commandLayout->addWidget(commandText);
    }

    mainLayout->addWidget(commandWidget);

    auto* noteLabel
        = new QLabel("Please ensure your system meets the minimum requirements before installation.", contentWidget);
    noteLabel->setProperty("class", "footer-note");
    noteLabel->setWordWrap(true);
    mainLayout->addWidget(noteLabel);

    mainLayout->addStretch();

    // Set content widget to scroll area
    contentWidget->setLayout(mainLayout);
    scrollArea->setWidget(contentWidget);
    dialogLayout->addWidget(scrollArea, 1);

    // Buttons at the bottom (not scrollable)
    auto* buttonWidget = new QWidget(this);
    auto* buttonLayout = new QHBoxLayout(buttonWidget);
    buttonLayout->setContentsMargins(20, 10, 20, 20);
    buttonLayout->addStretch();

    m_installButton->setMinimumWidth(100);
    m_installButton->setMinimumHeight(35);
    m_installButton->setProperty("class", "primary-btn");
    connect(m_installButton, &QPushButton::clicked, this, &PackageDetailsDialog::onInstall);
    ActionGate::instance().guard(m_installButton, SystemChecks::Operation::Install);
    buttonLayout->addWidget(m_installButton);

    m_uninstallButton->setMinimumWidth(100);
    m_uninstallButton->setMinimumHeight(35);
    m_uninstallButton->setProperty("class", "danger-btn");
    connect(m_uninstallButton, &QPushButton::clicked, this, &PackageDetailsDialog::onUninstall);
    ActionGate::instance().guard(m_uninstallButton, SystemChecks::Operation::Remove);
    buttonLayout->addWidget(m_uninstallButton);

    m_launchButton->setMinimumWidth(100);
    m_launchButton->setMinimumHeight(35);
    connect(m_launchButton, &QPushButton::clicked, this, &PackageDetailsDialog::launchApplication);
    buttonLayout->addWidget(m_launchButton);

    m_cancelAurButton = new QPushButton(tr("Cancel Build"), this);
    m_cancelAurButton->setMinimumWidth(100);
    m_cancelAurButton->setMinimumHeight(35);
    m_cancelAurButton->hide();
    connect(m_cancelAurButton,
            &QPushButton::clicked,
            this,
            [this]()
            {
                m_cancelAurButton->setEnabled(false);
                PackageManager::instance().cancelRunningOperation();
            });
    buttonLayout->addWidget(m_cancelAurButton);

    m_closeButton->setMinimumWidth(100);
    m_closeButton->setMinimumHeight(35);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_closeButton);

    dialogLayout->addWidget(buttonWidget, 0);

    // Progress bar section (hidden by default)
    auto* progressLayout = new QVBoxLayout(m_progressWidget);
    progressLayout->setContentsMargins(20, 0, 20, 20);
    progressLayout->setSpacing(8);

    m_progressLabel->setProperty("class", "detail-label");
    m_progressLabel->setAlignment(Qt::AlignCenter);
    progressLayout->addWidget(m_progressLabel);

    m_progressBar->setMinimumHeight(20);
    m_progressBar->setMaximumHeight(20);
    m_progressBar->setTextVisible(true);
    m_progressBar->setFormat("%p%");
    m_progressBar->setObjectName("details-progress");
    progressLayout->addWidget(m_progressBar);

    // Toggle log button
    m_toggleLogButton->setProperty("class", "link-button");
    connect(m_toggleLogButton, &QPushButton::clicked, this, &PackageDetailsDialog::toggleLogViewer);
    progressLayout->addWidget(m_toggleLogButton, 0, Qt::AlignCenter);

    m_failureExplanation = new FailureExplanation(this);
    dialogLayout->addWidget(m_failureExplanation, 0);

    m_progressWidget->hide();
    dialogLayout->addWidget(m_progressWidget, 0);

    // Log viewer section (hidden by default)
    auto* logLayout = new QVBoxLayout(m_logWidget);
    logLayout->setContentsMargins(20, 0, 20, 20);
    logLayout->setSpacing(8);

    m_logViewer->setReadOnly(true);
    m_logViewer->setMaximumHeight(200);
    m_logViewer->setObjectName("log-viewer");
    logLayout->addWidget(m_logViewer);

    m_logWidget->hide();
    dialogLayout->addWidget(m_logWidget, 0);

    setLayout(dialogLayout);
}

void PackageDetailsDialog::checkInstallStatus()
{
    m_isInstalled = AlpmWrapper::instance().isPackageInstalled(m_info.name);
    // Update the installed badge in the header
    if (m_isInstalled)
    {
        m_statusBadge->show();
    }
    else
    {
        m_statusBadge->hide();
    }
}

void PackageDetailsDialog::updateButtonStates()
{
    m_installButton->setEnabled(!m_isInstalled);
    m_uninstallButton->setEnabled(m_isInstalled);

    // Enable launch button only if installed and has a desktop file
    QString desktopFile = findDesktopFile();
    m_launchButton->setEnabled(m_isInstalled && !desktopFile.isEmpty());
}

void PackageDetailsDialog::onInstall()
{
    if (PartialUpgrade::isRepoPackage(m_info.repository))
    {
        // Confirmed in the transaction preview, after the partial-upgrade
        // guardrail: look for pending repo updates (local sync DBs only, no
        // network) off the GUI thread, then decide.
        m_installButton->setEnabled(false);
        m_uninstallButton->setEnabled(false);
        m_launchButton->setEnabled(false);
        m_updatesWatcher->setFuture(QtConcurrent::run([]() { return AlpmWrapper::instance().getAvailableUpdates(); }));
        return;
    }

    auto reply = QMessageBox::question(this,
                                       "Install Package",
                                       QString("Are you sure you want to install %1?").arg(m_info.name),
                                       QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes)
    {
        return;
    }

    // Disable buttons while checking and during the operation
    m_installButton->setEnabled(false);
    m_uninstallButton->setEnabled(false);
    m_launchButton->setEnabled(false);

    startInstall();
}

void PackageDetailsDialog::onPendingUpdatesChecked()
{
    if (!isVisible())
    {
        return;
    }

    const QStringList pending
        = PartialUpgrade::otherPendingRepoUpdates(m_info.name, m_info.repository, m_updatesWatcher->result());
    if (pending.isEmpty())
    {
        previewInstall();
        return;
    }

    switch (askAboutPartialUpgrade(this, m_info.name, pending, tr("Install Anyway")))
    {
    case PartialUpgradeChoice::UpgradeSystemFirst:
        spdlog::info("{}", QString("Upgrading the system before installing %1").arg(m_info.name).toStdString());
        m_closeButton->setEnabled(false);
        m_installAfterUpgrade = true;
        PackageManager::instance().updateAllPackages(PackageManager::UpgradeScope::RepositoriesOnly);
        break;
    case PartialUpgradeChoice::Continue:
        spdlog::warn("{}", QString("Installing %1 despite pending updates").arg(m_info.name).toStdString());
        previewInstall();
        break;
    case PartialUpgradeChoice::Cancel:
        updateButtonStates();
        break;
    }
}

void PackageDetailsDialog::previewInstall()
{
    auto* preview = new TransactionPreviewDialog(TransactionPreviewDialog::Operation::Install, { m_info.name }, this);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    connect(preview, &QDialog::accepted, this, &PackageDetailsDialog::startInstall);
    connect(preview,
            &QDialog::rejected,
            this,
            [this]()
            {
                updateButtonStates();
                // Disabled while "Upgrade System First" ran.
                m_closeButton->setEnabled(true);
            });
    preview->open();
}

void PackageDetailsDialog::startInstall()
{
    spdlog::info("{}", (QString("Installing package: %1").arg(m_info.name)).toStdString());

    m_installButton->setEnabled(false);
    m_uninstallButton->setEnabled(false);
    m_launchButton->setEnabled(false);
    m_closeButton->setEnabled(false);

    PackageManager::instance().installPackage(m_info.name, m_info.repository);
}

void PackageDetailsDialog::onUninstall()
{
    QMessageBox confirm(this);
    confirm.setIcon(QMessageBox::Question);
    confirm.setWindowTitle(tr("Uninstall Package"));
    confirm.setTextFormat(Qt::PlainText);
    confirm.setText(tr("Are you sure you want to uninstall %1?").arg(m_info.name));
    confirm.setInformativeText(tr("This also removes dependencies that no other package needs. If other installed "
                                  "packages depend on %1, nothing is removed.")
                                   .arg(m_info.name));
    auto* uninstallButton = confirm.addButton(tr("Uninstall"), QMessageBox::AcceptRole);
    // Secondary, clearly labelled, and confirmed again below.
    auto* forceButton = confirm.addButton(tr("Force remove (skip dependency checks)..."), QMessageBox::DestructiveRole);
    confirm.addButton(QMessageBox::Cancel);
    confirm.setDefaultButton(uninstallButton);
    confirm.exec();

    auto mode = PackageCommands::RemoveMode::Normal;
    if (confirm.clickedButton() == forceButton)
    {
        if (!confirmForceRemove())
        {
            return;
        }
        mode = PackageCommands::RemoveMode::Force;
    }
    else if (confirm.clickedButton() != uninstallButton)
    {
        return;
    }

    previewRemove(mode);
}

void PackageDetailsDialog::previewRemove(PackageCommands::RemoveMode mode)
{
    const auto operation = mode == PackageCommands::RemoveMode::Force ? TransactionPreviewDialog::Operation::ForceRemove
                                                                      : TransactionPreviewDialog::Operation::Remove;
    auto* preview = new TransactionPreviewDialog(operation, { m_info.name }, this);
    preview->setAttribute(Qt::WA_DeleteOnClose);
    connect(preview, &QDialog::accepted, this, [this, mode]() { startUninstall(mode); });
    preview->open();
}

void PackageDetailsDialog::startUninstall(PackageCommands::RemoveMode mode)
{
    spdlog::info("{}", (QString("Uninstalling package: %1").arg(m_info.name)).toStdString());

    // Disable buttons during operation
    m_installButton->setEnabled(false);
    m_uninstallButton->setEnabled(false);
    m_launchButton->setEnabled(false);
    m_closeButton->setEnabled(false);

    PackageManager::instance().uninstallPackage(m_info.name, m_info.repository, mode);
}

bool PackageDetailsDialog::confirmForceRemove()
{
    QMessageBox warning(this);
    warning.setIcon(QMessageBox::Warning);
    warning.setWindowTitle(tr("Force Remove Package"));
    warning.setTextFormat(Qt::PlainText);
    warning.setText(tr("Force remove %1 without checking dependencies?").arg(m_info.name));
    warning.setInformativeText(
        tr("This runs \"pacman -Rdd\". Packages that depend on %1 stay installed but may stop working, "
           "and the system may fail to boot if %1 is essential.\n\nOnly continue if you know why the normal "
           "uninstall refused.")
            .arg(m_info.name));
    auto* forceButton = warning.addButton(tr("Force Remove"), QMessageBox::DestructiveRole);
    warning.addButton(QMessageBox::Cancel);
    warning.setDefaultButton(QMessageBox::Cancel);
    warning.exec();
    return warning.clickedButton() == forceButton;
}

void PackageDetailsDialog::showProgress(const QString& message)
{
    // Indeterminate until the helper reports how far the operation is.
    m_progress.start(message);
    showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    m_progressWidget->show();
    m_progressBar->show();
    m_progressLabel->show();
    m_logViewer->clear();
}

void PackageDetailsDialog::hideProgress()
{
    // Hide the progress bar and label, but keep the widget and toggle button visible
    m_progressBar->hide();
    m_progressLabel->hide();
    // Don't hide m_progressWidget - keeps the toggle button visible
    // Don't hide the log widget or reset log visibility
    // This allows users to review logs after operation completes
}

void PackageDetailsDialog::toggleLogViewer()
{
    m_logVisible = !m_logVisible;
    if (m_logVisible)
    {
        m_logWidget->show();
        m_toggleLogButton->setText("Hide Logs");
    }
    else
    {
        m_logWidget->hide();
        m_toggleLogButton->setText("Show Logs");
    }
}

void PackageDetailsDialog::onOperationStarted(const QString& message)
{
    m_failureExplanation->reset();
    showProgress(message);
    m_cancelAurButton->setEnabled(true);
    m_cancelAurButton->setVisible(PackageManager::instance().isAurOperationRunning());
}

void PackageDetailsDialog::onOperationOutput(const QString& output)
{
    if (output.trimmed().isEmpty())
    {
        return;
    }
    m_failureExplanation->addOutput(output);

    // Add to log viewer
    appendPlainText(m_logViewer, output.trimmed());

    // Auto-scroll to bottom
    QTextCursor cursor = m_logViewer->textCursor();
    cursor.movePosition(QTextCursor::End);
    m_logViewer->setTextCursor(cursor);

    // AUR pipeline stages become the status text.
    if (m_progress.onOutput(output))
    {
        showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    }
}

void PackageDetailsDialog::onOperationProgress(const OperationProgress& progress)
{
    if (m_progress.onProgress(progress))
    {
        showProgressState(m_progressLabel, m_progressBar, m_progress.state());
    }
}

void PackageDetailsDialog::onOperationCompleted(bool success, const QString& message)
{
    // Refresh ALPM state so subsequent queries reflect the change
    AlpmWrapper::instance().release();
    AlpmWrapper::instance().initialize();

    // Update status and UI
    checkInstallStatus();
    updateButtonStates();

    hideProgress();
    m_cancelAurButton->hide();

    if (m_installAfterUpgrade)
    {
        m_installAfterUpgrade = false;
        if (success)
        {
            // Started from the event loop rather than from inside the
            // finished() signal of the process that just ended.
            spdlog::info("{}", QString("System upgraded; installing %1").arg(m_info.name).toStdString());
            QMetaObject::invokeMethod(this, &PackageDetailsDialog::previewInstall, Qt::QueuedConnection);
            return;
        }
    }

    // Re-enable close button
    m_closeButton->setEnabled(true);

    if (success)
    {
        QMessageBox::information(this, "Success", message);
    }
    else if (m_failureExplanation->showFailure(message))
    {
        // The explanation replaces the message box; the log keeps the details.
        appendPlainText(m_logViewer, message);
        if (!m_logVisible)
        {
            toggleLogViewer();
        }
    }
    else
    {
        QMessageBox::warning(this, "Operation Failed", message);
    }
}

void PackageDetailsDialog::onOperationError(const QString& error)
{
    m_installAfterUpgrade = false;

    // Refresh ALPM state (best-effort)
    AlpmWrapper::instance().release();
    AlpmWrapper::instance().initialize();

    // Update status and UI
    checkInstallStatus();
    updateButtonStates();

    hideProgress();
    m_cancelAurButton->hide();

    // Re-enable close button
    m_closeButton->setEnabled(true);

    QMessageBox::critical(this, "Error", error);
}

QString PackageDetailsDialog::findDesktopFile() const
{
    if (!m_isInstalled)
    {
        return QString();
    }

    // Common locations for .desktop files
    QStringList desktopDirs = { "/usr/share/applications",
                                "/usr/local/share/applications",
                                QDir::homePath() + "/.local/share/applications" };

    // Try to find desktop file matching the package name
    // Common patterns: package.desktop, package-*.desktop
    QStringList patterns = { m_info.name + ".desktop", m_info.name + "-*.desktop" };

    for (const QString& dir : desktopDirs)
    {
        QDir desktopDir(dir);
        if (!desktopDir.exists())
        {
            continue;
        }

        // First try exact patterns
        for (const QString& pattern : patterns)
        {
            QStringList matches = desktopDir.entryList(QStringList() << pattern, QDir::Files);
            if (!matches.isEmpty())
            {
                QString desktopFile = desktopDir.absoluteFilePath(matches.first());
                spdlog::info("{}",
                             (QString("Found desktop file for %1: %2").arg(m_info.name, desktopFile)).toStdString());
                return desktopFile;
            }
        }

        // If not found, try fuzzy matching with all .desktop files
        QStringList allDesktopFiles = desktopDir.entryList(QStringList() << "*.desktop", QDir::Files);

        // Create regex patterns for fuzzy matching
        // Handle reverse domain names: com.obsproject.Studio.desktop -> obs-studio
        // Handle simple names: code.desktop -> visual-studio-code-bin
        QString packageNameLower = m_info.name.toLower();
        QStringList nameVariants;

        // Add the full package name
        nameVariants << packageNameLower;

        // Extract keywords from package name (split by dash and underscore)
        QStringList parts = packageNameLower.split(QRegularExpression("[-_]"));
        QStringList significantParts;
        for (const QString& part : parts)
        {
            if (part.length() > 3)
            {  // Skip very short parts to avoid false matches
                significantParts << part;
            }
        }

        // Special handling for common patterns
        QStringList specialVariants;
        if (packageNameLower.contains("visual-studio-code"))
        {
            specialVariants << "vscode" << "code";
        }
        else if (packageNameLower == "obs-studio")
        {
            // For obs-studio, look for obsproject specifically
            specialVariants << "obsproject";
        }

        // Try special variants first (highest priority)
        for (const QString& variant : specialVariants)
        {
            for (const QString& desktopFileName : allDesktopFiles)
            {
                QString fileNameLower = desktopFileName.toLower();

                if (fileNameLower.contains(variant))
                {
                    QString desktopFile = desktopDir.absoluteFilePath(desktopFileName);

                    if (verifyDesktopFile(desktopFile, nameVariants + specialVariants + significantParts))
                    {
                        spdlog::info(
                            "{}",
                            (QString("Found desktop file for %1 via special match: %2").arg(m_info.name, desktopFile))
                                .toStdString());
                        return desktopFile;
                    }
                }
            }
        }

        // Try full package name match
        for (const QString& desktopFileName : allDesktopFiles)
        {
            QString fileNameLower = desktopFileName.toLower();

            if (fileNameLower.contains(packageNameLower))
            {
                QString desktopFile = desktopDir.absoluteFilePath(desktopFileName);

                if (verifyDesktopFile(desktopFile, nameVariants + specialVariants + significantParts))
                {
                    spdlog::info(
                        "{}",
                        (QString("Found desktop file for %1 via full name match: %2").arg(m_info.name, desktopFile))
                            .toStdString());
                    return desktopFile;
                }
            }
        }

        // Finally, try matching individual significant parts (but verify carefully)
        for (const QString& part : significantParts)
        {
            for (const QString& desktopFileName : allDesktopFiles)
            {
                QString fileNameLower = desktopFileName.toLower();

                // Use word boundary-like matching: ensure part is not in the middle of another word
                // Check if part appears as a separate component (after . or at start, before . or -)
                QRegularExpression wordBoundary(QString("(^|[._-])%1([._-]|$)").arg(QRegularExpression::escape(part)));

                if (wordBoundary.match(fileNameLower).hasMatch())
                {
                    QString desktopFile = desktopDir.absoluteFilePath(desktopFileName);

                    if (verifyDesktopFile(desktopFile, nameVariants + specialVariants + significantParts))
                    {
                        spdlog::info(
                            "{}",
                            (QString("Found desktop file for %1 via word match: %2").arg(m_info.name, desktopFile))
                                .toStdString());
                        return desktopFile;
                    }
                }
            }
        }
    }

    spdlog::debug("{}", (QString("No desktop file found for package: %1").arg(m_info.name)).toStdString());
    return QString();
}

bool PackageDetailsDialog::verifyDesktopFile(const QString& desktopFilePath, const QStringList& nameVariants) const
{
    QFile file(desktopFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return false;
    }

    QTextStream in(&file);
    QString content = in.readAll();
    file.close();

    // Check if Exec line contains any of our name variants
    QRegularExpression execPattern(R"(^Exec=(.*)$)", QRegularExpression::MultilineOption);
    auto match = execPattern.match(content);

    if (match.hasMatch())
    {
        QString execLine = match.captured(1).toLower();

        // Check if any variant appears in the Exec line
        for (const QString& variant : nameVariants)
        {
            if (execLine.contains(variant))
            {
                return true;
            }
        }
    }

    // Also check Name field as a fallback
    QRegularExpression namePattern(R"(^Name=(.*)$)", QRegularExpression::MultilineOption);
    match = namePattern.match(content);

    if (match.hasMatch())
    {
        QString nameField = match.captured(1).toLower();

        for (const QString& variant : nameVariants)
        {
            if (nameField.contains(variant))
            {
                return true;
            }
        }
    }

    return false;
}

void PackageDetailsDialog::launchApplication()
{
    QString desktopFile = findDesktopFile();

    if (desktopFile.isEmpty())
    {
        QMessageBox::warning(this,
                             "Launch Failed",
                             QString("Could not find a desktop file for %1.\n"
                                     "This application may not have a graphical interface or "
                                     "may need to be launched from the terminal.")
                                 .arg(m_info.name));
        return;
    }

    // Launch the application using gtk-launch or similar
    QProcess* process = new QProcess(this);

    // Try gtk-launch first (works on most desktop environments)
    QString baseName = QFileInfo(desktopFile).fileName();

    connect(process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this,
            [this, process, baseName](int exitCode, QProcess::ExitStatus exitStatus)
            {
                process->deleteLater();

                if (exitCode != 0 || exitStatus != QProcess::NormalExit)
                {
                    spdlog::error("{}", (QString("Failed to launch application: %1").arg(baseName)).toStdString());
                    QMessageBox::warning(this,
                                         "Launch Failed",
                                         QString("Failed to launch %1.\n"
                                                 "Exit code: %2")
                                             .arg(m_info.name)
                                             .arg(exitCode));
                }
                else
                {
                    spdlog::info("{}", (QString("Successfully launched: %1").arg(baseName)).toStdString());
                }
            });

    // Try gtk-launch first
    process->start("gtk-launch", QStringList() << baseName);

    // If gtk-launch doesn't start, try alternative methods
    if (!process->waitForStarted(1000))
    {
        // Try dex (Desktop Entry Execution)
        process->start("dex", QStringList() << desktopFile);

        if (!process->waitForStarted(1000))
        {
            // Try exo-open (XFCE)
            process->start("exo-open", QStringList() << desktopFile);

            if (!process->waitForStarted(1000))
            {
                // Last resort: try to parse and execute the Exec line
                process->deleteLater();
                QMessageBox::warning(this,
                                     "Launch Failed",
                                     "Could not find a suitable desktop file launcher.\n"
                                     "Please install gtk-launch, dex, or exo-open.");
                spdlog::error("No desktop file launcher available");
            }
        }
    }
}
