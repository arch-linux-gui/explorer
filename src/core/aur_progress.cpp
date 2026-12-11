#include "aur_progress.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("AurProgress", text);
}

}  // namespace

QString AurProgress::makepkgStage(const QString& line)
{
    // makepkg colours its messages only on a terminal; strip SGR codes anyway.
    static const QRegularExpression escapes(QStringLiteral("\x1b\\[[0-9;]*m"));
    QString text = line;
    text.remove(escapes);
    text = text.trimmed();
    if (!text.startsWith(QLatin1String("==> ")))
    {
        return { };
    }
    text = text.mid(4).trimmed();
    if (text.startsWith(QLatin1String("WARNING:")) || text.startsWith(QLatin1String("ERROR:")))
    {
        return { };
    }
    return text;
}

void AurProgress::startInstall()
{
    *this = AurProgress();
    update();
}

void AurProgress::startUpgrade()
{
    *this = AurProgress();
    m_upgrade = true;
    update();
}

void AurProgress::upgradingRepositories()
{
    enter(Stage::UpgradingRepositories);
}

void AurProgress::checkingUpdates()
{
    enter(Stage::CheckingUpdates);
}

void AurProgress::resolving(const QStringList& targets)
{
    m_targets = targets;
    enter(Stage::Resolving);
}

void AurProgress::fetching(const QString& pkgbase)
{
    m_fetching = pkgbase;
    enter(Stage::Fetching);
}

void AurProgress::planned(bool hasRepoDependencies, const QStringList& pkgbases)
{
    m_planned = !pkgbases.isEmpty();
    m_hasRepoDependencies = hasRepoDependencies;
    m_bases = pkgbases;
    update();
}

void AurProgress::reviewing(int index)
{
    enter(Stage::Reviewing, index);
}

void AurProgress::installingRepoDependencies()
{
    enter(Stage::InstallingRepoDependencies);
}

void AurProgress::building(int index)
{
    enter(Stage::Building, index);
}

void AurProgress::buildOutput(const QString& line)
{
    if (m_stage != Stage::Building)
    {
        return;
    }
    const QString stage = makepkgStage(line);
    if (!stage.isEmpty())
    {
        m_buildStage = stage;
        update();
    }
}

void AurProgress::installingBuilt(int index)
{
    enter(Stage::InstallingBuilt, index);
}

void AurProgress::helperProgress(const OperationProgress& progress)
{
    if (m_stage != Stage::UpgradingRepositories && m_stage != Stage::InstallingRepoDependencies
        && m_stage != Stage::InstallingBuilt)
    {
        return;
    }
    m_hasHelperProgress = true;
    m_helperProgress = progress;
    update();
}

void AurProgress::enter(Stage stage, int index)
{
    m_stage = stage;
    m_index = index;
    m_hasHelperProgress = false;
    m_helperProgress = { };
    m_buildStage.clear();
    update();
}

void AurProgress::update()
{
    int value = computeValue();
    if (value >= 0)
    {
        value = std::max(m_highest, std::min(value, 99));
        m_highest = value;
    }
    m_state = State { .text = computeText(), .value = value };
}

int AurProgress::computeValue() const
{
    const double helperFraction
        = m_hasHelperProgress && m_helperProgress.percent >= 0 ? std::min(m_helperProgress.percent, 100) / 100.0 : 0.0;

    switch (m_stage)
    {
    case Stage::Idle:
    case Stage::Resolving:
    case Stage::Fetching:
    case Stage::Building:
        // Nothing to measure.
        return -1;
    case Stage::UpgradingRepositories:
        return static_cast<int>(RepoUpgradeShare * helperFraction);
    case Stage::CheckingUpdates:
        return RepoUpgradeShare;
    case Stage::Reviewing:
    case Stage::InstallingRepoDependencies:
    case Stage::InstallingBuilt:
        break;
    }
    if (!m_planned)
    {
        return -1;
    }

    const int repoDeps = m_hasRepoDependencies ? RepoDepsWeight : 0;
    const int perBase = BuildWeight + InstallBuiltWeight;
    const int total = ResolveWeight + repoDeps + static_cast<int>(m_bases.size()) * perBase;

    double done = ResolveWeight;
    if (m_stage == Stage::InstallingRepoDependencies)
    {
        done += repoDeps * helperFraction;
    }
    else if (m_stage == Stage::InstallingBuilt)
    {
        done += repoDeps + m_index * perBase + BuildWeight + InstallBuiltWeight * helperFraction;
    }

    const int start = m_upgrade ? RepoUpgradeShare : 0;
    return start + static_cast<int>((100 - start) * done / total);
}

QString AurProgress::baseName() const
{
    return m_bases.value(m_index);
}

QString AurProgress::stepText() const
{
    if (m_bases.size() < 2)
    {
        return { };
    }
    return tr(" (step %1 of %2)").arg(m_index + 1).arg(m_bases.size());
}

QString AurProgress::computeText() const
{
    const QString helper = m_hasHelperProgress ? OperationProgressText::describe(m_helperProgress) : QString();
    const auto withDetail = [](const QString& text, const QString& detail)
    { return detail.isEmpty() ? text : tr("%1: %2").arg(text, detail); };

    switch (m_stage)
    {
    case Stage::Idle:
        return { };
    case Stage::UpgradingRepositories:
        return withDetail(tr("Upgrading the repository packages"), helper);
    case Stage::CheckingUpdates:
        return tr("Checking the AUR for updates");
    case Stage::Resolving:
        return tr("Resolving the dependencies of %1").arg(m_targets.join(QStringLiteral(", ")));
    case Stage::Fetching:
        return tr("Fetching %1 from the AUR").arg(m_fetching);
    case Stage::Reviewing:
        return tr("Waiting for you to review the PKGBUILD of %1%2").arg(baseName(), stepText());
    case Stage::InstallingRepoDependencies:
        return withDetail(tr("Installing dependencies from the repositories"), helper);
    case Stage::Building:
        return withDetail(tr("Building %1%2").arg(baseName(), stepText()), m_buildStage);
    case Stage::InstallingBuilt:
        return withDetail(tr("Installing %1%2").arg(baseName(), stepText()), helper);
    }
    return { };
}
