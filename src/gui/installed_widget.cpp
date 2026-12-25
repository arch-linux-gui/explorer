#include "installed_widget.h"
#include "../core/alpm_wrapper.h"
#include "../core/result_view.h"
#include "../utils/logging.h"
#include "package_details_launcher.h"
#include "package_grid.h"
#include "state_reloader.h"
#include <QDialog>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <QtConcurrent>

InstalledWidget::InstalledWidget(QWidget* parent)
    : QWidget(parent)
    , m_filterInput(new QLineEdit(this))
    , m_scrollArea(new QScrollArea(this))
    , m_grid(new PackageGrid())
    , m_statusLabel(new QLabel(this))
    , m_countLabel(new QLabel(this))
    , m_filterTimer(new QTimer(this))
    , m_loadWatcher(new QFutureWatcher<InstalledLoad>(this))
    , m_detailsLauncher(new PackageDetailsLauncher(this))
{

    // debounce timer (waits 300ms after last keystroke)
    m_filterTimer->setSingleShot(true);
    m_filterTimer->setInterval(300);
    connect(m_filterTimer, &QTimer::timeout, this, [this]() { filterPackages(m_filterInput->text()); });

    connect(m_loadWatcher, &QFutureWatcher<InstalledLoad>::finished, this, &InstalledWidget::onLoadFinished);
    connect(m_grid, &PackageGrid::packageClicked, m_detailsLauncher, &PackageDetailsLauncher::open);
    connect(m_detailsLauncher,
            &PackageDetailsLauncher::dialogFinished,
            this,
            [this](const PackageInfo&, int result)
            {
                // Refresh after the dialog closes in case the package was uninstalled
                if (result == QDialog::Accepted)
                {
                    refreshPackages();
                }
            });

    setupUi();
    loadInstalledPackages();
}

void InstalledWidget::setupUi()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Header
    auto* headerLayout = new QHBoxLayout();

    auto* titleLabel = new QLabel("Installed Packages", this);
    titleLabel->setObjectName("view-title");
    headerLayout->addWidget(titleLabel);
    headerLayout->addStretch();

    // Counter Label
    m_countLabel->setObjectName("package-count-label");
    headerLayout->addWidget(m_countLabel);

    auto* refreshButton = new QPushButton("Refresh", this);
    // Reopens the databases first (another pacman may have changed them);
    // MainWindow calls refreshPackages() once they are reloaded.
    connect(refreshButton, &QPushButton::clicked, this, []() { StateReloader::instance().requestReload(); });
    headerLayout->addWidget(refreshButton);

    mainLayout->addLayout(headerLayout);

    // Filter
    m_filterInput->setPlaceholderText("Filter installed packages...");
    m_filterInput->setMinimumHeight(35);
    m_filterInput->setClearButtonEnabled(true);
    connect(m_filterInput, &QLineEdit::textChanged, this, &InstalledWidget::onFilterTextChanged);
    mainLayout->addWidget(m_filterInput);

    // Status label
    m_statusLabel->setObjectName("status-message");
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setText("Loading installed packages...");
    mainLayout->addWidget(m_statusLabel);

    // Results area
    m_scrollArea->setWidget(m_grid);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    mainLayout->addWidget(m_scrollArea);
    setLayout(mainLayout);
}

void InstalledWidget::loadInstalledPackages()
{
    m_statusLabel->setText("Loading installed packages...");
    m_statusLabel->show();

    // The lambda owns copies of its inputs; its result reaches this widget
    // only through m_loadWatcher (a Qt child, finished delivered on the GUI
    // thread). Replacing the future drops a load still running.
    const quint64 generation = ++m_loadGeneration;
    m_loadWatcher->setFuture(QtConcurrent::run(
        [generation]()
        {
            InstalledLoad load;
            load.generation = generation;
            load.packages = AlpmWrapper::instance().getInstalledPackages();
            for (const auto& pkg : std::as_const(load.packages))
            {
                load.names.insert(pkg.name);
            }
            return load;
        }));
}

void InstalledWidget::onLoadFinished()
{
    InstalledLoad load = m_loadWatcher->result();
    if (load.generation != m_loadGeneration)
    {
        return;  // an older load; a newer one is on its way
    }

    m_allPackages = std::move(load.packages);
    m_installedNames = std::move(load.names);

    m_statusLabel->hide();
    filterPackages(m_filterInput->text());

    spdlog::info("{}", (QString("Loaded %1 installed packages").arg(m_allPackages.size())).toStdString());
}

void InstalledWidget::refreshPackages()
{
    m_grid->clear();
    loadInstalledPackages();
}

void InstalledWidget::filterPackages(const QString& query)
{
    if (m_loadWatcher->isRunning())
    {
        return;  // onLoadFinished() applies the current filter text
    }

    const QVector<PackageInfo> filtered = ResultView::filterByText(m_allPackages, query);

    if (query.trimmed().isEmpty())
    {
        m_countLabel->setText(QString("%1 packages installed").arg(m_allPackages.size()));
    }
    else
    {
        m_countLabel->setText(QString("%1 of %2 packages").arg(filtered.size()).arg(m_allPackages.size()));
    }

    if (filtered.isEmpty())
    {
        m_grid->clear();
        m_statusLabel->setText("No packages found");
        m_statusLabel->show();
        return;
    }

    m_statusLabel->hide();
    m_grid->setPackages(filtered, m_installedNames);
}

void InstalledWidget::onFilterTextChanged(const QString& text)
{
    Q_UNUSED(text);
    m_filterTimer->start();
}
