#include "../src/core/aur_dependency_plan.h"

#include <QHash>
#include <QSet>
#include <catch2/catch_test_macros.hpp>

namespace
{

// A tiny fake world: installed packages, sync packages (name -> provides),
// and AUR .SRCINFO texts keyed by package name.
struct FakeWorld
{
    QSet<QString> installed;
    QHash<QString, QStringList> sync;  // package -> provides
    QHash<QString, QString> aur;  // pkgname -> .SRCINFO
    QStringList fetched;

    void addAur(const QString& srcinfo)
    {
        const SrcInfoParseResult parsed = parseSrcInfo(srcinfo);
        REQUIRE(parsed.ok);
        for (const auto& pkg : parsed.srcinfo.packages)
        {
            aur.insert(pkg.name, srcinfo);
        }
    }

    AurLookups lookups()
    {
        AurLookups l;
        l.isSatisfiedLocally = [this](const QString& dep) { return installed.contains(dependencyName(dep)); };
        l.findSyncSatisfier = [this](const QString& dep) -> QString
        {
            const QString name = dependencyName(dep);
            if (sync.contains(name))
            {
                return name;
            }
            for (auto it = sync.constBegin(); it != sync.constEnd(); ++it)
            {
                if (it.value().contains(name))
                {
                    return it.key();
                }
            }
            return { };
        };
        l.fetchSrcInfo = [this](const QString& name) -> std::optional<SrcInfo>
        {
            fetched.append(name);
            if (!aur.contains(name))
            {
                return std::nullopt;
            }
            return parseSrcInfo(aur.value(name)).srcinfo;
        };
        return l;
    }
};

QString srcinfo(const QString& base,
                const QStringList& pkgnames,
                const QStringList& depends,
                const QStringList& makedepends = { },
                const QString& extra = { })
{
    QString text = "pkgbase = " + base + "\n\tpkgver = 1.0\n\tpkgrel = 1\n\tarch = x86_64\n" + extra;
    for (const auto& dep : depends)
    {
        text += "\tdepends = " + dep + "\n";
    }
    for (const auto& dep : makedepends)
    {
        text += "\tmakedepends = " + dep + "\n";
    }
    for (const auto& name : pkgnames)
    {
        text += "\npkgname = " + name + "\n";
    }
    return text;
}

QStringList bases(const AurDependencyPlan& plan)
{
    QStringList result;
    for (const auto& step : plan.aurBuilds)
    {
        result.append(step.pkgbase);
    }
    return result;
}

}  // namespace

TEST_CASE("planAurBuild splits repo and AUR dependencies and orders builds", "[aur_plan]")
{
    FakeWorld world;
    world.installed = { "glibc" };
    world.sync = { { "gtk3", { } }, { "rust", { "cargo" } }, { "cmake", { } } };
    world.addAur(srcinfo("app", { "app" }, { "glibc", "gtk3", "libfoo>=1.0" }, { "cargo", "cmake" }));
    world.addAur(srcinfo("libfoo", { "libfoo" }, { "libbar" }));
    world.addAur(srcinfo("libbar", { "libbar" }, { "glibc" }, { "cmake" }));

    const AurDependencyPlan plan = planAurBuild({ "app" }, world.lookups());

    REQUIRE(plan.ok());
    REQUIRE(plan.repoPackages == QStringList { "gtk3", "cmake", "rust" });
    REQUIRE(bases(plan) == QStringList { "libbar", "libfoo", "app" });
    REQUIRE(plan.aurBuilds[0].asDependency);
    REQUIRE(plan.aurBuilds[1].asDependency);
    REQUIRE_FALSE(plan.aurBuilds[2].asDependency);
    REQUIRE(plan.aurBuilds[2].packageNames == QStringList { "app" });
    REQUIRE(plan.aurBuilds[0].srcinfo.pkgbase == "libbar");
}

TEST_CASE("planAurBuild never asks the AUR for satisfied dependencies", "[aur_plan]")
{
    FakeWorld world;
    world.installed = { "glibc" };
    world.sync = { { "gtk3", { } } };
    world.addAur(srcinfo("app", { "app" }, { "glibc", "gtk3" }));

    const AurDependencyPlan plan = planAurBuild({ "app" }, world.lookups());
    REQUIRE(plan.ok());
    REQUIRE(world.fetched == QStringList { "app" });
    REQUIRE(plan.repoPackages == QStringList { "gtk3" });
}

