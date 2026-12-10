#include "operation_progress.h"

#include <QCoreApplication>

#include <array>
#include <utility>

namespace
{

using Phase = OperationProgress::Phase;

constexpr std::array<std::pair<Phase, const char*>, 15> phaseNames { {
    { Phase::Preparing, "prepare" },
    { Phase::Synchronizing, "sync" },
    { Phase::Downloading, "download" },
    { Phase::CheckingKeys, "keyring" },
    { Phase::CheckingIntegrity, "integrity" },
    { Phase::LoadingFiles, "load" },
    { Phase::CheckingConflicts, "conflicts" },
    { Phase::CheckingSpace, "diskspace" },
    { Phase::PreparingChanges, "prehooks" },
    { Phase::Installing, "install" },
    { Phase::Upgrading, "upgrade" },
    { Phase::Reinstalling, "reinstall" },
    { Phase::Downgrading, "downgrade" },
    { Phase::Removing, "remove" },
    { Phase::RunningHooks, "hooks" },
} };

QString tr(const char* text)
{
    return QCoreApplication::translate("OperationProgress", text);
}

// "%1 (2 of 5)" when the phase has items, else the text alone.
QString withCount(const QString& text, const OperationProgress& progress)
{
    if (progress.total <= 0)
    {
        return text;
    }
    return tr("%1 (%2 of %3)").arg(text).arg(progress.current).arg(progress.total);
}

}  // namespace

namespace OperationProgressText
{

QString phaseName(Phase phase)
{
    for (const auto& [value, name] : phaseNames)
    {
        if (value == phase)
        {
            return QString::fromLatin1(name);
        }
    }
    return QStringLiteral("other");
}

Phase phaseFromName(const QString& name)
{
    for (const auto& [value, text] : phaseNames)
    {
        if (name == QLatin1String(text))
        {
            return value;
        }
    }
    return Phase::Other;
}

QString describe(const OperationProgress& progress)
{
    const QString& item = progress.item;
    switch (progress.phase)
    {
    case Phase::Preparing:
        return tr("Resolving dependencies...");
    case Phase::Synchronizing:
        return withCount(tr("Synchronizing package databases"), progress);
    case Phase::Downloading:
        return withCount(tr("Downloading packages"), progress);
    case Phase::CheckingKeys:
        return tr("Checking keys...");
    case Phase::CheckingIntegrity:
        return tr("Checking package integrity...");
    case Phase::LoadingFiles:
        return tr("Loading package files...");
    case Phase::CheckingConflicts:
        return tr("Checking for file conflicts...");
    case Phase::CheckingSpace:
        return tr("Checking available disk space...");
    case Phase::PreparingChanges:
        return tr("Preparing changes...");
    case Phase::Installing:
        return withCount(item.isEmpty() ? tr("Installing") : tr("Installing %1").arg(item), progress);
    case Phase::Upgrading:
        return withCount(item.isEmpty() ? tr("Upgrading") : tr("Upgrading %1").arg(item), progress);
    case Phase::Reinstalling:
        return withCount(item.isEmpty() ? tr("Reinstalling") : tr("Reinstalling %1").arg(item), progress);
    case Phase::Downgrading:
        return withCount(item.isEmpty() ? tr("Downgrading") : tr("Downgrading %1").arg(item), progress);
    case Phase::Removing:
        return withCount(item.isEmpty() ? tr("Removing") : tr("Removing %1").arg(item), progress);
    case Phase::RunningHooks:
        return withCount(tr("Running post-transaction hooks"), progress);
    case Phase::Other:
        break;
    }
    return tr("Working...");
}

}  // namespace OperationProgressText
