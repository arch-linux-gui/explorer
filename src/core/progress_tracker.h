#ifndef PROGRESS_TRACKER_H
#define PROGRESS_TRACKER_H

#include "operation_progress.h"

#include <QString>

// What an operation's progress label and bar show, kept apart from the
// widgets so it can be unit tested. Fed with the helper's progress reports
// and the operation's output; the bar only ever moves forward, and is
// indeterminate (value -1) until a report says how far the operation is.
//
// AUR operations get no reports (their builds have no known length): their
// pipeline stages (">> Building foo 1.0-1 ... (1 of 2)") become the text.
class ProgressTracker
{
public:
    struct State
    {
        QString text;
        // 0-100, or -1 for an indeterminate bar.
        int value = -1;

        friend bool operator==(const State&, const State&) = default;
    };

    // A new operation: `text` (e.g. "Installing firefox..."), indeterminate.
    void start(const QString& text);
    // Each returns true if the state changed.
    [[nodiscard]] bool onProgress(const OperationProgress& progress);
    [[nodiscard]] bool onOutput(const QString& output);

    [[nodiscard]] const State& state() const { return m_state; }

private:
    [[nodiscard]] bool set(const State& next);

    State m_state;
};

#endif  // PROGRESS_TRACKER_H
