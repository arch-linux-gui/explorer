// AurPipelineBackend orchestration against fakes: a fake helper
// (HelperOperations), fake git and makepkg scripts driven by fixture
// directories, and in-memory dependency lookups. Nothing touches the host's
// pacman or the AUR. The real helper is exercised in test_helper_integration.
#include "../src/core/aur_pipeline_backend.h"
#include "../src/core/helper_operations.h"
#include "test_app.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace
{

// clone copies $d/aur/<name>/ (or makes an empty repository, as the AUR does
// for unknown names); every call is logged to $d/log.
const char* FakeGit = R"SH(#!/bin/bash
d="$(dirname "$0")"
echo "git $*" >> "$d/log"
case "$1" in
  clone)
    dir="${@: -1}"; url="${@: -2:1}"; name="$(basename "$url" .git)"
    mkdir -p "$dir/.git"
    [ -d "$d/aur/$name" ] && cp -r "$d/aur/$name/." "$dir/" ;;
  -C)
    case "$3" in
      rev-parse) echo 1111 ;;
      pull) echo "Already up to date." ;;
    esac ;;
esac
)SH";

// Builds a file per pkgname in .SRCINFO plus a -debug package.
const char* FakeMakepkg = R"SH(#!/bin/bash
d="$(dirname "$0")"
base="$(basename "$PWD")"
names() { sed -n 's/^pkgname = //p' .SRCINFO; echo "$base-debug"; }
case "$1" in
  --noconfirm)
    echo "build $base" >> "$d/log"
    if [ -e "$d/slow-build" ]; then sleep 30; fi
    if [ -e "$d/fail-build-$base" ]; then echo "==> ERROR: A failure occurred in build()." >&2; exit 4; fi
    echo "==> Making package: $base 1.0-1"
    for n in $(names); do touch "$PWD/$n-1.0-1-x86_64.pkg.tar.zst"; done ;;
  --packagelist)
    for n in $(names); do echo "$PWD/$n-1.0-1-x86_64.pkg.tar.zst"; done ;;
  *) echo "unexpected makepkg $*" >> "$d/log"; exit 1 ;;
esac
)SH";

class FakeHelper : public HelperOperations
{
public:
    using HelperOperations::HelperOperations;

    RequestId install(const QStringList& names, bool asDeps) override
    {
        return start(QStringLiteral("install%1 %2").arg(asDeps ? " --asdeps" : "", names.join(' ')), names);
    }
    RequestId upgradeAndInstallDeps(const QStringList& names) override
    {
        return start(QStringLiteral("upgradeAndInstallDeps %1").arg(names.join(' ')), names);
    }
    RequestId installBuilt(const QList<QDBusUnixFileDescriptor>& files, bool asDeps) override
    {
        QStringList fileNames;
        QStringList packages;
        for (const auto& file : files)
        {
            // The descriptor must be a readable open file of the built package.
            const QString path = QFile::symLinkTarget(QStringLiteral("/proc/self/fd/%1").arg(file.fileDescriptor()));
            fileNames << QFileInfo(path).fileName();
            packages << packageNameFromFile(path);
        }
        return start(QStringLiteral("installBuilt%1 %2").arg(asDeps ? " --asdeps" : "", fileNames.join(' ')), packages);
    }
    RequestId upgrade() override { return start(QStringLiteral("upgrade"), { }); }
    RequestId cancel(const QString& operationId) override
    {
        cancels << operationId;
        return ++m_nextRequest;
    }

    // Finishes the held operation.
    void release(bool success)
    {
        const QString id = m_held;
        m_held.clear();
        emit operationFinished(id, success, success ? QString() : QStringLiteral("pacman exited with code 1"));
    }

