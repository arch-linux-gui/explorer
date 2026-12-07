#include "transaction_preview.h"

#include <QCoreApplication>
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

    const auto countPulledIn = [](const QVector<PreviewEntry>& entries)
    {
        int n = 0;
        for (const auto& entry : entries)
        {
            n += entry.target ? 0 : 1;
        }
        return n;
    };

    QStringList parts;
    if (!preview.installs.isEmpty())
    {
        QString part = counted(int(preview.installs.size()), "1 package to install", "%1 packages to install");
        if (const int deps = countPulledIn(preview.installs); deps > 0)
        {
            part += QStringLiteral(" ") + counted(deps, "(1 dependency)", "(%1 dependencies)");
        }
        parts.append(part);
    }
    if (!preview.removals.isEmpty())
    {
        QString part = counted(int(preview.removals.size()), "1 package to remove", "%1 packages to remove");
        if (const int deps = countPulledIn(preview.removals); deps > 0)
        {
            part += QStringLiteral(" ") + counted(deps, "(1 no longer needed)", "(%1 no longer needed)");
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
