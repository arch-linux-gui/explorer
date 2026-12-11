#include "pacman_output.h"

#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>

namespace
{

using Phase = OperationProgress::Phase;

// "(12/34) checking package integrity   [#####-----]  41%"
const QRegularExpression& stepBarPattern()
{
    static const QRegularExpression pattern(R"(^\(\s*(\d+)/\s*(\d+)\) (.*?)\s+\[[^\]]*\]\s+(\d+)%$)");
    return pattern;
}

// " firefox-1.0-1-x86_64   12.3 MiB  4.20 MiB/s 00:03 [####----]  45%", also
// " Total ( 2/12) ..." and repository names while synchronizing.
const QRegularExpression& downloadBarPattern()
{
    static const QRegularExpression pattern(
        R"(^\s*(\S.*?)\s+\d+(?:\.\d+)?\s+\S*B\s+\d+(?:\.\d+)?\s+\S*B/s\s+\S+\s+\[[^\]]*\]\s+(\d+)%$)");
    return pattern;
}

const QRegularExpression& totalPattern()
{
    static const QRegularExpression pattern(R"(^Total \(\s*(\d+)/\s*(\d+)\)$)");
    return pattern;
}

// A hook as it starts: "(1/3) Arming ConditionNeedsUpdate..."
const QRegularExpression& hookPattern()
{
    static const QRegularExpression pattern(R"(^\(\s*(\d+)/\s*(\d+)\) (.+)$)");
    return pattern;
}

struct StepPhase
{
    const char* text;  // pacman's text, C locale
    Phase phase;
    bool hasItem;  // followed by a package name
};

constexpr std::array<StepPhase, 10> stepPhases { {
    { "checking keys in keyring", Phase::CheckingKeys, false },
    { "checking package integrity", Phase::CheckingIntegrity, false },
    { "loading package files", Phase::LoadingFiles, false },
    { "checking for file conflicts", Phase::CheckingConflicts, false },
    { "checking available disk space", Phase::CheckingSpace, false },
    { "installing ", Phase::Installing, true },
    { "upgrading ", Phase::Upgrading, true },
    { "reinstalling ", Phase::Reinstalling, true },
    { "downgrading ", Phase::Downgrading, true },
    { "removing ", Phase::Removing, true },
} };

// The order phases come in; the five kinds of package change share a rank.
int rank(Phase phase)
{
    switch (phase)
    {
    case Phase::Synchronizing:
        return 0;
    case Phase::Preparing:
        return 1;
    case Phase::Downloading:
        return 2;
    case Phase::CheckingKeys:
        return 3;
    case Phase::CheckingIntegrity:
        return 4;
    case Phase::LoadingFiles:
        return 5;
    case Phase::CheckingConflicts:
        return 6;
    case Phase::CheckingSpace:
        return 7;
    case Phase::PreparingChanges:
        return 8;
    case Phase::Installing:
    case Phase::Upgrading:
    case Phase::Reinstalling:
    case Phase::Downgrading:
    case Phase::Removing:
        return 9;
    case Phase::RunningHooks:
        return 10;
    case Phase::Other:
        break;
    }
    return 1;
}

// One phase per rank, for the weight sum.
constexpr std::array<Phase, 11> rankedPhases {
    Phase::Synchronizing,     Phase::Preparing,    Phase::Downloading,       Phase::CheckingKeys,
    Phase::CheckingIntegrity, Phase::LoadingFiles, Phase::CheckingConflicts, Phase::CheckingSpace,
    Phase::PreparingChanges,  Phase::Installing,   Phase::RunningHooks
};

QString withoutEllipsis(QString text)
{
    while (text.endsWith(QLatin1Char('.')))
    {
        text.chop(1);
    }
    return text;
}

}  // namespace

PacmanOutput::Update PacmanOutput::feed(const QByteArray& chunk)
{
    Update update;
    for (const char c : chunk)
    {
        const auto byte = static_cast<unsigned char>(c);
        switch (m_escape)
        {
        case EscapeState::Escape:
            m_escape = byte == '[' ? EscapeState::Csi : EscapeState::None;
            continue;
        case EscapeState::Csi:
            // Parameters until the final byte (0x40-0x7e).
            if (byte >= 0x40 && byte <= 0x7e)
            {
                m_escape = EscapeState::None;
            }
            continue;
        case EscapeState::None:
            break;
        }

        if (byte == '\n' || byte == '\r')
        {
            endFragment(update);
        }
        else if (byte == 0x1b)
        {
            // Cursor movement: what follows is drawn elsewhere.
            endFragment(update);
            m_escape = EscapeState::Escape;
        }
        else if (byte < 0x20 && byte != '\t')
        {
            // Other control characters (bell, backspace) carry no text.
        }
        else if (m_fragment.size() < maxFragmentBytes)
        {
            m_fragment += c;
        }
    }
    return update;
}