    QStringList calls;
    QStringList cancels;
    QSet<QString>* installed = nullptr;
    bool hold = false;
    bool failNext = false;
    bool refuseNext = false;
    QString m_held;

private:
    RequestId start(const QString& call, const QStringList& packages)
    {
        calls << call;
        const RequestId request = ++m_nextRequest;
        const bool refuse = std::exchange(refuseNext, false);
        const bool fail = std::exchange(failNext, false);
        const bool held = hold;
        QTimer::singleShot(0,
                           this,
                           [this, request, refuse, fail, held, packages]()
                           {
                               if (refuse)
                               {
                                   emit requestFailed(request, QStringLiteral("Authorization failed"));
                                   return;
                               }
                               const QString id = QStringLiteral("op%1").arg(request);
                               emit operationStarted(request, id);
                               emit operationOutput(id, QStringLiteral("fake pacman output"));
                               OperationProgress progress;
                               progress.phase = OperationProgress::Phase::Installing;
                               progress.percent = 50;
                               emit operationProgress(id, progress);
                               if (held)
                               {
                                   m_held = id;
                                   return;
                               }
                               if (!fail && installed)
                               {
                                   for (const auto& name : packages)
                                   {
                                       installed->insert(name);
                                   }
                               }
                               emit operationFinished(
                                   id, !fail, fail ? QStringLiteral("pacman exited with code 1") : QString());
                           });
        return request;
    }

    RequestId m_nextRequest = 0;
};

struct Fixture
{
    Fixture()
    {
        TestApp::ensure();
        write("git", FakeGit, true);
        write("makepkg", FakeMakepkg, true);
        helper = new FakeHelper();
        helper->installed = &installed;

        AurPipelineServices services;
        services.isSatisfiedLocally = [this](const QString& dep) { return installed.contains(dependencyName(dep)); };
        services.findSyncSatisfier = [this](const QString& dep) { return sync.value(dependencyName(dep)); };
        services.refreshDatabases = [this]() { ++refreshes; };
        services.lookupPackageBases
            = [this](const QStringList& names, const AurPipelineServices::PackageBasesDone& done)
        {
            lookups << names;
            QTimer::singleShot(0,
                               &context,
                               [this, names, done]()
                               {
                                   QHash<QString, QString> bases;
                                   for (const auto& name : names)
                                   {
                                       if (aurBases.contains(name))
                                       {
                                           bases.insert(name, aurBases.value(name));
                                       }
                                   }
                                   done(bases, QString());
                               });
        };
        services.findAurUpdates = [this](const AurPipelineServices::UpdatesDone& done)
        { QTimer::singleShot(0, &context, [this, done]() { done(updates, QString()); }); };
        services.findPendingUpdates = [this](const AurPipelineServices::PendingUpdatesDone& done)
        {
            ++pendingScans;
            QTimer::singleShot(0, &context, [this, done]() { done(pending); });
        };
        services.buildJobConfig.gitProgram = path("git");
        services.buildJobConfig.makepkgProgram = path("makepkg");
        services.buildJobConfig.cacheRoot = path("cache");
        services.buildJobConfig.aurUrl = "https://aur.example.org";
        services.buildJobConfig.runningAsRoot = [] { return false; };

        backend = std::make_unique<AurPipelineBackend>(helper, services);
        QObject::connect(backend.get(), &AurBackend::output, &context, [this](const QString& t) { output += t; });
        QObject::connect(backend.get(),
                         &AurBackend::progress,
                         &context,
                         [this](const QString& text, int percent) { progress.append({ text, percent }); });
        QObject::connect(backend.get(),
                         &AurBackend::finished,
                         &context,
                         [this](bool ok, const QString& message)
                         {
                             done = true;
                             success = ok;
                             result = message;
                         });
        QObject::connect(backend.get(),
                         &AurPipelineBackend::reviewRequested,
                         &context,
                         [this](const AurReview& review)
                         {
                             reviews << review;
                             if (autoAccept)
                             {
                                 backend->acceptReview(review.id);
                             }
                         });
        QObject::connect(
            backend.get(), &AurPipelineBackend::reviewWithdrawn, &context, [this](quint64 id) { withdrawn << id; });
        QObject::connect(backend.get(),
                         &AurPipelineBackend::upgradeConfirmationRequested,
                         &context,
                         [this](const AurUpgradeConfirmation& confirmation) { confirmations << confirmation; });
        QObject::connect(backend.get(),
                         &AurPipelineBackend::upgradeConfirmationWithdrawn,
                         &context,
                         [this](quint64 id) { confirmationsWithdrawn << id; });
    }

