#include "settings_widget.h"
#include "../core/alpm_config.h"
#include "../core/alpm_wrapper.h"
#include "../core/operation_outcome.h"
#include "../core/package_manager.h"
#include "../core/pacman_conf.h"
#include "../utils/logging.h"
#include <QFile>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>

#include <utility>

namespace
{

const QString pacmanConfPath = QStringLiteral("/etc/pacman.conf");
const QString algRepo = QStringLiteral("alg-repo");
const QString chaoticAur = QStringLiteral("chaotic-aur");

// /etc/pacman.conf, read unprivileged; empty if it can't be read.
QString readPacmanConf()
{
    QFile file(pacmanConfPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        spdlog::error("Failed to open /etc/pacman.conf for reading");
        return { };
    }
    return QString::fromUtf8(file.readAll());
}

// DBPath from pacman.conf, with a trailing slash.
QString pacmanDbPath(const QString& contents)
{
    QString dbPath = parseAlpmConfig(contents).dbPath;
    if (!dbPath.endsWith(QLatin1Char('/')))
    {
        dbPath += QLatin1Char('/');
    }
    return dbPath;
}

// pacman's lock file, from DBPath in /etc/pacman.conf (read unprivileged).
QString pacmanLockPath()
{
    return pacmanDbPath(readPacmanConf()) + QStringLiteral("db.lck");
}

}  // namespace

SettingsWidget::SettingsWidget(QWidget* parent)
    : QWidget(parent)
    , m_helper(new HelperClient(this))
{

    setupUi();
    loadCurrentSettings();

    connect(m_helper, &HelperClient::operationStarted, this, &SettingsWidget::onHelperOperationStarted);
    connect(m_helper, &HelperClient::operationOutput, this, &SettingsWidget::onHelperOperationOutput);
    connect(m_helper, &HelperClient::operationFinished, this, &SettingsWidget::onHelperOperationFinished);
    connect(m_helper, &HelperClient::requestFailed, this, &SettingsWidget::onHelperRequestFailed);
    connect(m_helper, &HelperClient::staleLockChecked, this, &SettingsWidget::onStaleLockChecked);

    // Results of a system upgrade started from this page.
    connect(&PackageManager::instance(),
            &PackageManager::operationCompleted,
            this,
            &SettingsWidget::onSystemUpgradeCompleted);
    connect(&PackageManager::instance(), &PackageManager::operationError, this, &SettingsWidget::onSystemUpgradeError);

    spdlog::info("SettingsWidget created successfully");
}

void SettingsWidget::setupUi()
{
    // Create main layout for the widget
    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);

    // Create scroll area
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    // Create content widget that will be scrollable
    auto* contentWidget = new QWidget();
    auto* mainLayout = new QVBoxLayout(contentWidget);
    mainLayout->setSpacing(20);
    mainLayout->setContentsMargins(10, 10, 10, 10);

    // Title
    auto* titleLabel = new QLabel("Settings", contentWidget);
    titleLabel->setObjectName("view-title");
    mainLayout->addWidget(titleLabel);

    // Repository Settings
    createRepositorySettings();
    mainLayout->addWidget(m_repositoryGroup);

    // Chaotic-AUR Setup
    createChaoticAurSettings();
    mainLayout->addWidget(m_chaoticAurGroup);

    // Maintenance Settings
    createMaintenanceSettings();
    mainLayout->addWidget(m_maintenanceGroup);

    // Status label
    m_statusLabel = new QLabel(contentWidget);
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setProperty("class", "status-msg-info");
    m_statusLabel->hide();
    mainLayout->addWidget(m_statusLabel);

    // Add stretch at the bottom
    mainLayout->addStretch();

    // Set the content widget to the scroll area
    scrollArea->setWidget(contentWidget);

    // Add scroll area to the outer layout
    outerLayout->addWidget(scrollArea);

    setLayout(outerLayout);
}

