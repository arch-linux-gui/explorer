#include "progress_tracker.h"

#include <algorithm>

void ProgressTracker::start(const QString& text)
{
    m_state = State { .text = text, .value = -1 };
    m_hasStatus = false;
    m_highest = -1;
}

bool ProgressTracker::onProgress(const OperationProgress& progress)
{
    State next { .text = OperationProgressText::describe(progress), .value = m_state.value };
    if (progress.percent >= 0)
    {
        // Never backwards, and 100 only once the operation has finished.
        next.value = std::max(m_state.value, std::min(progress.percent, 99));
    }
    return set(next);
}

bool ProgressTracker::onOutput(const QString& output)
{
    // AUR pipeline stage lines; ">> Executing: <command>" stays in the log.
    const QString trimmed = output.trimmed();
    if (m_hasStatus)
    {
        return false;
    }
    if (!trimmed.startsWith(QLatin1String(">> ")) || trimmed.startsWith(QLatin1String(">> Executing:")))
    {
        return false;
    }
    return set(State { .text = trimmed.mid(3), .value = m_state.value });
}

bool ProgressTracker::onStatus(const QString& text, int percent)
{
    m_hasStatus = true;
    State next { .text = text, .value = -1 };
    if (percent >= 0)
    {
        next.value = std::max({ m_highest, m_state.value, std::min(percent, 99) });
    }
    return set(next);
}

bool ProgressTracker::set(const State& next)
{
    if (next == m_state)
    {
        return false;
    }
    m_state = next;
    m_highest = std::max(m_highest, m_state.value);
    return true;
}