    void write(const QString& name, const QByteArray& data, bool executable = false) const
    {
        QDir().mkpath(QFileInfo(path(name)).path());
        QFile file(path(name));
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(data);
        file.close();
        if (executable)
        {
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
    }

    // An AUR repository: pkgbase with its pkgnames and pkgbase-level depends.
    void addAur(const QString& base,
                const QStringList& pkgnames,
                const QStringList& depends = { },
                const QStringList& makedepends = { })
    {
        QString srcinfo = QStringLiteral("pkgbase = %1\n\tpkgver = 1.0\n\tpkgrel = 1\n\tarch = x86_64\n").arg(base);
        for (const auto& dep : depends)
        {
            srcinfo += QStringLiteral("\tdepends = %1\n").arg(dep);
        }
        for (const auto& dep : makedepends)
        {
            srcinfo += QStringLiteral("\tmakedepends = %1\n").arg(dep);
        }
        for (const auto& name : pkgnames)
        {
            srcinfo += QStringLiteral("\npkgname = %1\n").arg(name);
            aurBases.insert(name, base);
        }
        write("aur/" + base + "/.SRCINFO", srcinfo.toUtf8());
        write("aur/" + base + "/PKGBUILD", QStringLiteral("pkgbase=%1\n# build script\n").arg(base).toUtf8());
    }

    [[nodiscard]] QString path(const QString& name) const { return m_dir.path() + '/' + name; }

    [[nodiscard]] QStringList builds() const
    {
        QFile file(path("log"));
        if (!file.open(QIODevice::ReadOnly))
        {
            return { };
        }
        QStringList result;
        for (const auto& line : QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts))
        {
            if (line.startsWith("build ") || line.startsWith("unexpected"))
            {
                result << line;
            }
        }
        return result;
    }

    bool waitReviews(int count)
    {
        TestApp::waitFor([this, count] { return reviews.size() >= count || done; });
        return reviews.size() >= count;
    }
    bool waitConfirmation()
    {
        TestApp::waitFor([this] { return !confirmations.isEmpty() || !reviews.isEmpty() || done; });
        return !confirmations.isEmpty();
    }
    bool waitDone()
    {
        return TestApp::waitFor([this] { return done; });
    }

    QTemporaryDir m_dir;
    QObject context;
    FakeHelper* helper;
    std::unique_ptr<AurPipelineBackend> backend;

    QSet<QString> installed { "glibc" };
    QHash<QString, QString> sync;
    QHash<QString, QString> aurBases;
    QStringList updates;
    QList<QStringList> lookups;
    int refreshes = 0;

    // What findPendingUpdates answers, and how often it was asked.
    QVector<UpdateInfo> pending;
    int pendingScans = 0;
    QList<AurUpgradeConfirmation> confirmations;
    QList<quint64> confirmationsWithdrawn;

    bool autoAccept = false;
    QList<AurReview> reviews;
    QList<quint64> withdrawn;
    QString output;
    QList<std::pair<QString, int>> progress;
    bool done = false;
    bool success = false;
    QString result;
};

}  // namespace

TEST_CASE("packageNameFromFile and selectPackageFiles", "[aur_pipeline]")
{
    CHECK(packageNameFromFile("/c/foo-1.0-1-x86_64.pkg.tar.zst") == "foo");
    CHECK(packageNameFromFile("/c/foo-bar-baz-2:1.0.r5.gabc-3-any.pkg.tar.xz") == "foo-bar-baz");
    CHECK(packageNameFromFile("/c/foo-debug-1.0-1-x86_64.pkg.tar") == "foo-debug");
    CHECK(packageNameFromFile("/c/foo.tar.gz").isEmpty());
    CHECK(packageNameFromFile("/c/foo-1.0-x86_64.pkg.tar.zst").isEmpty());

    const QStringList files { "/c/foo-1.0-1-x86_64.pkg.tar.zst",
                              "/c/foo-debug-1.0-1-x86_64.pkg.tar.zst",
                              "/c/foo-docs-1.0-1-any.pkg.tar.zst" };
    CHECK(selectPackageFiles(files, { "foo-docs", "foo" })
          == QStringList { "/c/foo-docs-1.0-1-any.pkg.tar.zst", "/c/foo-1.0-1-x86_64.pkg.tar.zst" });
    CHECK(selectPackageFiles(files, { "bar" }).isEmpty());
}