TEST_CASE("planAurBuild collects every unresolvable dependency", "[aur_plan]")
{
    FakeWorld world;
    world.addAur(srcinfo("app", { "app" }, { "missing-one>=2", "dep" }, { "missing-two" }));
    world.addAur(srcinfo("dep", { "dep" }, { "missing-one>=2" }));

    const AurDependencyPlan plan = planAurBuild({ "app", "no-such-target" }, world.lookups());

    REQUIRE_FALSE(plan.ok());
    REQUIRE(plan.error.isEmpty());
    REQUIRE(plan.unresolvable == QStringList { "missing-one>=2", "missing-two", "no-such-target" });
}

TEST_CASE("planAurBuild rejects an AUR package whose version is too old", "[aur_plan]")
{
    FakeWorld world;
    world.addAur(srcinfo("app", { "app" }, { "libfoo>=2.0" }));
    world.addAur(srcinfo("libfoo", { "libfoo" }, { }));  // version 1.0-1

    const AurDependencyPlan plan = planAurBuild({ "app" }, world.lookups());
    REQUIRE(plan.unresolvable == QStringList { "libfoo>=2.0" });
}

TEST_CASE("planAurBuild detects dependency cycles", "[aur_plan]")
{
    FakeWorld world;
    world.addAur(srcinfo("a", { "a" }, { "b" }));
    world.addAur(srcinfo("b", { "b" }, { "c" }));
    world.addAur(srcinfo("c", { "c" }, { "a" }));

    const AurDependencyPlan plan = planAurBuild({ "a" }, world.lookups());

    REQUIRE_FALSE(plan.ok());
    REQUIRE(plan.error.contains("a -> b -> c -> a"));
    REQUIRE(plan.aurBuilds.isEmpty());
    REQUIRE(plan.repoPackages.isEmpty());
}

TEST_CASE("planAurBuild handles split packages", "[aur_plan]")
{
    FakeWorld world;
    world.sync = { { "python", { } } };
    // foo-docs depends on its sibling foo: built together, not a cycle.
    world.addAur("pkgbase = foo\n\tpkgver = 2\n\tpkgrel = 1\n\tarch = x86_64\n\tmakedepends = python\n"
                 "\npkgname = foo\n\tdepends = libbar\n\tprovides = foo-api=2\n"
                 "\npkgname = foo-docs\n\tarch = any\n\tdepends = foo\n");
    world.addAur(srcinfo("libbar", { "libbar" }, { }));
    world.addAur(srcinfo("app", { "app" }, { "foo-api>=2" }));

    SECTION("target is one split package")
    {
        const AurDependencyPlan plan = planAurBuild({ "foo-docs" }, world.lookups());
        REQUIRE(plan.ok());
        // foo's own depends count: makepkg checks every split package's depends.
        REQUIRE(bases(plan) == QStringList { "libbar", "foo" });
        REQUIRE(plan.aurBuilds[1].packageNames == QStringList { "foo-docs" });
        REQUIRE_FALSE(plan.aurBuilds[1].asDependency);
    }
    SECTION("dependency through provides of an already planned base")
    {
        const AurDependencyPlan plan = planAurBuild({ "foo-docs", "app" }, world.lookups());
        REQUIRE(plan.ok());
        REQUIRE(bases(plan) == QStringList { "libbar", "foo", "app" });
        REQUIRE(plan.aurBuilds[1].packageNames == QStringList { "foo-docs", "foo" });
        REQUIRE_FALSE(plan.aurBuilds[1].asDependency);
        REQUIRE(plan.repoPackages == QStringList { "python" });
    }
    SECTION("each base appears once")
    {
        const AurDependencyPlan plan = planAurBuild({ "foo", "foo-docs" }, world.lookups());
        REQUIRE(bases(plan) == QStringList { "libbar", "foo" });
        REQUIRE(plan.aurBuilds[1].packageNames == QStringList { "foo", "foo-docs" });
    }
}

TEST_CASE("planAurBuild uses arch-specific dependencies and checks arch", "[aur_plan]")
{
    FakeWorld world;
    world.sync = { { "lib32-glibc", { } }, { "arm-lib", { } } };
    world.addAur("pkgbase = bin\n\tpkgver = 1\n\tpkgrel = 1\n\tarch = x86_64\n\tarch = aarch64\n"
                 "\tdepends_x86_64 = lib32-glibc\n\tdepends_aarch64 = arm-lib\n\npkgname = bin\n");

    REQUIRE(planAurBuild({ "bin" }, world.lookups(), "x86_64").repoPackages == QStringList { "lib32-glibc" });
    REQUIRE(planAurBuild({ "bin" }, world.lookups(), "aarch64").repoPackages == QStringList { "arm-lib" });

    const AurDependencyPlan riscv = planAurBuild({ "bin" }, world.lookups(), "riscv64");
    REQUIRE_FALSE(riscv.ok());
    REQUIRE(riscv.error.contains("riscv64"));
}
