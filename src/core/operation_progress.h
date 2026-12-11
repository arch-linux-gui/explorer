#ifndef OPERATION_PROGRESS_H
#define OPERATION_PROGRESS_H

#include <QString>

// Overall progress of a helper operation, as explorer-helper reports it in
// its OperationProgress signal (see src/daemon/helper_service.h). Shared by
// the helper, which fills it from pacman's progress output, and its clients.
struct OperationProgress
{
    // In the order pacman goes through them. On D-Bus a phase is the string
    // from phaseName(), so the client and helper can add phases independently.
    enum class Phase
    {
        // Resolving dependencies; nothing measurable yet.
        Preparing,
        Synchronizing,
        Downloading,
        CheckingKeys,
        CheckingIntegrity,
        LoadingFiles,
        CheckingConflicts,
        CheckingSpace,
        // Pre-transaction hooks.
        PreparingChanges,
        Installing,
        Upgrading,
        Reinstalling,
        Downgrading,
        Removing,
        RunningHooks,
        // A phase name this client does not know.
        Other,
    };

    Phase phase = Phase::Preparing;
    // 0-100 for the whole operation, or -1 while the total is unknown. Never
    // decreases during an operation, and stays below 100 until it finishes.
    int percent = -1;
    // Item `current` of `total` in this phase (packages, files, hooks), or
    // 0 of 0 when the phase has no items.
    int current = 0;
    int total = 0;
    // The package, file or hook being worked on, if there is one.
    QString item;

    friend bool operator==(const OperationProgress&, const OperationProgress&) = default;
};

namespace OperationProgressText
{

// Stable identifiers used on D-Bus ("download", "install", ...).
[[nodiscard]] QString phaseName(OperationProgress::Phase phase);
// Unknown names map to Phase::Other.
[[nodiscard]] OperationProgress::Phase phaseFromName(const QString& name);
// User-facing text for a progress report, e.g. "Installing firefox (2 of 5)".
[[nodiscard]] QString describe(const OperationProgress& progress);

}  // namespace OperationProgressText

#endif  // OPERATION_PROGRESS_H