TEST_CASE("describeAurPlan lists repo dependencies and the build order", "[aur_pipeline]")
{
    AurDependencyPlan plan;
    plan.repoPackages = { "vim", "cmake" };
    AurBuildStep lib;
    lib.pkgbase = "libfoo";
    lib.packageNames = { "libfoo" };
    lib.srcinfo.pkgbase = "libfoo";
    lib.srcinfo.baseFields = { { "pkgver", { "2.0" } }, { "pkgrel", { "1" } } };
    AurBuildStep app = lib;
    app.pkgbase = "app";
    app.packageNames = { "app-gui" };
    app.asDependency = false;
    plan.aurBuilds = { lib, app };

    const QString text = describeAurPlan(plan);
    CHECK(text.contains("vim, cmake"));
    CHECK(text.contains("1. libfoo 2.0-1, as a dependency"));
    CHECK(text.contains("2. app 2.0-1 (app-gui)\n"));

    plan.repoPackages.clear();
    CHECK(describeAurPlan(plan).contains("No packages from the repositories"));
}

TEST_CASE("AurPipelineBackend builds and installs only after the review", "[aur_pipeline]")
{
    Fixture f;
    f.addAur("foo", { "foo" }, { "glibc" });

    f.backend->install("foo");
    REQUIRE(f.backend->isRunning());
    REQUIRE(f.waitReviews(1));
    REQUIRE_FALSE(f.done);

    const AurReview review = f.reviews.first();
    CHECK(review.pkgbase == "foo");
    CHECK(review.packageNames == QStringList { "foo" });
    CHECK(review.version == "1.0-1");
    CHECK(review.pkgbuild.contains("# build script"));
    CHECK(review.diff.isEmpty());
    CHECK(review.step == 1);
    CHECK(review.stepCount == 1);
    CHECK(review.planSummary.contains("1. foo 1.0-1"));
    CHECK_FALSE(review.asDependency);

    // Nothing is built or installed while the review is open.
    TestApp::waitFor([] { return false; }, 200);
    REQUIRE(f.builds().isEmpty());
    REQUIRE(f.helper->calls.isEmpty());
    REQUIRE(f.backend->state() == AurPipelineBackend::State::Reviewing);

    f.backend->acceptReview(review.id + 1);  // stale id: ignored
    REQUIRE(f.backend->state() == AurPipelineBackend::State::Reviewing);
    f.backend->acceptReview(review.id);
    REQUIRE(f.waitDone());
    INFO(f.result.toStdString());
    REQUIRE(f.success);
    CHECK(f.result.contains("foo was built and installed"));
    CHECK(f.builds() == QStringList { "build foo" });
    // The -debug package is built but not installed.
    CHECK(f.helper->calls == QStringList { "installBuilt foo-1.0-1-x86_64.pkg.tar.zst" });
    CHECK(f.output.contains(">> Building foo 1.0-1"));
    CHECK(f.output.contains("fake pacman output"));
    CHECK(f.lookups == QList<QStringList> { { "foo" } });
    CHECK_FALSE(f.backend->isRunning());
}

