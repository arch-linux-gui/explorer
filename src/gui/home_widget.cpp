#include "home_widget.h"
#include "../core/alpm_wrapper.h"
#include "../utils/logging.h"
#include "package_details_launcher.h"
#include "package_grid.h"
#include <QLabel>
#include <QVBoxLayout>
#include <QtConcurrent>

HomeWidget::HomeWidget(QWidget* parent)
    : QWidget(parent)
    , m_scrollArea(new QScrollArea(this))
    , m_grid(new PackageGrid())
    , m_updateTimer(new QTimer(this))
    , m_featuredWatcher(new QFutureWatcher<FeaturedLoad>(this))
    , m_statusWatcher(new QFutureWatcher<QSet<QString>>(this))
    , m_detailsLauncher(new PackageDetailsLauncher(this))
{

    setupUi();

    connect(m_featuredWatcher, &QFutureWatcher<FeaturedLoad>::finished, this, &HomeWidget::onFeaturedLoaded);
    connect(m_statusWatcher,
            &QFutureWatcher<QSet<QString>>::finished,
            this,
            [this]() { m_grid->setInstalled(m_statusWatcher->result()); });
    connect(m_grid, &PackageGrid::packageClicked, m_detailsLauncher, &PackageDetailsLauncher::open);
    // Update installation status after the dialog closes
    connect(m_detailsLauncher,
            &PackageDetailsLauncher::dialogFinished,
            this,
            [this](const PackageInfo&, int) { checkInstalledPackages(); });

    reload();

    // Periodically check installation status
    connect(m_updateTimer, &QTimer::timeout, this, &HomeWidget::checkInstalledPackages);
    m_updateTimer->start(3000);  // Check every 3 seconds
}

void HomeWidget::reload()
{
    // Resolve the featured list against the sync DBs on a worker. A
    // resolution still running is superseded, not waited for.
    m_featuredWatcher->setFuture(QtConcurrent::run(&HomeWidget::resolveFeaturedPackages, featuredPackages()));
}

void HomeWidget::setupUi()
{
    auto* mainLayout = new QVBoxLayout(this);

    auto* titleLabel = new QLabel("Featured Packages", this);
    titleLabel->setObjectName("view-title");
    mainLayout->addWidget(titleLabel);

    m_scrollArea->setWidget(m_grid);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    mainLayout->addWidget(m_scrollArea);
    setLayout(mainLayout);
}

QVector<PackageInfo> HomeWidget::featuredPackages()
{
    // Featured packages list with initial repositories
    return { { "firefox", "Latest", "Fast, Private & Safe Web Browser", "extra" },
             { "gimp", "Latest", "GNU Image Manipulation Program", "extra" },
             { "vlc", "Latest", "Multi-platform MPEG, VCD/DVD, and DivX player", "extra" },
             { "telegram-desktop", "Latest", "Official Telegram Desktop client", "extra" },
             { "obs-studio", "Latest", "Free, open source software for live streaming and recording", "extra" },
             { "blender", "Latest", "A fully integrated 3D graphics creation suite", "extra" },
             { "spotify", "Latest", "A proprietary music streaming service", "AUR" },
             { "discord", "Latest", "All-in-one voice and text chat for gamers", "extra" },
             { "google-chrome", "Latest", "The popular web browser by Google", "AUR" },
             { "visual-studio-code-bin", "Latest", "Visual Studio Code (official binary version)", "AUR" },
             { "libreoffice-still", "Latest", "Free and Open Source Office Suite", "extra" },
             { "zoom", "Latest", "Video Conferencing and Web Conferencing Service", "AUR" } };
}

// Runs on a worker thread: only libalpm and its own arguments.
HomeWidget::FeaturedLoad HomeWidget::resolveFeaturedPackages(QVector<PackageInfo> packages)
{
    auto& alpm = AlpmWrapper::instance();

    // Fetch actual package information from repositories
    for (auto& pkg : packages)
    {
        PackageInfo repoInfo = alpm.getPackageInfo(pkg.name);

        if (!repoInfo.name.isEmpty() && !repoInfo.repository.isEmpty())
        {
            // Found in the local or an enabled sync DB (including chaotic-aur):
            // keep the full information, so a click needs no second lookup.
            pkg = repoInfo;
            spdlog::debug("{}",
                          (QString("Package %1 found in %2 repository with version %3")
                               .arg(pkg.name, pkg.repository, pkg.version))
                              .toStdString());
        }
        else if (pkg.repository.toLower() == "aur")
        {
            // Not in the enabled repositories: build it from the AUR.
            pkg.repository = "aur";
            spdlog::debug(
                "{}",
                (QString("Package %1 not found in enabled repositories, defaulting to AUR helper").arg(pkg.name))
                    .toStdString());
        }
    }

    spdlog::info("{}", (QString("Loaded %1 featured packages").arg(packages.size())).toStdString());
    return { packages, alpm.installedPackageNames() };
}

void HomeWidget::onFeaturedLoaded()
{
    if (!m_featuredWatcher->isFinished())
    {
        return;  // superseded by reload(); its own finished() follows
    }
    const FeaturedLoad load = m_featuredWatcher->result();
    m_grid->setPackages(load.packages, load.installed);
    m_featuredLoaded = true;
}

void HomeWidget::checkInstalledPackages()
{
    // Skip while the list itself is loading or the previous check still runs.
    if (!m_featuredLoaded || m_featuredWatcher->isRunning() || m_statusWatcher->isRunning())
    {
        return;
    }
    m_statusWatcher->setFuture(QtConcurrent::run([]() { return AlpmWrapper::instance().installedPackageNames(); }));
}