void SettingsWidget::createRepositorySettings()
{
    m_repositoryGroup = new QGroupBox("Package Repositories", this);
    auto* repoLayout = new QVBoxLayout(m_repositoryGroup);

    // Description
    auto* descLabel = new QLabel("Select which package repositories to use for searching and installing packages.\n"
                                 "Core and Extra repositories are required and cannot be disabled.",
                                 this);
    descLabel->setWordWrap(true);
    descLabel->setProperty("class", "settings-description");
    repoLayout->addWidget(descLabel);

    // Core repository (always enabled, cannot be disabled)
    m_coreRepoCheckbox = new QCheckBox("Core - Essential system packages", this);
    m_coreRepoCheckbox->setChecked(true);
    m_coreRepoCheckbox->setEnabled(false);
    m_coreRepoCheckbox->setToolTip("Core repository is required and cannot be disabled");
    repoLayout->addWidget(m_coreRepoCheckbox);

    // Extra repository (always enabled, cannot be disabled)
    m_extraRepoCheckbox = new QCheckBox("Extra - Additional official packages", this);
    m_extraRepoCheckbox->setChecked(true);
    m_extraRepoCheckbox->setEnabled(false);
    m_extraRepoCheckbox->setToolTip("Extra repository is required and cannot be disabled");
    repoLayout->addWidget(m_extraRepoCheckbox);

    // Optional repositories, in the order they are applied. chaotic-aur
    // comes last: it needs [alg-repo].
    m_multilibRepoCheckbox
        = addRepositoryOption(repoLayout,
                              QStringLiteral("multilib"),
                              tr("the multilib repository"),
                              tr("Multilib - 32-bit packages on x86_64"),
                              tr("Enable multilib repository for 32-bit applications on 64-bit systems.\n"
                                 "This modifies /etc/pacman.conf and requires administrator privileges."));

    m_algRepoCheckbox = addRepositoryOption(
        repoLayout,
        algRepo,
        tr("the ALG Repository [alg-repo]"),
        tr("ALG Repository - Arka Linux GUI apps"),
        tr("Enable [alg-repo], Arka Linux GUI's own repository: ALG apps such as archer (the welcome app), "
           "explorer and the calamares installer, and their updates.\n"
           "It also provides chaotic-keyring and chaotic-mirrorlist, which Chaotic-AUR needs.\n"
           "This modifies /etc/pacman.conf and requires administrator privileges."));

    m_algSettingsCheckbox = addRepositoryOption(
        repoLayout,
        QStringLiteral("alg-settings"),
        tr("the ALG Settings repository [alg-settings]"),
        tr("ALG Settings - Desktop defaults"),
        tr("Enable [alg-settings], ALG's repository of desktop defaults (the alg-plasma-settings, "
           "alg-gnome-settings and alg-xfce-settings packages) and their updates.\n"
           "This modifies /etc/pacman.conf and requires administrator privileges."));

    m_chaoticAurToolTip = tr("Enable chaotic-aur repository for pre-built AUR packages.\n"
                             "This modifies /etc/pacman.conf and requires administrator privileges.\n"
                             "chaotic-keyring and chaotic-mirrorlist are installed from the ALG repository "
                             "first, if needed.");
    m_chaoticAurCheckbox = addRepositoryOption(repoLayout,
                                               chaoticAur,
                                               tr("the chaotic-aur repository"),
                                               tr("Chaotic-AUR - Pre-built AUR packages"),
                                               m_chaoticAurToolTip);

    // Info label
    auto* infoLabel = new QLabel("Note: Changes to repositories require modifying system configuration files "
                                 "and may require administrator privileges.",
                                 this);
    infoLabel->setWordWrap(true);
    infoLabel->setProperty("class", "settings-info-italic");
    repoLayout->addWidget(infoLabel);

    // Apply button
    auto* applyLayout = new QHBoxLayout();
    applyLayout->addStretch();

    m_applyButton = new QPushButton("Apply Changes", this);
    m_applyButton->setMinimumWidth(150);
    m_applyButton->setEnabled(false);
    connect(m_applyButton, &QPushButton::clicked, this, &SettingsWidget::onApplyClicked);
    applyLayout->addWidget(m_applyButton);

    repoLayout->addLayout(applyLayout);

    m_repositoryGroup->setLayout(repoLayout);
}