TEST_CASE("AurPipelineBackend installs repo dependencies, then AUR ones in order", "[aur_pipeline]")
{
    Fixture f;
    f.sync = { { "vim", "vim" }, { "cmake", "cmake" } };
    f.addAur("libfoo", { "libfoo" }, { "glibc" });
    f.addAur("app", { "app" }, { "libfoo>=1.0", "vim" }, { "cmake" });

    f.backend->install("app");
    REQUIRE(f.waitReviews(1));
    REQUIRE(f.reviews.first().pkgbase == "libfoo");
    REQUIRE(f.reviews.first().asDependency);
    REQUIRE(f.reviews.first().stepCount == 2);
    const QString summary = f.reviews.first().planSummary;
    CHECK(summary.contains("vim, cmake"));
    CHECK(summary.contains("1. libfoo 1.0-1, as a dependency"));
    CHECK(summary.contains("2. app 1.0-1"));

    // Every PKGBUILD is reviewed before anything is installed.
    f.backend->acceptReview(f.reviews.first().id);
    REQUIRE(f.waitReviews(2));
    REQUIRE(f.reviews[1].pkgbase == "app");
    REQUIRE(f.reviews[1].planSummary.isEmpty());
    REQUIRE(f.reviews[1].step == 2);
    REQUIRE(f.helper->calls.isEmpty());
    REQUIRE(f.builds().isEmpty());

    f.backend->acceptReview(f.reviews[1].id);
    REQUIRE(f.waitDone());
    INFO(f.result.toStdString());
    REQUIRE(f.success);
    CHECK(f.helper->calls
          == QStringList { "install --asdeps vim cmake",
                           "installBuilt --asdeps libfoo-1.0-1-x86_64.pkg.tar.zst",
                           "installBuilt app-1.0-1-x86_64.pkg.tar.zst" });
    CHECK(f.builds() == QStringList { "build libfoo", "build app" });
    CHECK(f.refreshes == 3);  // after each helper step
}

TEST_CASE("AurPipelineBackend reports weighted progress with steps and helper percentages", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.sync = { { "vim", "vim" } };
    f.addAur("libfoo", { "libfoo" }, { "glibc" });
    f.addAur("app", { "app" }, { "libfoo", "vim" });

    f.backend->install("app");
    REQUIRE(f.waitDone());
    INFO(f.result.toStdString());
    REQUIRE(f.success);

    const auto has = [&f](const QString& text, int percent)
    { return f.progress.contains(std::pair<QString, int> { text, percent }); };
    CHECK(has("Resolving the dependencies of app", -1));
    CHECK(has("Fetching app from the AUR", -1));
    // Plan: resolve 1, repository dependencies 2, (6 + 1) per base: 17.
    CHECK(has("Installing dependencies from the repositories", 100 * 1 / 17));
    CHECK(has("Installing dependencies from the repositories: Installing", 100 * 2 / 17));
    // makepkg's stages, without a percentage.
    CHECK(has("Building libfoo (step 1 of 2)", -1));
    CHECK(has("Building libfoo (step 1 of 2): Making package: libfoo 1.0-1", -1));
    CHECK(has("Installing libfoo (step 1 of 2): Installing", int(100 * 9.5 / 17)));
    CHECK(has("Building app (step 2 of 2): Making package: app 1.0-1", -1));
    CHECK(f.progress.last() == std::pair<QString, int> { "Installing app (step 2 of 2): Installing", 97 });

    // Determinate values never go back.
    int highest = -1;
    for (const auto& [text, percent] : std::as_const(f.progress))
    {
        INFO(text.toStdString());
        if (percent >= 0)
        {
            CHECK(percent >= highest);
            highest = percent;
        }
    }
}

TEST_CASE("AurPipelineBackend installs only the wanted split packages", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.addAur("suite", { "suite-core", "suite-gui" });

    f.backend->install("suite-gui");
    REQUIRE(f.waitDone());
    INFO(f.result.toStdString());
    REQUIRE(f.success);
    REQUIRE(f.reviews.size() == 1);
    CHECK(f.reviews.first().pkgbase == "suite");
    CHECK(f.reviews.first().packageNames == QStringList { "suite-gui" });
    CHECK(f.helper->calls == QStringList { "installBuilt suite-gui-1.0-1-x86_64.pkg.tar.zst" });
}