PacmanOutput::Update PacmanOutput::finish()
{
    Update update;
    endFragment(update);
    m_escape = EscapeState::None;
    return update;
}

void PacmanOutput::endFragment(Update& update)
{
    if (m_fragment.isEmpty())
    {
        return;
    }
    QString text = QString::fromUtf8(m_fragment);
    m_fragment.clear();
    while (!text.isEmpty() && text.back().isSpace())
    {
        text.chop(1);
    }
    if (text.isEmpty())
    {
        return;
    }

    if (text.endsWith(QLatin1Char('%')))
    {
        const QRegularExpressionMatch step = stepBarPattern().match(text);
        if (step.hasMatch())
        {
            handleStepBar(
                step.captured(1).toInt(), step.captured(2).toInt(), step.captured(3), step.captured(4).toInt(), update);
            publish(update);
            return;
        }
        const QRegularExpressionMatch download = downloadBarPattern().match(text);
        if (download.hasMatch())
        {
            handleDownloadBar(download.captured(1), download.captured(2).toInt());
            publish(update);
            return;
        }
    }
    handleText(text, update);
    publish(update);
}

void PacmanOutput::handleText(const QString& text, Update& update)
{
    const QString trimmed = text.trimmed();

    if (trimmed.startsWith(QLatin1String(":: Synchronizing package databases")))
    {
        m_expectSync = true;
        enterPhase(Phase::Synchronizing);
    }
    else if (trimmed.startsWith(QLatin1String(":: Starting full system upgrade"))
             || trimmed.startsWith(QLatin1String("resolving dependencies"))
             || trimmed.startsWith(QLatin1String("checking dependencies")))
    {
        enterPhase(Phase::Preparing);
    }
    else if (trimmed.startsWith(QLatin1String("Total Download Size:")))
    {
        m_expectDownload = true;
    }
    else if (trimmed.startsWith(QLatin1String("Total Installed Size:")))
    {
        m_expectChecks = true;
        m_planKnown = true;
    }
    else if (trimmed.startsWith(QLatin1String("Total Removed Size:")))
    {
        m_removal = true;
        m_planKnown = true;
    }
    else if (trimmed.startsWith(QLatin1String(":: Retrieving packages")))
    {
        m_planKnown = true;
        enterPhase(Phase::Downloading);
    }
    else if (trimmed.startsWith(QLatin1String(":: Running pre-transaction hooks")))
    {
        m_planKnown = true;
        m_hooks = Hooks::Pre;
        enterPhase(Phase::PreparingChanges);
    }
    else if (trimmed.startsWith(QLatin1String(":: Running post-transaction hooks")))
    {
        m_planKnown = true;
        m_hooks = Hooks::Post;
        enterPhase(Phase::RunningHooks);
    }
    else if (const QRegularExpressionMatch hook = hookPattern().match(text); m_hooks != Hooks::None && hook.hasMatch())
    {
        const int current = hook.captured(1).toInt();
        const int total = hook.captured(2).toInt();
        if (total > 0)
        {
            m_current = current;
            m_total = total;
            m_item = withoutEllipsis(hook.captured(3));
            m_phaseFraction = std::clamp(static_cast<double>(current - 1) / total, 0.0, 1.0);
        }
    }
    else if ((m_phase == Phase::Synchronizing || m_phase == Phase::Downloading) && !trimmed.contains(QLatin1Char(' ')))
    {
        // A download announcing itself before its bar appears.
        if (m_phase == Phase::Synchronizing)
        {
            m_syncRepositories.insert(trimmed);
            updateSyncProgress();
        }
        return;
    }
    else if (m_phase == Phase::Synchronizing && trimmed.endsWith(QLatin1String(" is up to date")))
    {
        const QString repository = trimmed.left(trimmed.size() - int(qstrlen(" is up to date")));
        m_syncRepositories.insert(repository);
        m_syncDone.insert(repository);
        updateSyncProgress();
    }
    update.lines << text;
}