void SettingsWidget::createChaoticAurSettings()
{
    m_chaoticAurGroup = new QGroupBox("Chaotic-AUR Setup", this);
    auto* chaoticLayout = new QVBoxLayout(m_chaoticAurGroup);

    // Description
    auto* descLabel = new QLabel("Chaotic-AUR provides pre-built AUR packages, making installation faster and easier.\n"
                                 "Setup installs the keyring and mirrorlist packages and enables the repository.",
                                 this);
    descLabel->setWordWrap(true);
    descLabel->setProperty("class", "settings-description");
    chaoticLayout->addWidget(descLabel);

    // Setup button section
    auto* setupLayout = new QHBoxLayout();

    auto* setupLabel = new QLabel("Install Chaotic-AUR:", this);
    setupLabel->setProperty("class", "settings-section-label");
    setupLayout->addWidget(setupLabel);

    setupLayout->addStretch();

    m_setupChaoticButton = new QPushButton("Setup Chaotic-AUR", this);
    m_setupChaoticButton->setMinimumWidth(150);
    m_setupChaoticToolTip = tr("Install chaotic-keyring and chaotic-mirrorlist and enable the repository.\n"
                               "This will enable access to pre-built AUR packages.");
    m_setupChaoticButton->setToolTip(m_setupChaoticToolTip);
    connect(m_setupChaoticButton, &QPushButton::clicked, this, &SettingsWidget::onSetupChaoticClicked);
    setupLayout->addWidget(m_setupChaoticButton);

    chaoticLayout->addLayout(setupLayout);

    // Setup info
    auto* setupInfoLabel
        = new QLabel("This will install chaotic-keyring and chaotic-mirrorlist from the ALG repository and enable "
                     "[chaotic-aur] in /etc/pacman.conf.",
                     this);
    setupInfoLabel->setWordWrap(true);
    setupInfoLabel->setProperty("class", "settings-help-text");
    chaoticLayout->addWidget(setupInfoLabel);

    // Spacer
    chaoticLayout->addSpacing(10);

    // Remove button section
    auto* removeLayout = new QHBoxLayout();

    auto* removeLabel = new QLabel("Remove Chaotic-AUR:", this);
    removeLabel->setProperty("class", "settings-section-label");
    removeLayout->addWidget(removeLabel);

    removeLayout->addStretch();

    m_removeChaoticButton = new QPushButton("Remove Chaotic-AUR", this);
    m_removeChaoticButton->setMinimumWidth(150);
    m_removeChaoticButton->setToolTip("Disable the repository and remove chaotic-keyring and chaotic-mirrorlist.");
    connect(m_removeChaoticButton, &QPushButton::clicked, this, &SettingsWidget::onRemoveChaoticClicked);
    removeLayout->addWidget(m_removeChaoticButton);

    chaoticLayout->addLayout(removeLayout);

    // Remove info
    auto* removeInfoLabel
        = new QLabel("This will disable the Chaotic-AUR repository and remove its keyring and mirrorlist packages. "
                     "Packages installed from it stay installed.",
                     this);
    removeInfoLabel->setWordWrap(true);
    removeInfoLabel->setProperty("class", "settings-help-text");
    chaoticLayout->addWidget(removeInfoLabel);

    m_chaoticAurGroup->setLayout(chaoticLayout);
}

void SettingsWidget::createMaintenanceSettings()
{
    m_maintenanceGroup = new QGroupBox("Maintenance", this);
    auto* maintenanceLayout = new QVBoxLayout(m_maintenanceGroup);

    // Description
    auto* descLabel = new QLabel("System maintenance and troubleshooting tools.", this);
    descLabel->setWordWrap(true);
    descLabel->setProperty("class", "settings-description");
    maintenanceLayout->addWidget(descLabel);

    // Lock file section
    auto* lockFileLayout = new QHBoxLayout();

    auto* lockFileLabel = new QLabel("Pacman Database Lock:", this);
    lockFileLabel->setProperty("class", "settings-section-label");
    lockFileLayout->addWidget(lockFileLabel);

    lockFileLayout->addStretch();

    m_removeLockButton = new QPushButton("Remove Lock File", this);
    m_removeLockButton->setMinimumWidth(150);
    m_removeLockButton->setToolTip(tr("Remove pacman's database lock (db.lck) left behind by an interrupted "
                                      "pacman.\nIt is removed only if no pacman process is running."));
    connect(m_removeLockButton, &QPushButton::clicked, this, &SettingsWidget::onRemoveLockClicked);
    lockFileLayout->addWidget(m_removeLockButton);

    maintenanceLayout->addLayout(lockFileLayout);

    // Lock file info
    auto* lockInfoLabel
        = new QLabel(tr("If pacman was interrupted, it may leave a lock file that prevents other operations.\n"
                        "Explorer removes it only if no pacman process is running."),
                     this);
    lockInfoLabel->setWordWrap(true);
    lockInfoLabel->setProperty("class", "settings-help-text");
    maintenanceLayout->addWidget(lockInfoLabel);

    // Spacer
    maintenanceLayout->addSpacing(15);

    // Sync repositories section
    auto* syncReposLayout = new QHBoxLayout();

    auto* syncReposLabel = new QLabel(tr("Upgrade System:"), this);
    syncReposLabel->setProperty("class", "settings-section-label");
    syncReposLayout->addWidget(syncReposLabel);

    syncReposLayout->addStretch();

    m_syncReposButton = new QPushButton(tr("Upgrade System"), this);
    m_syncReposButton->setMinimumWidth(150);
    m_syncReposButton->setToolTip(
        tr("Synchronize the package databases and upgrade all repository packages (pacman -Syu).\n"
           "Syncing without upgrading (pacman -Sy) would leave the system in an unsupported partial-upgrade "
           "state."));
    connect(m_syncReposButton, &QPushButton::clicked, this, &SettingsWidget::onSyncReposClicked);
    syncReposLayout->addWidget(m_syncReposButton);

    maintenanceLayout->addLayout(syncReposLayout);

    // Sync info
    auto* syncInfoLabel
        = new QLabel(tr("Use this to get the latest package lists and bring the system up to date, for example after "
                        "enabling or disabling repositories.\nOn Arch, refreshing the package lists always goes "
                        "together with a full upgrade."),
                     this);
    syncInfoLabel->setWordWrap(true);
    syncInfoLabel->setProperty("class", "settings-help-text");
    maintenanceLayout->addWidget(syncInfoLabel);

    // Spacer
    maintenanceLayout->addSpacing(15);

    // Cancel running process section
    auto* cancelProcessLayout = new QHBoxLayout();

    auto* cancelProcessLabel = new QLabel(tr("Cancel Running Operation:"), this);
    cancelProcessLabel->setProperty("class", "settings-section-label");
    cancelProcessLayout->addWidget(cancelProcessLabel);

    cancelProcessLayout->addStretch();

    m_cancelProcessButton = new QPushButton(tr("Cancel Operation"), this);
    m_cancelProcessButton->setMinimumWidth(150);
    m_cancelProcessButton->setToolTip(tr("Cancel the install, uninstall or update that Explorer is running.\n"
                                         "Use this if an operation is stuck or taking too long.\n"
                                         "Other pacman or AUR helper processes on the system are not affected."));
    connect(m_cancelProcessButton, &QPushButton::clicked, this, &SettingsWidget::onCancelProcessClicked);
    cancelProcessLayout->addWidget(m_cancelProcessButton);

    maintenanceLayout->addLayout(cancelProcessLayout);

    // Cancel process info
    auto* cancelInfoLabel
        = new QLabel(tr("Use this to stop an Explorer operation that is stuck at installation, uninstallation, or "
                        "update.\nThis is useful when you see 'Another operation is already in progress' and want to "
                        "stop it."),
                     this);
    cancelInfoLabel->setWordWrap(true);
    cancelInfoLabel->setProperty("class", "settings-help-text");
    maintenanceLayout->addWidget(cancelInfoLabel);

    m_maintenanceGroup->setLayout(maintenanceLayout);
}