TEST_CASE("AurPipelineBackend reports what it can't resolve", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;

    SECTION("unknown dependency")
    {
        f.addAur("app", { "app" }, { "libmissing.so", "glibc" });
        f.backend->install("app");
        REQUIRE(f.waitDone());
        REQUIRE_FALSE(f.success);
        CHECK(f.result.contains("Can't resolve libmissing.so"));
    }
    SECTION("unknown target")
    {
        f.backend->install("nope");
        REQUIRE(f.waitDone());
        REQUIRE_FALSE(f.success);
        CHECK(f.result.contains("nope was not found in the AUR"));
    }
    SECTION("dependency cycle")
    {
        f.addAur("a", { "a" }, { "b" });
        f.addAur("b", { "b" }, { "a" });
        f.backend->install("a");
        REQUIRE(f.waitDone());
        REQUIRE_FALSE(f.success);
        CHECK(f.result.contains("cycle"));
    }
    CHECK(f.reviews.isEmpty());
    CHECK(f.builds().isEmpty());
    CHECK(f.helper->calls.isEmpty());
}

TEST_CASE("AurPipelineBackend stops when the review is rejected", "[aur_pipeline]")
{
    Fixture f;
    f.sync = { { "vim", "vim" } };
    f.addAur("foo", { "foo" }, { "vim" });

    f.backend->install("foo");
    REQUIRE(f.waitReviews(1));
    f.backend->rejectReview(f.reviews.first().id);
    REQUIRE(f.done);
    REQUIRE_FALSE(f.success);
    CHECK(f.result.contains("not approved"));
    CHECK(f.withdrawn.isEmpty());
    TestApp::waitFor([] { return false; }, 100);
    CHECK(f.builds().isEmpty());
    CHECK(f.helper->calls.isEmpty());
}

TEST_CASE("AurPipelineBackend can be cancelled at every stage", "[aur_pipeline]")
{
    Fixture f;
    f.sync = { { "vim", "vim" } };
    f.addAur("foo", { "foo" }, { "vim" });

    SECTION("while resolving")
    {
        f.backend->install("foo");
        f.backend->cancel();
        REQUIRE(f.done);
        CHECK(f.result.startsWith("Operation cancelled by user"));
        TestApp::waitFor([] { return false; }, 100);
        CHECK(f.reviews.isEmpty());
    }
    SECTION("during the review")
    {
        f.backend->install("foo");
        REQUIRE(f.waitReviews(1));
        f.backend->cancel();
        REQUIRE(f.done);
        CHECK(f.withdrawn == QList<quint64> { f.reviews.first().id });
        f.backend->acceptReview(f.reviews.first().id);  // too late: ignored
        TestApp::waitFor([] { return false; }, 100);
        CHECK(f.builds().isEmpty());
    }
    SECTION("while the helper installs dependencies")
    {
        f.autoAccept = true;
        f.helper->hold = true;
        f.backend->install("foo");
        REQUIRE(TestApp::waitFor([&f] { return !f.helper->m_held.isEmpty(); }));
        REQUIRE(f.backend->state() == AurPipelineBackend::State::InstallingRepoDeps);
        f.backend->cancel();
        REQUIRE(f.helper->cancels == QStringList { f.helper->m_held });
        REQUIRE_FALSE(f.done);  // the result comes with the helper's answer
        f.helper->release(false);
        REQUIRE(f.done);
        CHECK(f.result.startsWith("Operation cancelled by user"));
        CHECK(f.builds().isEmpty());
    }
    SECTION("during the build")
    {
        f.autoAccept = true;
        f.write("slow-build", "");
        f.backend->install("foo");
        REQUIRE(TestApp::waitFor([&f] { return !f.builds().isEmpty(); }));
        f.backend->cancel();
        REQUIRE(f.done);
        CHECK(f.result.startsWith("Operation cancelled by user"));
        CHECK(f.helper->calls == QStringList { "install --asdeps vim" });
    }
    REQUIRE_FALSE(f.success);
    REQUIRE_FALSE(f.backend->isRunning());
}

