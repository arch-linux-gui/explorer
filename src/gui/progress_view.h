#ifndef PROGRESS_VIEW_H
#define PROGRESS_VIEW_H

#include "../core/progress_tracker.h"

#include <QLabel>
#include <QProgressBar>

// Shows a ProgressTracker state: the text in `label`, and `bar` busy
// (indeterminate) for -1, else the percentage.
inline void showProgressState(QLabel* label, QProgressBar* bar, const ProgressTracker::State& state)
{
    label->setText(state.text);
    if (state.value < 0)
    {
        bar->setRange(0, 0);
        return;
    }
    if (bar->maximum() != 100)
    {
        bar->setRange(0, 100);
    }
    bar->setValue(state.value);
}

#endif  // PROGRESS_VIEW_H