QCheckBox* SettingsWidget::addRepositoryOption(QVBoxLayout* layout,
                                               const QString& name,
                                               const QString& label,
                                               const QString& text,
                                               const QString& toolTip)
{
    auto* checkbox = new QCheckBox(text, this);
    checkbox->setToolTip(toolTip);
    connect(checkbox, &QCheckBox::checkStateChanged, this, &SettingsWidget::onSettingsChanged);
    layout->addWidget(checkbox);
    m_repositoryOptions.append({ name, label, checkbox, false });
    return checkbox;
}

const SettingsWidget::RepositoryOption* SettingsWidget::repositoryOption(const QString& name) const
{
    for (const RepositoryOption& option : m_repositoryOptions)
    {
        if (option.name == name)
        {
            return &option;
        }
    }
    return nullptr;
}

bool SettingsWidget::hasRepositoryChanges() const
{
    for (const RepositoryOption& option : m_repositoryOptions)
    {
        if (option.checkbox->isChecked() != option.enabled)
        {
            return true;
        }
    }
    return false;
}

void SettingsWidget::loadCurrentSettings()
{
    const QString contents = readPacmanConf();
    m_syncDbDir = pacmanDbPath(contents) + QStringLiteral("sync/");

    QStringList states;
    for (RepositoryOption& option : m_repositoryOptions)
    {
        option.enabled = PacmanConf::isRepositoryEnabled(contents, option.name);
        const QSignalBlocker blocker(option.checkbox);
        option.checkbox->setChecked(option.enabled);
        states << QStringLiteral("%1=%2").arg(option.name, option.enabled ? "enabled" : "disabled");
    }
    updateChaoticAvailability();

    spdlog::info("Loaded settings: {}", states.join(QStringLiteral(", ")).toStdString());
}

bool SettingsWidget::isRepositoryEnabledInPacmanConf(const QString& name)
{
    return PacmanConf::isRepositoryEnabled(readPacmanConf(), name);
}

bool SettingsWidget::isAlgRepoReady() const
{
    const RepositoryOption* option = repositoryOption(algRepo);
    return option && option->enabled && QFile::exists(m_syncDbDir + algRepo + QStringLiteral(".db"));
}

