#include "conflict_check.h"

#include "helper_commands.h"

namespace ConflictCheck
{

bool validate(const QStringList& names, const QStringList& conflicts, QString& error)
{
    if (names.size() > maxNames || conflicts.size() > maxNames)
    {
        error = QStringLiteral("at most %1 package names").arg(maxNames);
        return false;
    }
    if (!HelperCommands::validatePackageNames(names, error))
    {
        return false;
    }
    if (conflicts.isEmpty())
    {
        error = QStringLiteral("no conflicting packages given (use Install or UpgradeAndInstall)");
        return false;
    }
    return HelperCommands::validatePackageNames(conflicts, error);
}

Result evaluate(const TransactionPreview& recomputed, const QStringList& confirmed)
{
    Result result;
    switch (recomputed.outcome)
    {
    case TransactionPreview::Outcome::Ready:
        break;
    case TransactionPreview::Outcome::WillFail:
        result.lines.append(QStringLiteral("pacman would refuse this installation:"));
        result.lines += recomputed.errors;
        return result;
    case TransactionPreview::Outcome::Unavailable:
        result.lines.append(QStringLiteral("cannot check which packages would be removed:"));
        result.lines += recomputed.errors;
        return result;
    }

    const QString mismatch = ConflictRemovals::mismatch(confirmed, recomputed.conflictRemovals);
    if (!mismatch.isEmpty())
    {
        result.lines.append(mismatch);
        return result;
    }
    result.ok = true;
    result.lines.append(QStringLiteral("Removing the conflicting packages you confirmed: %1")
                            .arg(recomputed.conflictRemovals.join(QStringLiteral(", "))));
    return result;
}

}  // namespace ConflictCheck
