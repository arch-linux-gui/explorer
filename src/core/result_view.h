#ifndef RESULT_VIEW_H
#define RESULT_VIEW_H

#include "../utils/types.h"
#include <QString>
#include <QVector>

/**
 * @brief Pure helpers for showing package lists in the card grids: filtering
 * and splitting card construction into event-loop-sized chunks.
 */
namespace ResultView
{

struct GridCell
{
    int row = 0;
    int column = 0;
};

// Row and column of the `index`-th card in a grid `columns` wide (row-major).
[[nodiscard]] GridCell gridCell(int index, int columns);

// Exclusive end of the chunk of at most `chunkSize` items starting at `begin`
// in a list of `total` items. Never past `total`; at least one item per chunk
// while begin < total.
[[nodiscard]] int chunkEnd(int begin, int total, int chunkSize);

// Packages whose repository is `repository` (case-insensitive), or all of them
// for "all" or an empty filter.
[[nodiscard]] QVector<PackageInfo> filterByRepository(const QVector<PackageInfo>& packages, const QString& repository);

// Packages whose name or description contains `text` (case-insensitive), or all
// of them for an empty (or blank) text.
[[nodiscard]] QVector<PackageInfo> filterByText(const QVector<PackageInfo>& packages, const QString& text);

}  // namespace ResultView

#endif  // RESULT_VIEW_H