void SettingsWidget::updateChaoticAvailability()
{
    const bool busy = isHelperBusy();
    const RepositoryOption* chaotic = repositoryOption(chaoticAur);
    const bool chaoticEnabled = chaotic && chaotic->enabled;
    const bool algRepoReady = isAlgRepoReady();
    const QString needsAlgRepo = tr("Requires the ALG Repository: chaotic-keyring and chaotic-mirrorlist are "
                                    "installed from it.\nEnable the ALG Repository and upgrade the system (to "
                                    "fetch its package list) first.");

    // Unticking a ready ALG Repository also withdraws a pending chaotic-aur
    // enable; disabling an enabled chaotic-aur is always possible.
    const bool selectable = chaoticEnabled || (algRepoReady && m_algRepoCheckbox->isChecked());
    if (!selectable && m_chaoticAurCheckbox->isChecked())
    {
        const QSignalBlocker blocker(m_chaoticAurCheckbox);
        m_chaoticAurCheckbox->setChecked(false);
    }
    m_chaoticAurCheckbox->setEnabled(!busy && selectable);
    m_chaoticAurCheckbox->setToolTip(selectable ? m_chaoticAurToolTip : needsAlgRepo);

    const bool canSetUp = chaoticEnabled || algRepoReady;
    m_setupChaoticButton->setEnabled(!busy && canSetUp);
    m_setupChaoticButton->setToolTip(canSetUp ? m_setupChaoticToolTip : needsAlgRepo);
}

void SettingsWidget::onSettingsChanged()
{
    updateChaoticAvailability();
    m_applyButton->setEnabled(!isHelperBusy() && hasRepositoryChanges());
    m_statusLabel->hide();
}

void SettingsWidget::onApplyClicked()
{
    if (isHelperBusy())
    {
        return;
    }

    QStringList changes;
    QList<HelperStep> steps;
    bool enabling = false;
    bool enablingChaoticAur = false;
    for (const RepositoryOption& option : std::as_const(m_repositoryOptions))
    {
        const bool wanted = option.checkbox->isChecked();
        if (wanted == option.enabled)
        {
            continue;
        }
        changes << (wanted ? tr("Enable %1") : tr("Disable %1")).arg(option.label);
        enabling = enabling || wanted;
        enablingChaoticAur = enablingChaoticAur || (wanted && option.name == chaoticAur);
        steps << [this, name = option.name, wanted]() { return m_helper->setRepositoryEnabled(name, wanted); };
    }
    if (steps.isEmpty())
    {
        return;
    }

    QString message = tr("This will change /etc/pacman.conf:\n%1\n\nYou will be asked for administrator "
                         "authentication.")
                          .arg(QStringLiteral("\u2022 ") + changes.join(QStringLiteral("\n\u2022 ")));
    if (enablingChaoticAur)
    {
        message += QStringLiteral("\n\n")
            + tr("chaotic-keyring and chaotic-mirrorlist are installed from the ALG repository first, if needed.");
    }
    if (enabling)
    {
        message += QStringLiteral("\n\n")
            + tr("After enabling, upgrade the system (pacman -Syu) to fetch the new package lists.");
    }
    message += QStringLiteral("\n\n") + tr("Do you want to continue?");
    if (QMessageBox::question(this, tr("Confirm Repository Change"), message, QMessageBox::Yes | QMessageBox::No)
        != QMessageBox::Yes)
    {
        return;
    }

    setStatus(tr("Applying repository changes..."), "status-msg-info");
    runHelperSteps(steps, [this](bool success, const QString& message) { onRepositoryChangeDone(success, message); });
}

void SettingsWidget::onRepositoryChangeDone(bool success, const QString& message)
{
    reloadRepositoryState();
    if (!success)
    {
        setStatus(tr("Failed to apply settings."), "status-msg-error");
        QMessageBox::warning(this, tr("Repository Change Failed"), message);
        return;
    }
    setStatus(tr("Settings applied successfully! Please upgrade the system to fetch the package lists."),
              "status-msg-success");
    offerSystemUpgrade();
}

void SettingsWidget::reloadRepositoryState()
{
    QList<bool> before;
    for (const RepositoryOption& option : std::as_const(m_repositoryOptions))
    {
        before << option.enabled;
    }

    // The helper may have applied only part of the changes: show what
    // pacman.conf says now.
    loadCurrentSettings();
    onSettingsChanged();

    bool changed = false;
    for (qsizetype i = 0; i < m_repositoryOptions.size(); ++i)
    {
        const RepositoryOption& option = m_repositoryOptions[i];
        if (option.enabled == before[i])
        {
            continue;
        }
        changed = true;
        if (option.checkbox == m_multilibRepoCheckbox)
        {
            emit multilibStatusChanged(option.enabled);
        }
        else if (option.checkbox == m_chaoticAurCheckbox)
        {
            emit chaoticAurStatusChanged(option.enabled);
        }
    }
    if (changed)
    {
        // Pick up the new repository configuration.
        AlpmWrapper::instance().refreshDatabases();
    }
}