TEST_CASE("AurPipelineBackend stops at the first failing step", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.sync = { { "vim", "vim" } };
    f.addAur("libfoo", { "libfoo" });
    f.addAur("app", { "app" }, { "libfoo", "vim" });

    SECTION("repo dependencies fail to install")
    {
        f.helper->failNext = true;
        f.backend->install("app");
        REQUIRE(f.waitDone());
        CHECK(f.result.contains("Installing the dependencies from the repositories failed"));
        CHECK(f.result.contains("pacman exited with code 1"));
        CHECK(f.builds().isEmpty());
    }
    SECTION("the helper refuses")
    {
        f.helper->refuseNext = true;
        f.backend->install("app");
        REQUIRE(f.waitDone());
        CHECK(f.result == "Authorization failed");
        CHECK(f.builds().isEmpty());
    }
    SECTION("a dependency fails to build")
    {
        f.write("fail-build-libfoo", "");
        f.backend->install("app");
        REQUIRE(f.waitDone());
        CHECK(f.result.contains("Building libfoo failed"));
        CHECK(f.result.contains("A failure occurred in build()"));
        CHECK(f.builds() == QStringList { "build libfoo" });
        CHECK(f.helper->calls == QStringList { "install --asdeps vim" });
    }
    SECTION("a dependency is still missing before its dependent is built")
    {
        // The dependency's install "succeeds" without registering it.
        f.helper->installed = nullptr;
        f.backend->install("app");
        REQUIRE(f.waitDone());
        CHECK(f.result.contains("Cannot build app: still not installed: libfoo, vim"));
        CHECK(f.builds() == QStringList { "build libfoo" });
    }
    REQUIRE_FALSE(f.success);
}

TEST_CASE("AurPipelineBackend upgrades the repositories, then AUR packages", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.addAur("foo", { "foo" });

    SECTION("with AUR updates")
    {
        f.updates = { "foo" };
        f.backend->upgradeAll();
        REQUIRE(f.waitDone());
        INFO(f.result.toStdString());
        REQUIRE(f.success);
        CHECK(f.result.contains("Updated from the AUR: foo"));
        CHECK(f.helper->calls == QStringList { "upgrade", "installBuilt foo-1.0-1-x86_64.pkg.tar.zst" });
    }
    SECTION("without AUR updates")
    {
        f.backend->upgradeAll();
        REQUIRE(f.waitDone());
        REQUIRE(f.success);
        CHECK(f.result.contains("No AUR package has an update"));
        CHECK(f.helper->calls == QStringList { "upgrade" });
    }
    SECTION("the repository upgrade fails")
    {
        f.updates = { "foo" };
        f.helper->failNext = true;
        f.backend->upgradeAll();
        REQUIRE(f.waitDone());
        REQUIRE_FALSE(f.success);
        CHECK(f.result.contains("no AUR package was built"));
        CHECK(f.helper->calls == QStringList { "upgrade" });
        CHECK(f.reviews.isEmpty());
    }
}

