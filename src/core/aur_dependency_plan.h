#ifndef AUR_DEPENDENCY_PLAN_H
#define AUR_DEPENDENCY_PLAN_H

#include "srcinfo.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <optional>

/**
 * @brief Works out what an AUR install needs, without touching the system.
 *
 * Every lookup is an injected callback, so the planner is pure and testable;
 * the app wires them to AlpmWrapper (isSatisfiedLocally, findSyncSatisfier)
 * and to an AUR .SRCINFO fetch.
 */
struct AurLookups
{
    // An installed package is, or provides, a match for the dependency string.
    std::function<bool(const QString& dependency)> isSatisfiedLocally;
    // Name of the sync-DB package pacman would install for the dependency
    // string (by name or provides), or empty.
    std::function<QString(const QString& dependency)> findSyncSatisfier;
    // The .SRCINFO of the AUR pkgbase that contains package `name`, or
    // nullopt if the AUR has no such package. Called at most once per name.
    std::function<std::optional<SrcInfo>(const QString& name)> fetchSrcInfo;
};

struct AurBuildStep
{
    QString pkgbase;
    // Which of the base's packages to install afterwards (split packages
    // that nothing asked for are built but not installed).
    QStringList packageNames;
    // True unless one of packageNames was a requested target.
    bool asDependency = true;
    SrcInfo srcinfo;
};

struct AurDependencyPlan
{
    // Sync packages to install first, as dependencies (one daemon call).
    QStringList repoPackages;
    // AUR bases in build order: each one's AUR dependencies come before it,
    // so build and install them one by one (makepkg without -s needs its
    // dependencies installed).
    QVector<AurBuildStep> aurBuilds;
    // Dependency strings (or targets) nothing provides.
    QStringList unresolvable;
    // A dependency cycle, a bad target or an unsupported architecture.
    QString error;

    [[nodiscard]] bool ok() const { return error.isEmpty() && unresolvable.isEmpty(); }
};

// Plans building `targets` (AUR package names; always built, even if
// installed, so this also serves updates). Dependencies are resolved in
// pacman's order of preference: already installed (incl. provides), then the
// sync DBs (incl. provides), then the AUR (by exact package name or a
// provides of a package the plan already builds). Unresolvable names are
// collected rather than stopping at the first one; a cycle sets `error`.
[[nodiscard]] AurDependencyPlan
planAurBuild(const QStringList& targets, const AurLookups& lookups, const QString& arch = DefaultArch);

#endif  // AUR_DEPENDENCY_PLAN_H
