#include "package_grid.h"
#include "../core/result_view.h"
#include "package_card.h"
#include <QTimer>

PackageGrid::PackageGrid(QWidget* parent)
    : QWidget(parent)
    , m_layout(new QGridLayout(this))
{
    m_layout->setSpacing(15);
    m_layout->setContentsMargins(10, 10, 10, 10);
}

void PackageGrid::setPackages(const QVector<PackageInfo>& packages, const QSet<QString>& installed)
{
    clear();
    m_packages = packages;
    m_installed = installed;
    buildChunk(m_generation);
}

void PackageGrid::setInstalled(const QSet<QString>& installed)
{
    m_installed = installed;
    for (auto* card : std::as_const(m_cards))
    {
        card->updateInstallStatus(m_installed.contains(card->packageInfo().name));
    }
}

void PackageGrid::clear()
{
    ++m_generation;  // stops chunks still queued for the old list

    for (auto* card : std::as_const(m_cards))
    {
        m_layout->removeWidget(card);
        card->hide();
        card->deleteLater();
    }
    m_cards.clear();
    m_packages.clear();

    if (m_stretchRow >= 0)
    {
        m_layout->setRowStretch(m_stretchRow, 0);
        m_stretchRow = -1;
    }
}

void PackageGrid::buildChunk(quint64 generation)
{
    if (generation != m_generation)
    {
        return;
    }

    const int begin = static_cast<int>(m_cards.size());
    const int total = static_cast<int>(m_packages.size());
    const int end = ResultView::chunkEnd(begin, total, ChunkSize);

    for (int i = begin; i < end; ++i)
    {
        const PackageInfo& pkg = m_packages.at(i);
        auto* card = new PackageCard(pkg, m_installed.contains(pkg.name), this);
        connect(card, &PackageCard::clicked, this, &PackageGrid::packageClicked);

        const ResultView::GridCell cell = ResultView::gridCell(i, Columns);
        m_layout->addWidget(card, cell.row, cell.column);
        m_cards.append(card);
    }

    if (end < total)
    {
        QTimer::singleShot(0, this, [this, generation]() { buildChunk(generation); });
        return;
    }

    // Push the cards to the top.
    if (total > 0)
    {
        m_stretchRow = ResultView::gridCell(total - 1, Columns).row + 1;
        m_layout->setRowStretch(m_stretchRow, 1);
    }
}