TEST_CASE("AurPipelineBackend asks before installing repo dependencies while updates are pending", "[aur_pipeline]")
{
    Fixture f;
    f.sync = { { "vim", "vim" }, { "cmake", "cmake" } };
    f.addAur("app", { "app" }, { "vim" }, { "cmake" });
    f.pending = { UpdateInfo("glibc", "2.40-1", "2.41-1", "core", 4096), UpdateInfo("yay-bin", "1", "2", "AUR", 1) };

    f.backend->install("app");
    REQUIRE(f.waitConfirmation());
    // Asked once the plan is known, before any review, build or install.
    const AurUpgradeConfirmation confirmation = f.confirmations.first();
    CHECK(confirmation.targets == QStringList { "app" });
    CHECK(confirmation.repoPackages == QStringList { "vim", "cmake" });
    CHECK(confirmation.plan == PartialUpgrade::RepoInstallPlan { true, { "glibc" }, 4096 });
    CHECK(f.backend->state() == AurPipelineBackend::State::ConfirmingUpgrade);
    CHECK(f.reviews.isEmpty());
    CHECK(f.helper->calls.isEmpty());
    CHECK(f.pendingScans == 1);

    SECTION("Update and Install: one system upgrade with the dependencies, then the build")
    {
        f.backend->acceptUpgrade(confirmation.id + 1);  // stale id: ignored
        REQUIRE(f.backend->state() == AurPipelineBackend::State::ConfirmingUpgrade);
        f.autoAccept = true;
        f.backend->acceptUpgrade(confirmation.id);
        REQUIRE(f.waitDone());
        INFO(f.result.toStdString());
        REQUIRE(f.success);
        CHECK(f.reviews.first().planSummary.contains("The system is updated first"));
        CHECK(f.helper->calls
              == QStringList { "upgradeAndInstallDeps vim cmake", "installBuilt app-1.0-1-x86_64.pkg.tar.zst" });
        CHECK(f.builds() == QStringList { "build app" });
        CHECK(f.output.contains("pacman -Syu"));
    }
    SECTION("Cancel: nothing is reviewed, built or installed")
    {
        f.backend->rejectUpgrade(confirmation.id);
        REQUIRE(f.done);
        REQUIRE_FALSE(f.success);
        CHECK(f.result.contains("requires updating the system first"));
        CHECK(f.result.contains("Nothing was built or installed"));
        TestApp::waitFor([] { return false; }, 100);
        CHECK(f.reviews.isEmpty());
        CHECK(f.helper->calls.isEmpty());
        CHECK(f.builds().isEmpty());
        CHECK(f.confirmationsWithdrawn.isEmpty());
    }
    SECTION("cancelling the operation withdraws the question")
    {
        f.backend->cancel();
        REQUIRE(f.done);
        CHECK(f.result.startsWith("Operation cancelled by user"));
        CHECK(f.confirmationsWithdrawn == QList<quint64> { confirmation.id });
        f.backend->acceptUpgrade(confirmation.id);  // too late: ignored
        TestApp::waitFor([] { return false; }, 100);
        CHECK(f.helper->calls.isEmpty());
    }
    REQUIRE_FALSE(f.backend->isRunning());
}

TEST_CASE("AurPipelineBackend installs repo dependencies with -S when nothing is pending", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.sync = { { "vim", "vim" } };
    f.addAur("foo", { "foo" }, { "vim" });
    // Only AUR updates pending: the sync databases match the system.
    f.pending = { UpdateInfo("yay-bin", "1", "2", "AUR") };

    f.backend->install("foo");
    REQUIRE(f.waitDone());
    REQUIRE(f.success);
    CHECK(f.confirmations.isEmpty());
    CHECK(f.pendingScans == 1);
    CHECK(f.helper->calls == QStringList { "install --asdeps vim", "installBuilt foo-1.0-1-x86_64.pkg.tar.zst" });
}

TEST_CASE("AurPipelineBackend does not ask when the plan needs nothing from the repositories", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.addAur("foo", { "foo" }, { "glibc" });
    f.pending = { UpdateInfo("glibc", "2.40-1", "2.41-1", "core") };

    f.backend->install("foo");
    REQUIRE(f.waitDone());
    REQUIRE(f.success);
    CHECK(f.confirmations.isEmpty());
    CHECK(f.pendingScans == 0);
    CHECK(f.helper->calls == QStringList { "installBuilt foo-1.0-1-x86_64.pkg.tar.zst" });
}

TEST_CASE("AurPipelineBackend: Update All does not ask again after its pacman -Syu", "[aur_pipeline]")
{
    Fixture f;
    f.autoAccept = true;
    f.sync = { { "vim", "vim" } };
    f.addAur("foo", { "foo" }, { "vim" });
    f.updates = { "foo" };
    // Still listed after the -Syu, e.g. an IgnorePkg package.
    f.pending = { UpdateInfo("glibc", "2.40-1", "2.41-1", "core") };

    f.backend->upgradeAll();
    REQUIRE(f.waitDone());
    INFO(f.result.toStdString());
    REQUIRE(f.success);
    CHECK(f.confirmations.isEmpty());
    CHECK(f.pendingScans == 0);
    CHECK(f.helper->calls
          == QStringList { "upgrade", "install --asdeps vim", "installBuilt foo-1.0-1-x86_64.pkg.tar.zst" });
}
