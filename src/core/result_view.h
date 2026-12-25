#ifndef RESULT_VIEW_H
#define RESULT_VIEW_H

#include "../utils/types.h"
#include <QSet>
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

// AUR packages whose name is in none of the sync databases (`syncNames`,
// from AlpmWrapper::syncPackageNames()): a package that core, extra,
// chaotic-aur, alg-repo, ... ship prebuilt is not offered again as an AUR
// build. Names compare exactly, as pacman's do. Order is kept.
[[nodiscard]] QVector<PackageInfo> withoutRepositoryCopies(const QVector<PackageInfo>& aurPackages,
                                                           const QSet<QString>& syncNames);

// What a search shows for `filter` (a repository name, "all" or empty):
// repository results first, then the AUR results no sync database has
// (withoutRepositoryCopies). Only an explicit "AUR" filter lists every AUR
// result, the copies of repository packages included: the user asked for
// the AUR build.
[[nodiscard]] QVector<PackageInfo> searchResults(const QVector<PackageInfo>& repositoryPackages,
                                                 const QVector<PackageInfo>& aurPackages,
                                                 const QSet<QString>& syncNames,
                                                 const QString& filter);

}  // namespace ResultView

#endif  // RESULT_VIEW_H