void SettingsWidget::offerSystemUpgrade()
{
    // New package lists must be fetched with a full upgrade, never a bare
    // -Sy (that would leave a partial upgrade behind).
    const auto reply = QMessageBox::question(this,
                                             tr("Upgrade System"),
                                             tr("Would you like to upgrade the system now?\n"
                                                "This fetches the package lists of the enabled repositories and "
                                                "installs all pending updates (pacman -Syu)."),
                                             QMessageBox::Yes | QMessageBox::No);
    if (reply == QMessageBox::Yes)
    {
        startSystemUpgrade();
    }
}

bool SettingsWidget::isMultilibEnabled() const
{
    const RepositoryOption* option = repositoryOption(QStringLiteral("multilib"));
    return option && option->enabled && option->checkbox->isChecked();
}

bool SettingsWidget::isChaoticAurEnabled() const
{
    const RepositoryOption* option = repositoryOption(chaoticAur);
    return option && option->enabled && option->checkbox->isChecked();
}

void SettingsWidget::applySettings()
{
    onApplyClicked();
}

void SettingsWidget::onRemoveLockClicked()
{
    if (isHelperBusy())
    {
        return;
    }

    // Reading the lock's existence needs no privileges.
    if (!QFile::exists(pacmanLockPath()))
    {
        QMessageBox::information(
            this, tr("Lock File Not Found"), tr("The pacman lock file does not exist.\nNo action needed."));
        return;
    }

    QMessageBox msgBox(this);
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setWindowTitle(tr("Remove Pacman Lock File"));
    msgBox.setText(tr("Remove the pacman lock file?"));
    msgBox.setInformativeText(tr("This removes %1, which a pacman that was interrupted can leave behind.\n\n"
                                 "The lock is removed only if no pacman process is running, so a running "
                                 "package operation is never affected. You will be asked for administrator "
                                 "authentication.")
                                  .arg(pacmanLockPath()));
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::No);
    if (msgBox.exec() != QMessageBox::Yes)
    {
        return;
    }

    setStatus(tr("Removing the lock file..."), "status-msg-info");
    m_lockRequest = m_helper->removeStaleLock();
    updateHelperButtons();
}

void SettingsWidget::onStaleLockChecked(HelperClient::RequestId request, bool removed)
{
    if (request != m_lockRequest)
    {
        return;
    }
    m_lockRequest = 0;
    updateHelperButtons();

    if (removed)
    {
        spdlog::info("Pacman lock file removed");
        setStatus(tr("Lock file removed successfully!"), "status-msg-success");
        QMessageBox::information(
            this, tr("Success"), tr("The pacman lock file has been removed.\nYou can now run package operations."));
    }
    else if (QFile::exists(pacmanLockPath()))
    {
        spdlog::warn("Pacman lock file kept: pacman is running");
        setStatus(tr("The lock file is in use."), "status-msg-error");
        QMessageBox::warning(this,
                             tr("Pacman Is Running"),
                             tr("The lock file was not removed because a pacman process is running and holds "
                                "it.\nWait for it to finish (or close the program that runs it) and try "
                                "again."));
    }
    else
    {
        setStatus(tr("The lock file is already gone."), "status-msg-success");
    }
}

void SettingsWidget::onSetupChaoticClicked()
{
    if (isHelperBusy())
    {
        return;
    }
    if (isRepositoryEnabledInPacmanConf(chaoticAur))
    {
        QMessageBox::information(
            this, tr("Chaotic-AUR"), tr("The Chaotic-AUR repository is already set up and enabled."));
        return;
    }

    QMessageBox msgBox(this);
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setWindowTitle(tr("Setup Chaotic-AUR"));
    msgBox.setText(tr("Set up the Chaotic-AUR repository?"));
    msgBox.setInformativeText(tr("This will:\n"
                                 "1. Install chaotic-keyring and chaotic-mirrorlist from the ALG repository\n"
                                 "2. Enable the [chaotic-aur] repository in /etc/pacman.conf\n\n"
                                 "This requires an internet connection and administrator authentication."));
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::Yes);
    if (msgBox.exec() != QMessageBox::Yes)
    {
        return;
    }

    setStatus(tr("Setting up Chaotic-AUR repository..."), "status-msg-info");
    runHelperSteps({ [this]() { return m_helper->setRepositoryEnabled(QStringLiteral("chaotic-aur"), true); } },
                   [this](bool success, const QString& message)
                   {
                       reloadRepositoryState();
                       if (!success)
                       {
                           setStatus(tr("Failed to set up Chaotic-AUR."), "status-msg-error");
                           QMessageBox::critical(this, tr("Error"), tr("Failed to set up Chaotic-AUR.\n\n") + message);
                           return;
                       }
                       spdlog::info("Chaotic-AUR set up");
                       setStatus(tr("Chaotic-AUR set up successfully!"), "status-msg-success");
                       offerSystemUpgrade();
                   });
}

