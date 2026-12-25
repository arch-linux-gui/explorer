#include "search_widget.h"
#include "../core/alpm_wrapper.h"
#include "../core/aur_helper.h"
#include "../core/result_view.h"
#include "../utils/logging.h"
#include "package_details_launcher.h"
#include "package_grid.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <QtConcurrent>

SearchWidget::SearchWidget(QWidget* parent)
    : QWidget(parent)
    , m_searchInput(new QLineEdit(this))
    , m_searchButton(new QPushButton("Search", this))
    , m_filterCombo(new QComboBox(this))
    , m_scrollArea(new QScrollArea(this))
    , m_grid(new PackageGrid())
    , m_statusLabel(new QLabel(this))
    , m_repoWatcher(new QFutureWatcher<RepoSearch>(this))
    , m_aurHelper(new AurHelper(this))
    , m_detailsLauncher(new PackageDetailsLauncher(this))
{

    setupUi();

    connect(m_repoWatcher, &QFutureWatcher<RepoSearch>::finished, this, &SearchWidget::onRepoSearchFinished);
    connect(m_aurHelper, &AurHelper::searchReceived, this, &SearchWidget::onAurSearchReceived);
    connect(m_aurHelper, &AurHelper::searchFailed, this, &SearchWidget::onAurSearchFailed);
    connect(m_grid, &PackageGrid::packageClicked, m_detailsLauncher, &PackageDetailsLauncher::open);
}

void SearchWidget::setupUi()
{
    auto* mainLayout = new QVBoxLayout(this);

    // Title
    auto* titleLabel = new QLabel("Search Packages", this);
    titleLabel->setObjectName("view-title");
    mainLayout->addWidget(titleLabel);

    // Search bar
    auto* searchLayout = new QHBoxLayout();

    m_searchInput->setPlaceholderText("Search for packages...");
    m_searchInput->setMinimumHeight(35);
    m_searchInput->setClearButtonEnabled(true);
    connect(m_searchInput, &QLineEdit::returnPressed, this, &SearchWidget::onSearchClicked);
    searchLayout->addWidget(m_searchInput, 1);

    // Filter combo
    m_filterCombo->addItem("All", "all");
    m_filterCombo->addItem("Core", "core");
    m_filterCombo->addItem("Extra", "extra");
    m_filterCombo->addItem("AUR", "AUR");
    m_filterCombo->setMinimumHeight(35);
    connect(m_filterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SearchWidget::onFilterChanged);
    searchLayout->addWidget(m_filterCombo);

    m_searchButton->setMinimumHeight(35);
    m_searchButton->setMinimumWidth(100);
    m_searchButton->setProperty("class", "primary-btn");
    connect(m_searchButton, &QPushButton::clicked, this, &SearchWidget::onSearchClicked);
    searchLayout->addWidget(m_searchButton);

    mainLayout->addLayout(searchLayout);

    // Status label
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setTextFormat(Qt::PlainText);  // may carry AUR error text
    m_statusLabel->setWordWrap(true);
    m_statusLabel->hide();
    mainLayout->addWidget(m_statusLabel);

    // Results area
    m_scrollArea->setWidget(m_grid);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    mainLayout->addWidget(m_scrollArea);
    setLayout(mainLayout);
}

void SearchWidget::onSearchClicked()
{
    const QString query = m_searchInput->text().trimmed();

    if (query.isEmpty())
    {
        m_statusLabel->setText("Please enter a search term");
        m_statusLabel->show();
        return;
    }

    // A search still running is superseded, not waited for.
    m_lastQuery = query;
    performSearch(query);
}

void SearchWidget::refresh()
{
    if (!m_lastQuery.isEmpty())
    {
        performSearch(m_lastQuery);
    }
}

void SearchWidget::performSearch(const QString& query)
{
    if (m_aurRequestId != 0)
    {
        m_aurHelper->cancel(m_aurRequestId);
        m_aurRequestId = 0;
    }
    const quint64 generation = m_search.start();
    m_installed.clear();
    m_syncNames.clear();
    m_grid->clear();

    setSearching(true);
    m_statusLabel->setText("Searching...");
    m_statusLabel->show();

    // Official repos (libalpm) on a worker. The lambda owns copies of its
    // inputs; its result reaches this widget only through m_repoWatcher.
    const QString alpmQuery = query.toLower().replace(' ', '-');
    m_repoWatcher->setFuture(QtConcurrent::run(
        [generation, alpmQuery]()
        {
            auto& alpm = AlpmWrapper::instance();
            return RepoSearch {
                generation, alpm.searchPackages(alpmQuery), alpm.installedPackageNames(), alpm.syncPackageNames()
            };
        }));

    // The AUR at the same time.
    m_aurRequestId = m_aurHelper->requestSearch(query);
}

void SearchWidget::onRepoSearchFinished()
{
    RepoSearch result = m_repoWatcher->result();
    if (!m_search.setLocal(result.generation, std::move(result.packages)))
    {
        return;  // superseded by a newer search
    }
    m_installed = std::move(result.installed);
    m_syncNames = std::move(result.syncNames);
    showResults();
}

