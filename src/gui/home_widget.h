#ifndef HOME_WIDGET_H
#define HOME_WIDGET_H

#include "../utils/types.h"
#include <QFutureWatcher>
#include <QScrollArea>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <QWidget>

class PackageDetailsLauncher;
class PackageGrid;

/**
 * @brief Widget displaying featured packages on the home screen.
 *
 * libalpm is only used on the thread pool: m_featuredWatcher resolves the
 * featured list (repository, version) once, and m_statusWatcher refreshes the
 * installed badges every few seconds. Results arrive through the watchers'
 * finished signals on the GUI thread.
 *
 * Memory Management:
 * - All Qt members (widgets, watchers, timer, m_detailsLauncher) are Qt
 *   children held by non-owning pointers.
 * - Worker lambdas copy their inputs and touch nothing of this widget.
 */
class HomeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit HomeWidget(QWidget* parent = nullptr);
    ~HomeWidget() override = default;

private:
    struct FeaturedLoad
    {
        QVector<PackageInfo> packages;
        QSet<QString> installed;
    };

    void setupUi();
    static QVector<PackageInfo> featuredPackages();
    static FeaturedLoad resolveFeaturedPackages(QVector<PackageInfo> packages);
    void onFeaturedLoaded();
    void checkInstalledPackages();

    // Qt parent-child managed objects (non-owning pointers)
    QScrollArea* m_scrollArea = nullptr;
    PackageGrid* m_grid = nullptr;
    QTimer* m_updateTimer = nullptr;
    QFutureWatcher<FeaturedLoad>* m_featuredWatcher = nullptr;
    QFutureWatcher<QSet<QString>>* m_statusWatcher = nullptr;
    PackageDetailsLauncher* m_detailsLauncher = nullptr;

    bool m_featuredLoaded = false;
};

#endif  // HOME_WIDGET_H
