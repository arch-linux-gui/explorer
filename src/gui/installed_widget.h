#ifndef INSTALLED_WIDGET_H
#define INSTALLED_WIDGET_H

#include "../utils/types.h"
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <QWidget>

class PackageDetailsLauncher;
class PackageGrid;

/**
 * @brief Widget displaying installed packages.
 *
 * The local DB is read on the thread pool through m_loadWatcher; the result is
 * applied on the GUI thread from its finished signal. Each load carries a
 * generation, so a refresh that overtakes an older one wins.
 *
 * Memory Management:
 * - All Qt members (widgets, m_loadWatcher, m_filterTimer, m_detailsLauncher)
 *   are Qt children held by non-owning pointers.
 * - The worker lambda copies its inputs and touches nothing of this widget.
 */
class InstalledWidget : public QWidget
{
    Q_OBJECT

public:
    explicit InstalledWidget(QWidget* parent = nullptr);
    ~InstalledWidget() override = default;

    void refreshPackages();

private:
    struct InstalledLoad
    {
        quint64 generation = 0;
        QVector<PackageInfo> packages;
        QSet<QString> names;
    };

    void setupUi();
    void loadInstalledPackages();
    void onLoadFinished();
    void filterPackages(const QString& query);

    // Qt parent-child managed objects (non-owning pointers)
    QLineEdit* m_filterInput = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    PackageGrid* m_grid = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_countLabel = nullptr;
    QTimer* m_filterTimer = nullptr;
    QFutureWatcher<InstalledLoad>* m_loadWatcher = nullptr;
    PackageDetailsLauncher* m_detailsLauncher = nullptr;

    QVector<PackageInfo> m_allPackages;
    QSet<QString> m_installedNames;
    quint64 m_loadGeneration = 0;

private slots:
    void onFilterTextChanged(const QString& text);
};

#endif  // INSTALLED_WIDGET_H