void PacmanOutput::handleStepBar(int current, int total, const QString& text, int percent, Update& update)
{
    const StepPhase* step = nullptr;
    for (const StepPhase& candidate : stepPhases)
    {
        if (candidate.hasItem ? text.startsWith(QLatin1String(candidate.text)) : text == QLatin1String(candidate.text))
        {
            step = &candidate;
            break;
        }
    }

    const bool firstDraw = text != m_lastBarText;
    m_lastBarText = text;
    if (!step)
    {
        // A step this parser does not know: keep it in the log only.
        if (firstDraw)
        {
            update.lines << QStringLiteral("(%1/%2) %3").arg(current).arg(total).arg(text);
        }
        return;
    }

    m_planKnown = true;
    m_hooks = Hooks::None;
    enterPhase(step->phase);
    const double fraction = std::clamp(percent / 100.0, 0.0, 1.0);
    if (step->hasItem)
    {
        m_current = current;
        m_total = total;
        m_item = text.mid(int(qstrlen(step->text)));
        m_phaseFraction = total > 0 ? std::clamp((current - 1 + fraction) / total, 0.0, 1.0) : fraction;
        if (firstDraw)
        {
            update.lines << QStringLiteral("(%1/%2) %3").arg(current).arg(total).arg(text);
        }
    }
    else
    {
        // pacman's percentage covers the whole check.
        m_phaseFraction = fraction;
        if (firstDraw)
        {
            update.lines << text + QStringLiteral("...");
        }
    }
}

void PacmanOutput::handleDownloadBar(const QString& name, int percent)
{
    if (m_phase == Phase::Synchronizing)
    {
        m_syncRepositories.insert(name);
        if (percent >= 100)
        {
            m_syncDone.insert(name);
        }
        updateSyncProgress();
        return;
    }

    m_planKnown = true;
    enterPhase(Phase::Downloading);
    const double fraction = std::clamp(percent / 100.0, 0.0, 1.0);
    const QRegularExpressionMatch total = totalPattern().match(name);
    if (total.hasMatch())
    {
        // Several files: pacman's own total.
        m_totalBarSeen = true;
        m_current = total.captured(1).toInt();
        m_total = total.captured(2).toInt();
        m_phaseFraction = fraction;
        return;
    }
    if (!m_totalBarSeen)
    {
        // A single file has no total bar.
        m_current = percent >= 100 ? 1 : 0;
        m_total = 1;
        m_phaseFraction = fraction;
    }
    // Per-file bars stay out of the log: pacman draws 100% for a file that
    // then fails, and says so in a line of its own.
}

void PacmanOutput::updateSyncProgress()
{
    // Repositories announce themselves as their download starts, so the
    // total can still grow.
    m_current = int(m_syncDone.size());
    m_total = int(m_syncRepositories.size());
    m_phaseFraction = m_total > 0 ? static_cast<double>(m_current) / m_total : 0.0;
}

void PacmanOutput::enterPhase(Phase phase)
{
    if (phase == m_phase)
    {
        return;
    }
    m_phase = phase;
    m_phaseFraction = 0.0;
    m_current = 0;
    m_total = 0;
    m_item.clear();
}

int PacmanOutput::weight(Phase phase) const
{
    switch (phase)
    {
    case Phase::Synchronizing:
        return m_expectSync ? 5 : 0;
    case Phase::Downloading:
        return m_expectDownload ? 60 : 0;
    case Phase::CheckingKeys:
        return m_expectChecks ? 2 : 0;
    case Phase::CheckingIntegrity:
        return m_expectChecks ? 4 : 0;
    case Phase::LoadingFiles:
        return m_expectChecks ? 1 : 0;
    case Phase::CheckingConflicts:
        return m_expectChecks ? 2 : 0;
    case Phase::CheckingSpace:
        return m_expectChecks ? 1 : 0;
    case Phase::Installing:
    case Phase::Upgrading:
    case Phase::Reinstalling:
    case Phase::Downgrading:
    case Phase::Removing:
        return m_removal ? 90 : 20;
    case Phase::RunningHooks:
        return m_removal ? 10 : 5;
    case Phase::Preparing:
    case Phase::PreparingChanges:
    case Phase::Other:
        break;
    }
    return 0;
}

int PacmanOutput::overallPercent() const
{
    if (!m_planKnown)
    {
        return -1;
    }
    double done = 0.0;
    double total = 0.0;
    const int current = rank(m_phase);
    for (const Phase phase : rankedPhases)
    {
        const int w = weight(phase);
        total += w;
        if (rank(phase) < current)
        {
            done += w;
        }
        else if (rank(phase) == current)
        {
            done += w * m_phaseFraction;
        }
    }
    if (total <= 0.0)
    {
        return -1;
    }
    // 100 is for the end of the operation, which only the helper knows.
    return std::clamp(static_cast<int>(std::floor(done * 100.0 / total)), 0, 99);
}

void PacmanOutput::publish(Update& update)
{
    OperationProgress next;
    next.phase = m_phase;
    next.percent = std::max(overallPercent(), m_progress.percent);
    next.current = m_current;
    next.total = m_total;
    next.item = m_item;
    if (next != m_progress)
    {
        m_progress = next;
        update.progressChanged = true;
    }
}
