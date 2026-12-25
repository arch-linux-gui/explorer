#include "result_view.h"
#include <algorithm>

namespace ResultView
{

GridCell gridCell(int index, int columns)
{
    const int width = std::max(columns, 1);
    const int i = std::max(index, 0);
    return { i / width, i % width };
}

int chunkEnd(int begin, int total, int chunkSize)
{
    if (begin >= total)
    {
        return total;
    }
    const int start = std::max(begin, 0);
    return std::min(total, start + std::max(chunkSize, 1));
}

QVector<PackageInfo> filterByRepository(const QVector<PackageInfo>& packages, const QString& repository)
{
    if (repository.isEmpty() || repository.compare(QLatin1String("all"), Qt::CaseInsensitive) == 0)
    {
        return packages;
    }

    QVector<PackageInfo> filtered;
    for (const auto& pkg : packages)
    {
        if (pkg.repository.compare(repository, Qt::CaseInsensitive) == 0)
        {
            filtered.append(pkg);
        }
    }
    return filtered;
}

QVector<PackageInfo> filterByText(const QVector<PackageInfo>& packages, const QString& text)
{
    const QString needle = text.trimmed();
    if (needle.isEmpty())
    {
        return packages;
    }

    QVector<PackageInfo> filtered;
    for (const auto& pkg : packages)
    {
        if (pkg.name.contains(needle, Qt::CaseInsensitive) || pkg.description.contains(needle, Qt::CaseInsensitive))
        {
            filtered.append(pkg);
        }
    }
    return filtered;
}

QVector<PackageInfo> withoutRepositoryCopies(const QVector<PackageInfo>& aurPackages, const QSet<QString>& syncNames)
{
    QVector<PackageInfo> kept;
    kept.reserve(aurPackages.size());
    for (const auto& pkg : aurPackages)
    {
        if (!syncNames.contains(pkg.name))
        {
            kept.append(pkg);
        }
    }
    return kept;
}

QVector<PackageInfo> searchResults(const QVector<PackageInfo>& repositoryPackages,
                                   const QVector<PackageInfo>& aurPackages,
                                   const QSet<QString>& syncNames,
                                   const QString& filter)
{
    if (filter.compare(QLatin1String("aur"), Qt::CaseInsensitive) == 0)
    {
        return filterByRepository(aurPackages, filter);
    }

    QVector<PackageInfo> all = repositoryPackages;
    all.append(withoutRepositoryCopies(aurPackages, syncNames));
    return filterByRepository(all, filter);
}

}  // namespace ResultView
