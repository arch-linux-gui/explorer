#include "aur_dependency_plan.h"

#include <QCoreApplication>
#include <QHash>

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("AurDependencyPlan", text);
}

class Planner
{
public:
    Planner(const AurLookups& lookups, const QString& arch)
        : m_lookups(lookups)
        , m_arch(arch)
    {
    }

    AurDependencyPlan run(const QStringList& targets)
    {
        for (const auto& target : targets)
        {
            const QString name = dependencyName(target);
            const std::optional<SrcInfo> srcinfo = fetch(name);
            const SrcInfoPackage* pkg = srcinfo ? srcinfo->packageSatisfying(target) : nullptr;
            if (!pkg)
            {
                addUnresolvable(target);
                continue;
            }
            const QString base = addBase(*srcinfo);
            require(base, pkg->name, false);
            if (!visit(base))
            {
                break;
            }
        }

        if (!m_plan.error.isEmpty())
        {
            m_plan.aurBuilds.clear();
            m_plan.repoPackages.clear();
            return m_plan;
        }

        for (const auto& base : std::as_const(m_order))
        {
            m_plan.aurBuilds.push_back(m_bases.value(base));
        }
        return m_plan;
    }

private:
    enum class State
    {
        New,
        Visiting,
        Done
    };

    std::optional<SrcInfo> fetch(const QString& name)
    {
        auto it = m_fetched.constFind(name);
        if (it == m_fetched.constEnd())
        {
            it = m_fetched.insert(name, m_lookups.fetchSrcInfo ? m_lookups.fetchSrcInfo(name) : std::nullopt);
        }
        return *it;
    }

    QString addBase(const SrcInfo& srcinfo)
    {
        if (!m_bases.contains(srcinfo.pkgbase))
        {
            AurBuildStep step;
            step.pkgbase = srcinfo.pkgbase;
            step.srcinfo = srcinfo;
            m_bases.insert(srcinfo.pkgbase, step);
        }
        return srcinfo.pkgbase;
    }

    void require(const QString& base, const QString& pkgname, bool asDependency)
    {
        AurBuildStep& step = m_bases[base];
        if (!step.packageNames.contains(pkgname))
        {
            step.packageNames.append(pkgname);
        }
        if (!asDependency)
        {
            step.asDependency = false;
        }
    }

    void addUnresolvable(const QString& dependency)
    {
        if (!m_plan.unresolvable.contains(dependency))
        {
            m_plan.unresolvable.append(dependency);
        }
    }

    // A base already in the plan that satisfies `dependency`, or empty.
    QString plannedBaseFor(const QString& dependency, QString* pkgname) const
    {
        for (auto it = m_bases.constBegin(); it != m_bases.constEnd(); ++it)
        {
            if (const SrcInfoPackage* pkg = it->srcinfo.packageSatisfying(dependency))
            {
                *pkgname = pkg->name;
                return it.key();
            }
        }
        return { };
    }

    // Depth-first: dependencies are appended to m_order before `base`.
    [[nodiscard]] bool visit(const QString& base)
    {
        const State state = m_state.value(base, State::New);
        if (state == State::Done)
        {
            return true;
        }
        if (state == State::Visiting)
        {
            m_stack.append(base);
            m_plan.error = tr("Dependency cycle between AUR packages: %1").arg(m_stack.join(QStringLiteral(" -> ")));
            return false;
        }

        m_state.insert(base, State::Visiting);
        m_stack.append(base);

        const SrcInfo srcinfo = m_bases.value(base).srcinfo;
        for (const auto& pkgname : m_bases.value(base).packageNames)
        {
            const SrcInfoPackage* pkg = srcinfo.package(pkgname);
            if (pkg && !pkg->supportsArch(m_arch))
            {
                m_plan.error = tr("%1 is not available for %2").arg(pkgname, m_arch);
                return false;
            }
        }

        const QStringList dependencies = srcinfo.buildDependencies(m_arch);
        for (const auto& dependency : dependencies)
        {
            if (!resolve(base, dependency))
            {
                return false;
            }
        }

        m_stack.removeLast();
        m_state.insert(base, State::Done);
        m_order.append(base);
        return true;
    }

    [[nodiscard]] bool resolve(const QString& fromBase, const QString& dependency)
    {
        // Built together with the package that needs it (split siblings).
        if (m_bases.value(fromBase).srcinfo.packageSatisfying(dependency))
        {
            return true;
        }
        if (m_lookups.isSatisfiedLocally && m_lookups.isSatisfiedLocally(dependency))
        {
            return true;
        }
        if (m_lookups.findSyncSatisfier)
        {
            const QString repoPkg = m_lookups.findSyncSatisfier(dependency);
            if (!repoPkg.isEmpty())
            {
                if (!m_plan.repoPackages.contains(repoPkg))
                {
                    m_plan.repoPackages.append(repoPkg);
                }
                return true;
            }
        }

        QString pkgname;
        QString base = plannedBaseFor(dependency, &pkgname);
        if (base.isEmpty())
        {
            const std::optional<SrcInfo> srcinfo = fetch(dependencyName(dependency));
            const SrcInfoPackage* pkg = srcinfo ? srcinfo->packageSatisfying(dependency) : nullptr;
            if (!pkg)
            {
                addUnresolvable(dependency);
                return true;  // keep collecting the other problems
            }
            pkgname = pkg->name;
            base = addBase(*srcinfo);
        }

        require(base, pkgname, true);
        return visit(base);
    }

    const AurLookups& m_lookups;
    QString m_arch;
    AurDependencyPlan m_plan;
    QHash<QString, std::optional<SrcInfo>> m_fetched;
    QHash<QString, AurBuildStep> m_bases;
    QHash<QString, State> m_state;
    QStringList m_order;
    QStringList m_stack;
};

}  // namespace

AurDependencyPlan planAurBuild(const QStringList& targets, const AurLookups& lookups, const QString& arch)
{
    return Planner(lookups, arch).run(targets);
}
