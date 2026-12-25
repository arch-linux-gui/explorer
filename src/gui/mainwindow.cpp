#include "mainwindow.h"
#include "../core/alpm_wrapper.h"
#include "../core/aur_pipeline_backend.h"
#include "../core/package_manager.h"
#include "../utils/logging.h"
#include "home_widget.h"
#include "install_request_dialog.h"
#include "installed_widget.h"
#include "partial_upgrade_prompt.h"
#include "pkgbuild_review_dialog.h"
#include "search_widget.h"
#include "settings_widget.h"
#include "state_reloader.h"
#include "system_check_strip.h"
#include "updates_widget.h"
#include "utils/version.h"
#include <QAction>
#include <QApplication>
#include <QFile>
#include <QHBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_tabWidget(std::make_unique<QTabWidget>(this))
{

    // Initialize ALPM before creating widgets that might need it
    if (!AlpmWrapper::instance().initialize())
    {
        QMessageBox::critical(
            this, "Error", "Failed to initialize package manager. Please check your system configuration.");
        spdlog::error("Failed to initialize ALPM in MainWindow");
    }

    setupUi();
    loadStyleSheet();
    setupAurBackend();

    spdlog::info("MainWindow created successfully");
}

MainWindow::~MainWindow()
{
    AlpmWrapper::instance().release();
    spdlog::info("MainWindow destroyed");
}

void MainWindow::handleLaunchRequest(const LaunchRequest& request)
{
    raiseWindow(request.activationToken);
    switch (request.action)
    {
    case LaunchRequest::Action::Show:
        break;
    case LaunchRequest::Action::OpenSettings:
        m_tabWidget->setCurrentWidget(m_settingsWidget);
        break;
    case LaunchRequest::Action::Install:
        openInstallRequest(request.packages);
        break;
    }
}

void MainWindow::raiseWindow(const QString& activationToken)
{
    // On Wayland a window may only take the focus with a token from the app
    // that asked (Qt's xdg-activation support reads and clears the variable
    // when the window activates). Without one the compositor may only mark
    // the window as wanting attention.
    if (LaunchRequests::isValidActivationToken(activationToken))
    {
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
    }
    if (isMinimized())
    {
        showNormal();
    }
    show();
    raise();
    activateWindow();
}