void SearchWidget::onAurSearchReceived(quint64 requestId, const QVector<PackageInfo>& results)
{
    if (requestId != m_aurRequestId)
    {
        return;
    }
    m_aurRequestId = 0;
    if (m_search.setRemote(m_search.generation(), results))
    {
        showResults();
    }
}

void SearchWidget::onAurSearchFailed(quint64 requestId, const QString& message)
{
    if (requestId != m_aurRequestId)
    {
        return;
    }
    m_aurRequestId = 0;
    spdlog::warn("{}", (QString("AUR search failed: %1").arg(message)).toStdString());
    if (m_search.setRemoteFailed(m_search.generation(), message))
    {
        showResults();
    }
}

void SearchWidget::setSearching(bool searching)
{
    m_searchButton->setText(searching ? "Searching..." : "Search");
}

void SearchWidget::showResults()
{
    // The installed badges come with the repository part; until it is there,
    // AUR results wait so cards aren't built twice.
    if (!m_search.localDone())
    {
        return;
    }

    const QVector<PackageInfo> all
        = ResultView::searchResults(m_search.local(), m_search.remote(), m_syncNames, QStringLiteral("all"));
    const QString filter = m_filterCombo->currentData().toString();
    const QVector<PackageInfo> shown
        = ResultView::searchResults(m_search.local(), m_search.remote(), m_syncNames, filter);

    QStringList status;
    if (!m_search.remoteDone())
    {
        status.append(tr("Searching the AUR..."));
    }
    else if (m_search.remoteFailed())
    {
        status.append(tr("AUR unavailable: %1").arg(m_search.remoteError()));
    }

    if (m_search.isComplete())
    {
        setSearching(false);
        if (shown.isEmpty())
        {
            status.prepend(all.isEmpty() ? tr("No results found") : tr("No results found for selected filter"));
        }
        spdlog::info("{}", (QString("Search completed: %1 results").arg(all.size())).toStdString());
    }

    if (status.isEmpty())
    {
        m_statusLabel->hide();
    }
    else
    {
        m_statusLabel->setText(status.join('\n'));
        m_statusLabel->show();
    }

    m_grid->setPackages(shown, m_installed);
}

void SearchWidget::onFilterChanged(int index)
{
    Q_UNUSED(index);
    if (m_search.localDone())
    {
        showResults();
    }
}

void SearchWidget::updateRepositoryList(bool multilibEnabled, bool chaoticAurEnabled)
{
    // Save the current selection
    int currentIndex = m_filterCombo->currentIndex();
    QString currentFilter = m_filterCombo->itemData(currentIndex).toString();

    // Check if multilib already exists in the list
    bool multilibExists = false;
    for (int i = 0; i < m_filterCombo->count(); ++i)
    {
        if (m_filterCombo->itemData(i).toString() == "multilib")
        {
            multilibExists = true;
            break;
        }
    }

    // Check if chaotic-aur already exists in the list
    bool chaoticAurExists = false;
    for (int i = 0; i < m_filterCombo->count(); ++i)
    {
        if (m_filterCombo->itemData(i).toString() == "chaotic-aur")
        {
            chaoticAurExists = true;
            break;
        }
    }

    // Handle multilib
    if (multilibEnabled && !multilibExists)
    {
        // Add multilib to the dropdown (insert before AUR)
        int aurIndex = m_filterCombo->findData("AUR");
        if (aurIndex != -1)
        {
            m_filterCombo->insertItem(aurIndex, "Multilib", "multilib");
        }
        else
        {
            m_filterCombo->addItem("Multilib", "multilib");
        }
        spdlog::info("Added multilib repository to search filter");
    }
    else if (!multilibEnabled && multilibExists)
    {
        // Remove multilib from the dropdown
        int multilibIndex = m_filterCombo->findData("multilib");
        if (multilibIndex != -1)
        {
            m_filterCombo->removeItem(multilibIndex);
            spdlog::info("Removed multilib repository from search filter");
        }
    }

    // Handle chaotic-aur
    if (chaoticAurEnabled && !chaoticAurExists)
    {
        // Add chaotic-aur to the dropdown (insert before AUR)
        int aurIndex = m_filterCombo->findData("AUR");
        if (aurIndex != -1)
        {
            m_filterCombo->insertItem(aurIndex, "Chaotic-AUR", "chaotic-aur");
        }
        else
        {
            m_filterCombo->addItem("Chaotic-AUR", "chaotic-aur");
        }
        spdlog::info("Added chaotic-aur repository to search filter");
    }
    else if (!chaoticAurEnabled && chaoticAurExists)
    {
        // Remove chaotic-aur from the dropdown
        int chaoticAurIndex = m_filterCombo->findData("chaotic-aur");
        if (chaoticAurIndex != -1)
        {
            m_filterCombo->removeItem(chaoticAurIndex);
            spdlog::info("Removed chaotic-aur repository from search filter");
        }
    }

    // Restore previous selection if it still exists
    int newIndex = m_filterCombo->findData(currentFilter);
    if (newIndex != -1)
    {
        m_filterCombo->setCurrentIndex(newIndex);
    }
    else
    {
        // If previous selection was removed, select "All"
        m_filterCombo->setCurrentIndex(0);
    }
}
