#ifndef CONFLICT_CHECK_H
#define CONFLICT_CHECK_H

#include "core/transaction_preview.h"

#include <QString>
#include <QStringList>

// The check InstallRemovingConflicts makes before pacman runs with --ask=4:
// the client sends the installed packages the user agreed to remove (from
// its transaction preview); the helper computes the preview again as root
// (AlpmWrapper::previewInstallFor, on the databases pacman is about to
// use) and lets pacman remove conflicting packages only if the two sets are
// equal. So pacman's "yes" to every conflict question can only remove what
// the user saw and confirmed, never a name the client made up, and a
// conflict that appears with refreshed databases stops the operation. Pure.
namespace ConflictCheck
{

// Bounds for the client's lists.
constexpr qsizetype maxNames = 64;

// False (with `error`) unless both lists are 1..maxNames valid package names.
[[nodiscard]] bool validate(const QStringList& names, const QStringList& conflicts, QString& error);

struct Result
{
    bool ok = false;
    // Output lines for the operation's log: what will be removed, or why
    // nothing runs.
    QStringList lines;
};

// `recomputed`: the helper's preview of the install (needed, removeConflicts,
// upgradeSystem as requested); `confirmed`: the client's list.
[[nodiscard]] Result evaluate(const TransactionPreview& recomputed, const QStringList& confirmed);

}  // namespace ConflictCheck

#endif  // CONFLICT_CHECK_H