void SettingsWidget::onRemoveChaoticClicked()
{
    if (isHelperBusy())
    {
        return;
    }

    QMessageBox msgBox(this);
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.setWindowTitle(tr("Remove Chaotic-AUR"));
    msgBox.setText(tr("Remove the Chaotic-AUR repository?"));
    msgBox.setInformativeText(tr("This will disable the [chaotic-aur] repository in /etc/pacman.conf and remove:\n"
                                 "• chaotic-keyring\n"
                                 "• chaotic-mirrorlist\n\n"
                                 "Packages installed from Chaotic-AUR stay installed."));
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::No);
    if (msgBox.exec() != QMessageBox::Yes)
    {
        return;
    }

    // The repository first: pacman.conf must not include a mirrorlist that
    // is about to be removed.
    QList<HelperStep> steps;
    if (isRepositoryEnabledInPacmanConf(chaoticAur))
    {
        steps << [this]() { return m_helper->setRepositoryEnabled(QStringLiteral("chaotic-aur"), false); };
    }
    QStringList installed;
    for (const QString& name : { QStringLiteral("chaotic-keyring"), QStringLiteral("chaotic-mirrorlist") })
    {
        if (AlpmWrapper::instance().isPackageInstalled(name))
        {
            installed << name;
        }
    }
    if (!installed.isEmpty())
    {
        steps << [this, installed]() { return m_helper->remove(installed, false); };
    }
    if (steps.isEmpty())
    {
        QMessageBox::information(this, tr("Chaotic-AUR"), tr("Chaotic-AUR is not set up. Nothing to remove."));
        return;
    }

    setStatus(tr("Removing Chaotic-AUR..."), "status-msg-info");
    runHelperSteps(steps,
                   [this](bool success, const QString& message)
                   {
                       reloadRepositoryState();
                       AlpmWrapper::instance().release();
                       AlpmWrapper::instance().initialize();
                       if (!success)
                       {
                           setStatus(tr("Failed to remove Chaotic-AUR."), "status-msg-error");
                           QMessageBox::critical(this, tr("Error"), tr("Failed to remove Chaotic-AUR.\n\n") + message);
                           return;
                       }
                       spdlog::info("Chaotic-AUR removed");
                       setStatus(tr("Chaotic-AUR removed successfully!"), "status-msg-success");
                   });
}

void SettingsWidget::runHelperSteps(const QList<HelperStep>& steps, HelperDone done)
{
    m_helperSteps = steps;
    m_helperDone = std::move(done);
    updateHelperButtons();
    runNextHelperStep();
}

void SettingsWidget::runNextHelperStep()
{
    const HelperStep step = m_helperSteps.takeFirst();
    m_helperOperationId.clear();
    m_helperRequest = step();
}

void SettingsWidget::finishHelperSteps(bool success, const QString& message)
{
    m_helperSteps.clear();
    m_helperRequest = 0;
    m_helperOperationId.clear();
    const HelperDone done = std::exchange(m_helperDone, nullptr);
    updateHelperButtons();
    if (done)
    {
        done(success, message);
    }
}

void SettingsWidget::updateHelperButtons()
{
    const bool busy = isHelperBusy();
    m_removeChaoticButton->setEnabled(!busy);
    m_removeLockButton->setEnabled(!busy);
    for (const RepositoryOption& option : std::as_const(m_repositoryOptions))
    {
        option.checkbox->setEnabled(!busy);
    }
    // The chaotic-aur checkbox and the setup button also depend on [alg-repo].
    updateChaoticAvailability();
    m_applyButton->setEnabled(!busy && hasRepositoryChanges());
}

void SettingsWidget::onHelperOperationStarted(HelperClient::RequestId request, const QString& operationId)
{
    if (request == m_helperRequest && m_helperDone)
    {
        m_helperOperationId = operationId;
    }
}

void SettingsWidget::onHelperOperationOutput(const QString& operationId, const QString& line)
{
    if (operationId == m_helperOperationId)
    {
        spdlog::info("{}", QString("explorer-helper: %1").arg(line).toStdString());
    }
}

void SettingsWidget::onHelperOperationFinished(const QString& operationId, bool success, const QString& message)
{
    if (operationId != m_helperOperationId || !m_helperDone)
    {
        return;
    }
    if (success && !m_helperSteps.isEmpty())
    {
        runNextHelperStep();
        return;
    }
    finishHelperSteps(success, success ? QString() : helperOperationMessage(false, false, message));
}

void SettingsWidget::onHelperRequestFailed(HelperClient::RequestId request,
                                           HelperClient::RequestError /*error*/,
                                           const QString& message)
{
    if (request == m_lockRequest)
    {
        m_lockRequest = 0;
        updateHelperButtons();
        setStatus(tr("Failed to remove the lock file."), "status-msg-error");
        QMessageBox::critical(this, tr("Error"), tr("Failed to remove the lock file.\n\n") + message);
        return;
    }
    if (request == m_helperRequest && m_helperDone)
    {
        finishHelperSteps(false, message);
    }
}

