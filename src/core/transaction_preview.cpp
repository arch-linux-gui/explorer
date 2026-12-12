#include "transaction_preview.h"

#include <QCoreApplication>
#include <algorithm>
#include <array>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("TransactionPreview", text);
}

// The app ships no translations yet, so English plurals are picked here
// instead of relying on a numerus .qm file.
QString counted(int n, const char* one, const char* many)
{
    return n == 1 ? tr(one) : tr(many).arg(n);
}

}  // namespace

namespace TransactionPreviewText
{

QString formatSize(qint64 bytes, bool showSign)
{
    static constexpr std::array<const char*, 5> units { "B", "KiB", "MiB", "GiB", "TiB" };

    const bool negative = bytes < 0;
    // Work in double from the start: -INT64_MIN does not fit in qint64.
    double value = negative ? -static_cast<double>(bytes) : static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size())
    {
        value /= 1024.0;
        ++unit;
    }

    QString number = unit == 0 ? QString::number(static_cast<qint64>(value)) : QString::number(value, 'f', 2);
    QString sign;
    if (negative && bytes != 0)
    {
        sign = QStringLiteral("-");
    }
    else if (showSign && bytes > 0)
    {
        sign = QStringLiteral("+");
    }
    return sign + number + QLatin1Char(' ') + QLatin1String(units[unit]);
}

QString actionLabel(PreviewAction action)
{
    switch (action)
    {
    case PreviewAction::Install:
        return tr("install");
    case PreviewAction::Reinstall:
        return tr("reinstall");
    case PreviewAction::Upgrade:
        return tr("upgrade");
    case PreviewAction::Downgrade:
        return tr("downgrade");
    case PreviewAction::Remove:
        return tr("remove");
    }
    return { };
}

QString versionText(const PreviewEntry& entry)
{
    if (entry.action == PreviewAction::Remove || entry.newVersion.isEmpty())
    {
        return entry.oldVersion;
    }
    if (entry.oldVersion.isEmpty() || entry.oldVersion == entry.newVersion)
    {
        return entry.newVersion;
    }
    return entry.oldVersion + QStringLiteral(" -> ") + entry.newVersion;
}

QString summary(const TransactionPreview& preview)
{
    switch (preview.outcome)
    {
    case TransactionPreview::Outcome::Unavailable:
        return tr("The changes could not be computed in advance.");
    case TransactionPreview::Outcome::WillFail:
        return tr("pacman would refuse this operation; nothing would be changed.");
    case TransactionPreview::Outcome::Ready:
        break;
    }

    const auto count = [](const QVector<PreviewEntry>& entries, const auto& predicate)
    { return int(std::count_if(entries.begin(), entries.end(), predicate)); };

    QStringList parts;
    if (!preview.installs.isEmpty())
    {
        QStringList pulledIn;
        if (const int deps = count(preview.installs, [](const auto& e) { return !e.target && e.oldVersion.isEmpty(); });
            deps > 0)
        {
            pulledIn.append(counted(deps, "1 dependency", "%1 dependencies"));
        }
        if (const int updates
            = count(preview.installs, [](const auto& e) { return !e.target && !e.oldVersion.isEmpty(); });
            updates > 0)
        {
            pulledIn.append(counted(updates, "1 update", "%1 updates"));
        }
        QString part = counted(int(preview.installs.size()), "1 package to install", "%1 packages to install");
        if (!pulledIn.isEmpty())
        {
            part += QStringLiteral(" (") + pulledIn.join(QStringLiteral(", ")) + QLatin1Char(')');
        }
        parts.append(part);
    }
    if (!preview.removals.isEmpty())
    {
        QStringList pulledIn;
        if (const int unneeded
            = count(preview.removals, [](const auto& e) { return !e.target && e.conflictsWith.isEmpty(); });
            unneeded > 0)
        {
            pulledIn.append(counted(unneeded, "1 no longer needed", "%1 no longer needed"));
        }
        if (const int conflicting = count(preview.removals, [](const auto& e) { return !e.conflictsWith.isEmpty(); });
            conflicting > 0)
        {
            pulledIn.append(counted(conflicting, "1 in conflict", "%1 in conflict"));
        }
        QString part = counted(int(preview.removals.size()), "1 package to remove", "%1 packages to remove");
        if (!pulledIn.isEmpty())
        {
            part += QStringLiteral(" (") + pulledIn.join(QStringLiteral(", ")) + QLatin1Char(')');
        }
        parts.append(part);
    }
    if (parts.isEmpty())
    {
        return tr("Nothing to do.");
    }

    QString text = parts.join(QStringLiteral(", ")) + QLatin1Char('.');
    QStringList sizes;
    if (!preview.installs.isEmpty())
    {
        sizes.append(tr("Download: %1").arg(formatSize(preview.totalDownloadSize)));
    }
    sizes.append(tr("Installed size change: %1").arg(formatSize(preview.totalInstalledSizeDelta, true)));
    return text + QLatin1Char('\n') + sizes.join(QStringLiteral(". ")) + QLatin1Char('.');
}

}  // namespace TransactionPreviewText

namespace ConflictRemovals
{

QStringList normalized(QStringList names)
{
    names.sort();
    names.removeDuplicates();
    return names;
}

QString mismatch(const QStringList& confirmed, const QStringList& recomputed)
{
    const QStringList expected = normalized(confirmed);
    const QStringList actual = normalized(recomputed);
    if (expected == actual)
    {
        return { };
    }

    QStringList added;
    for (const QString& name : actual)
    {
        if (!expected.contains(name))
        {
            added.append(name);
        }
    }
    QStringList dropped;
    for (const QString& name : expected)
    {
        if (!actual.contains(name))
        {
            dropped.append(name);
        }
    }

    QStringList details;
    if (!added.isEmpty())
    {
        details.append(tr("now also %1").arg(added.join(QStringLiteral(", "))));
    }
    if (!dropped.isEmpty())
    {
        details.append(tr("no longer %1").arg(dropped.join(QStringLiteral(", "))));
    }
    return tr("The packages that would be removed because of conflicts are not the ones you confirmed (%1). Nothing "
              "was changed; review the installation again.")
        .arg(details.join(QStringLiteral("; ")));
}

}  // namespace ConflictRemovals