void MainWindow::openInstallRequest(const QStringList& packages)
{
    if (m_installRequest && m_installRequest->isBusy())
    {
        m_installRequest->raise();
        showInformation(tr("Install Packages"),
                        tr("Explorer is still working on the previous installation. Try again once it has "
                           "finished.\n\nNot started: %1")
                            .arg(packages.join(QStringLiteral(", "))));
        return;
    }
    if (PackageManager::instance().isOperationRunning())
    {
        showInformation(tr("Install Packages"),
                        tr("Another operation is running. Try again once it has finished.\n\nNot started: %1")
                            .arg(packages.join(QStringLiteral(", "))));
        return;
    }
    if (m_installRequest)
    {
        m_installRequest->close();
    }

    m_tabWidget->setCurrentWidget(m_homeWidget);
    // On top of whatever dialog is open, like the AUR prompts.
    QWidget* parent = QApplication::activeModalWidget();
    auto* dialog = new InstallRequestDialog(packages, parent ? parent : this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_installRequest = dialog;
    connect(dialog,
            &InstallRequestDialog::settingsRequested,
            this,
            [this]() { m_tabWidget->setCurrentWidget(m_settingsWidget); });
    dialog->open();
}

void MainWindow::showInformation(const QString& title, const QString& text)
{
    auto* box = new QMessageBox(QMessageBox::Information, title, text, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    box->open();
}

void MainWindow::setupUi()
{
    setWindowTitle("Explorer (Beta)");
    setMinimumSize(1024, 768);
    resize(1124, 868);

    // Create widgets
    m_homeWidget = new HomeWidget(this);
    m_searchWidget = new SearchWidget(this);
    m_installedWidget = new InstalledWidget(this);
    m_updatesWidget = new UpdatesWidget(this);
    m_settingsWidget = new SettingsWidget(this);

    // Add tabs
    m_tabWidget->addTab(m_homeWidget, "Home");
    m_tabWidget->addTab(m_searchWidget, "Search");
    m_tabWidget->addTab(m_installedWidget, "Installed");
    m_tabWidget->addTab(m_updatesWidget, "Updates");
    m_tabWidget->addTab(m_settingsWidget, "Settings");

    // Connect settings signals
    connect(m_settingsWidget,
            &SettingsWidget::multilibStatusChanged,
            this,
            [this]()
            {
                m_searchWidget->updateRepositoryList(m_settingsWidget->isMultilibEnabled(),
                                                     m_settingsWidget->isChaoticAurEnabled());
            });

    connect(m_settingsWidget,
            &SettingsWidget::chaoticAurStatusChanged,
            this,
            [this]()
            {
                m_searchWidget->updateRepositoryList(m_settingsWidget->isMultilibEnabled(),
                                                     m_settingsWidget->isChaoticAurEnabled());
            });

    // Initialize search widget with current repository states
    m_searchWidget->updateRepositoryList(m_settingsWidget->isMultilibEnabled(),
                                         m_settingsWidget->isChaoticAurEnabled());

    m_tabWidget->setDocumentMode(true);
    m_tabWidget->tabBar()->setExpanding(true);

    m_tabWidget->setTabPosition(QTabWidget::North);
    m_tabWidget->setMovable(false);

    // The system checks above the tabs; the strip hides itself when all pass.
    auto* central = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    auto* stripLayout = new QHBoxLayout();
    stripLayout->setContentsMargins(8, 6, 8, 2);
    m_checkStrip = new SystemCheckStrip(central);
    stripLayout->addWidget(m_checkStrip);
    centralLayout->addLayout(stripLayout);
    centralLayout->addWidget(m_tabWidget.get());
    // The upgrade's progress is shown on the Updates page.
    connect(m_checkStrip,
            &SystemCheckStrip::systemUpdateStarted,
            this,
            [this]() { m_tabWidget->setCurrentWidget(m_updatesWidget); });
    connect(m_settingsWidget, &SettingsWidget::multilibStatusChanged, m_checkStrip, &SystemCheckStrip::recheck);
    connect(m_settingsWidget, &SettingsWidget::chaoticAurStatusChanged, m_checkStrip, &SystemCheckStrip::recheck);
    // Every page follows a reload of the databases: after Chaotic-AUR (or
    // any repository) is enabled or disabled, after every completed
    // operation, and on Refresh.
    connect(&StateReloader::instance(), &StateReloader::reloaded, this, &MainWindow::onStateReloaded);
    // A failed operation's "Set Up Keys" button runs the strip's keyring setup.
    connect(&PackageManager::instance(),
            &PackageManager::keyringSetupRequested,
            m_checkStrip,
            &SystemCheckStrip::setUpKeys);

    setCentralWidget(central);
    createMenuBar();
}

void MainWindow::onStateReloaded()
{
    // pacman.conf may have changed outside explorer too.
    m_settingsWidget->syncWithPacmanConf();
    m_homeWidget->reload();
    m_searchWidget->refresh();
    m_installedWidget->refreshPackages();
    // Not while an operation runs: the Updates page shows its progress, and
    // its end brings another reload.
    if (!PackageManager::instance().isOperationRunning())
    {
        m_updatesWidget->checkForUpdates();
    }
}

void MainWindow::setupAurBackend()
{
    auto* backend = new AurPipelineBackend();
    m_aurBackend = backend;
    connect(backend, &AurPipelineBackend::reviewRequested, this, &MainWindow::showPkgbuildReview);
    connect(backend,
            &AurPipelineBackend::reviewWithdrawn,
            this,
            [this](quint64 reviewId)
            {
                if (m_reviewDialog && m_reviewDialog->reviewId() == reviewId)
                {
                    m_reviewDialog->disconnect(this);
                    m_reviewDialog->close();
                }
            });
    connect(backend, &AurPipelineBackend::upgradeConfirmationRequested, this, &MainWindow::showUpgradeConfirmation);
    connect(backend,
            &AurPipelineBackend::upgradeConfirmationWithdrawn,
            this,
            [this](quint64 /*confirmationId*/)
            {
                if (m_upgradeConfirmation)
                {
                    m_upgradeConfirmation->disconnect(this);
                    m_upgradeConfirmation->close();
                }
            });
    PackageManager::instance().setAurBackend(backend);
}

void MainWindow::showUpgradeConfirmation(const AurUpgradeConfirmation& confirmation)
{
    if (m_upgradeConfirmation)
    {
        m_upgradeConfirmation->disconnect(this);
        m_upgradeConfirmation->close();
    }

    // On top of the dialog that started the operation (package details).
    QWidget* parent = QApplication::activeModalWidget();
    const quint64 id = confirmation.id;
    m_upgradeConfirmation = openUpdateBeforeAurInstall(parent ? parent : this,
                                                       confirmation.targets,
                                                       confirmation.repoPackages,
                                                       confirmation.plan,
                                                       this,
                                                       [this, id](bool accepted)
                                                       {
                                                           if (!m_aurBackend)
                                                           {
                                                               return;
                                                           }
                                                           if (accepted)
                                                           {
                                                               m_aurBackend->acceptUpgrade(id);
                                                           }
                                                           else
                                                           {
                                                               m_aurBackend->rejectUpgrade(id);
                                                           }
                                                       });
}

void MainWindow::showPkgbuildReview(const AurReview& review)
{
    if (m_reviewDialog)
    {
        m_reviewDialog->disconnect(this);
        m_reviewDialog->close();
    }

    // On top of the dialog that started the operation (package details).
    QWidget* parent = QApplication::activeModalWidget();
    auto* dialog = new PkgbuildReviewDialog(review, parent ? parent : this);
    m_reviewDialog = dialog;
    const quint64 reviewId = review.id;
    connect(dialog,
            &QDialog::accepted,
            this,
            [this, reviewId]()
            {
                if (m_aurBackend)
                {
                    m_aurBackend->acceptReview(reviewId);
                }
            });
    connect(dialog,
            &QDialog::rejected,
            this,
            [this, reviewId]()
            {
                if (m_aurBackend)
                {
                    m_aurBackend->rejectReview(reviewId);
                }
            });
    dialog->open();
}

void MainWindow::createMenuBar()
{
    auto* fileMenu = menuBar()->addMenu("&File");

    auto* refreshAction = new QAction("&Refresh", this);
    refreshAction->setShortcut(QKeySequence::Refresh);
    // Reopens the databases (pacman.conf, sync and local DBs as they are on
    // disk now) and reloads every page; never syncs the databases.
    connect(refreshAction, &QAction::triggered, this, []() { StateReloader::instance().requestReload(); });
    fileMenu->addAction(refreshAction);

    fileMenu->addSeparator();

    auto* quitAction = new QAction("&Quit", this);
    quitAction->setShortcut(QKeySequence::Quit);
    connect(quitAction, &QAction::triggered, this, &QMainWindow::close);
    fileMenu->addAction(quitAction);

    auto* helpMenu = menuBar()->addMenu("&Help");

    auto* aboutAction = new QAction("&About", this);
    connect(aboutAction,
            &QAction::triggered,
            this,
            [this]()
            {
                QMessageBox::about(this,
                                   "About Explorer",
                                   "Explorer (Beta)\n\n"
                                   "A modern package manager for Arch Linux\n"
                                   "Version: " APP_VERSION "\n"
                                   "Built with Qt6 and C++20\n\n"
                                   "© 2025 Arka Linux GUI");
            });
    helpMenu->addAction(aboutAction);
}

void MainWindow::loadStyleSheet()
{
    QStringList styleFiles = { ":/resource/styles/base.qss",
                               ":/resource/styles/navigation.qss",
                               ":/resource/styles/components.qss",
                               ":/resource/styles/containers.qss" };

    QString combinedStyleSheet;
    bool anyLoaded = false;

    for (const QString& path : styleFiles)
    {
        QFile file(path);
        if (file.open(QFile::ReadOnly | QFile::Text))
        {
            combinedStyleSheet += QLatin1String(file.readAll());
            file.close();
            anyLoaded = true;
        }
        else
        {
            spdlog::warn("{}", (QString("Could not load style module: %1").arg(path)).toStdString());
        }
    }

    if (anyLoaded)
    {
        qApp->setStyleSheet(combinedStyleSheet);
        spdlog::info("Modular stylesheets loaded and combined successfully from resources.");
    }
    else
    {
        spdlog::error("Failed to load any stylesheet modules from resources!");
    }
}
