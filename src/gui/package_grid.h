#ifndef PACKAGE_GRID_H
#define PACKAGE_GRID_H

#include "../utils/types.h"
#include <QGridLayout>
#include <QSet>
#include <QString>
#include <QVector>
#include <QWidget>

class PackageCard;

/**
 * @brief Grid of PackageCards, built in chunks so long result lists don't
 * freeze the window.
 *
 * setPackages() builds the first chunk at once and the rest from the event
 * loop (QTimer::singleShot(0) with this as context). A newer setPackages() or
 * clear() bumps the generation, so pending chunks of an older list stop.
 * Cards get their installed badge from the set passed in; nothing here calls
 * libalpm.
 *
 * Memory: cards are Qt children of this widget; m_cards holds non-owning
 * pointers and is emptied (cards deleteLater()'d) by clear().
 */
class PackageGrid : public QWidget
{
    Q_OBJECT

public:
    explicit PackageGrid(QWidget* parent = nullptr);
    ~PackageGrid() override = default;

    void setPackages(const QVector<PackageInfo>& packages, const QSet<QString>& installed);
    // Updates the badges of built cards and of those still to be built.
    void setInstalled(const QSet<QString>& installed);
    void clear();

signals:
    void packageClicked(const PackageInfo& info);

private:
    void buildChunk(quint64 generation);

    static constexpr int Columns = 3;
    static constexpr int ChunkSize = 48;

    QGridLayout* m_layout = nullptr;
    QVector<PackageInfo> m_packages;
    QSet<QString> m_installed;
    QVector<PackageCard*> m_cards;  // non-owning, children of this
    int m_stretchRow = -1;
    quint64 m_generation = 0;
};

#endif  // PACKAGE_GRID_H