void SettingsWidget::onSyncReposClicked()
{
    QMessageBox msgBox(this);
    msgBox.setIcon(QMessageBox::Question);
    msgBox.setWindowTitle(tr("Upgrade System"));
    msgBox.setText(tr("Synchronize package databases and upgrade the system?"));
    msgBox.setInformativeText(tr("This will run: pacman -Syu\n\n"
                                 "It fetches the latest package lists from all enabled repositories and installs "
                                 "all pending repository updates. Arch Linux does not support refreshing the "
                                 "package lists without upgrading."));
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::Yes);

    if (msgBox.exec() != QMessageBox::Yes)
    {
        return;
    }

    startSystemUpgrade();
}

void SettingsWidget::setStatus(const QString& text, const char* cssClass)
{
    m_statusLabel->setText(text);
    m_statusLabel->setProperty("class", cssClass);
    m_statusLabel->style()->unpolish(m_statusLabel);
    m_statusLabel->style()->polish(m_statusLabel);
    m_statusLabel->show();
}

void SettingsWidget::startSystemUpgrade()
{
    // Checked here rather than relying on PackageManager's "already in
    // progress" error, so this page reacts only to its own upgrade.
    if (PackageManager::instance().isOperationRunning())
    {
        QMessageBox::information(
            this, tr("Operation Running"), tr("Another package operation is running. Try again when it has finished."));
        return;
    }

    setStatus(tr("Upgrading the system..."), "status-msg-info");
    m_syncReposButton->setEnabled(false);
    m_systemUpgradeRunning = true;

    // Asynchronous; progress and output also appear on the Updates page.
    PackageManager::instance().updateAllPackages(PackageManager::UpgradeScope::RepositoriesOnly);
}

void SettingsWidget::onSystemUpgradeCompleted(bool success, const QString& message)
{
    if (!m_systemUpgradeRunning)
    {
        return;
    }
    m_systemUpgradeRunning = false;
    m_syncReposButton->setEnabled(true);

    // Pick up the new sync databases; [alg-repo]'s may now exist, which
    // makes chaotic-aur available.
    AlpmWrapper::instance().refreshDatabases();
    updateChaoticAvailability();

    if (success)
    {
        setStatus(tr("System upgraded successfully!"), "status-msg-success");
        spdlog::info("System upgrade from settings completed");
        QMessageBox::information(this,
                                 tr("Success"),
                                 tr("The package databases were synchronized and the system "
                                    "is up to date."));
    }
    else
    {
        setStatus(tr("System upgrade failed."), "status-msg-error");
        spdlog::error("System upgrade from settings failed");
        QMessageBox::warning(this, tr("Upgrade Failed"), message);
    }
}

void SettingsWidget::onSystemUpgradeError(const QString& error)
{
    if (!m_systemUpgradeRunning)
    {
        return;
    }
    m_systemUpgradeRunning = false;
    m_syncReposButton->setEnabled(true);
    setStatus(tr("System upgrade failed."), "status-msg-error");
    QMessageBox::critical(this, tr("Error"), error);
}

void SettingsWidget::onCancelProcessClicked()
{
    // Check if there's actually a process running
    if (!PackageManager::instance().isOperationRunning())
    {
        QMessageBox::information(this,
                                 tr("No Operation Running"),
                                 tr("There is no package operation currently running.\n"
                                    "Nothing to cancel."));
        return;
    }

    // Show confirmation dialog
    QMessageBox msgBox(this);
    msgBox.setIcon(QMessageBox::Warning);
    msgBox.setWindowTitle(tr("Cancel Running Operation"));
    msgBox.setText(tr("Are you sure you want to cancel the running package operation?"));
    msgBox.setInformativeText(
        tr("Explorer asks only its own operation to stop; other package managers are not touched. "
           "If pacman is already applying changes it finishes that step first, so the system is not left "
           "half-updated.\n\nCancelling a root operation may ask for your password again."));
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::No);

    if (msgBox.exec() != QMessageBox::Yes)
    {
        return;
    }

    // The result (cancelled, or completed because it was too far along) is
    // reported by PackageManager::operationCompleted when the process exits.
    m_statusLabel->setText(tr("Cancellation requested..."));
    m_statusLabel->setProperty("class", "status-msg-info");
    m_statusLabel->style()->unpolish(m_statusLabel);
    m_statusLabel->style()->polish(m_statusLabel);
    m_statusLabel->show();

    PackageManager::instance().cancelRunningOperation();

    spdlog::info("User requested cancellation of the running package operation from settings");
}
