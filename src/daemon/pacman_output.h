#ifndef PACMAN_OUTPUT_H
#define PACMAN_OUTPUT_H

#include "core/operation_progress.h"

#include <QByteArray>
#include <QSet>
#include <QString>
#include <QStringList>

// Reads what pacman writes to a terminal (explorer-helper runs it on a
// pseudo-terminal, in the C.UTF-8 locale) and turns it into
//  - log lines: the text pacman prints, without its progress bars. Each bar
//    becomes one line when it starts ("(2/5) installing foo"), so the log
//    reads like pacman's output to a pipe; and
//  - OperationProgress: the phase, item i of n, and an overall percentage
//    that weights the phases (downloads count most) and never goes back.
//
// pacman redraws its bars with '\r' and, for parallel downloads, moves the
// cursor with escape sequences; both separate fragments here, and escape
// sequences are dropped. Pure and bounded (over-long fragments are cut), so
// it is unit-tested with recorded pacman output.
class PacmanOutput
{
public:
    static constexpr qsizetype maxFragmentBytes = 4096;

    struct Update
    {
        QStringList lines;
        bool progressChanged = false;
    };

    // Lines and progress from `chunk` (plus anything held over from the last
    // chunk). A fragment is handled once its end ('\n', '\r' or an escape
    // sequence) has arrived.
    [[nodiscard]] Update feed(const QByteArray& chunk);
    // Handles the held-over fragment once pacman has exited.
    [[nodiscard]] Update finish();

    [[nodiscard]] const OperationProgress& progress() const { return m_progress; }

private:
    using Phase = OperationProgress::Phase;

    enum class EscapeState
    {
        None,
        Escape,  // after ESC
        Csi,  // after ESC [
    };

    enum class Hooks
    {
        None,
        Pre,
        Post,
    };

    void endFragment(Update& update);
    void handleText(const QString& text, Update& update);
    void handleStepBar(int current, int total, const QString& text, int percent, Update& update);
    void handleDownloadBar(const QString& name, int percent);
    void updateSyncProgress();
    void enterPhase(Phase phase);
    void publish(Update& update);
    [[nodiscard]] int overallPercent() const;
    [[nodiscard]] int weight(Phase phase) const;

    QByteArray m_fragment;
    EscapeState m_escape = EscapeState::None;

    // What the transaction summary announced.
    bool m_planKnown = false;
    bool m_expectSync = false;
    bool m_expectDownload = false;
    bool m_expectChecks = false;
    bool m_removal = false;

    Phase m_phase = Phase::Preparing;
    double m_phaseFraction = 0.0;  // 0..1 within m_phase
    int m_current = 0;
    int m_total = 0;
    QString m_item;
    Hooks m_hooks = Hooks::None;
    bool m_totalBarSeen = false;
    QSet<QString> m_syncRepositories;
    QSet<QString> m_syncDone;
    QString m_lastBarText;

    OperationProgress m_progress;
};

#endif  // PACMAN_OUTPUT_H
