#ifndef SEARCH_WIDGET_H
#define SEARCH_WIDGET_H

#include "../core/combined_request.h"
#include "../utils/types.h"
#include <QComboBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QVector>
#include <QWidget>

class AurHelper;
class PackageDetailsLauncher;
class PackageGrid;

/**
 * @brief Widget for searching packages across repositories.
 *
 * A search has a libalpm part (on the thread pool, through m_repoWatcher) and
 * an AUR part (AurHelper::requestSearch); both start together and feed one
 * CombinedRequest. Repository results are shown as soon as they arrive; when
 * the AUR fails they stay, with a notice. An AUR result named like a package
 * in an enabled sync DB (e.g. chaotic-aur) is hidden unless the filter is
 * "AUR", so the prebuilt package is the one offered. A new search starts a new
 * generation, cancels the old AUR request and drops late answers.
 *
 * Memory Management:
 * - All Qt members (widgets, m_repoWatcher, m_aurHelper, m_detailsLauncher)
 *   are Qt children held by non-owning pointers.
 * - The worker lambda copies its inputs and touches nothing of this widget.
 */
class SearchWidget : public QWidget
{
    Q_OBJECT

public:
    explicit SearchWidget(QWidget* parent = nullptr);
    ~SearchWidget() override = default;

    // Runs the last search again (if there was one), after StateReloader
    // reopened the databases: results then name the repositories enabled now.
    void refresh();

public slots:
    void updateRepositoryList(bool multilibEnabled, bool chaoticAurEnabled = false);

private:
    // Result of the libalpm part of a search, computed on a worker thread.
    struct RepoSearch
    {
        quint64 generation = 0;
        QVector<PackageInfo> packages;
        QSet<QString> installed;  // installed package names, for the badges
        QSet<QString> syncNames;  // every sync DB package, to drop AUR copies
    };

    void setupUi();
    void performSearch(const QString& query);
    void onRepoSearchFinished();
    void onAurSearchReceived(quint64 requestId, const QVector<PackageInfo>& results);
    void onAurSearchFailed(quint64 requestId, const QString& message);
    void showResults();
    void setSearching(bool searching);

    // Qt parent-child managed objects (non-owning pointers)
    QLineEdit* m_searchInput = nullptr;
    QPushButton* m_searchButton = nullptr;
    QComboBox* m_filterCombo = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    PackageGrid* m_grid = nullptr;
    QLabel* m_statusLabel = nullptr;
    QFutureWatcher<RepoSearch>* m_repoWatcher = nullptr;
    AurHelper* m_aurHelper = nullptr;
    PackageDetailsLauncher* m_detailsLauncher = nullptr;

    CombinedRequest<PackageInfo> m_search;
    // The query of the last search, for refresh().
    QString m_lastQuery;
    QSet<QString> m_installed;
    // Names in the enabled sync DBs when the search ran; AUR results with one
    // of them are hidden (ResultView::searchResults).
    QSet<QString> m_syncNames;
    quint64 m_aurRequestId = 0;  // 0: no AUR search in flight

private slots:
    void onSearchClicked();
    void onFilterChanged(int index);
};

#endif  // SEARCH_WIDGET_H
