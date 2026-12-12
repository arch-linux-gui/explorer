#include "../src/core/alpm_wrapper.h"
#include "../src/core/transaction_preview.h"
#include "fake_alpm_root.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

namespace
{

using Outcome = TransactionPreview::Outcome;

const PreviewEntry* find(const QVector<PreviewEntry>& entries, const QString& name)
{
    const auto it = std::find_if(entries.begin(), entries.end(), [&name](const auto& e) { return e.name == name; });
    return it == entries.end() ? nullptr : &*it;
}

PreviewEntry entry(const QString& name, PreviewAction action = PreviewAction::Install, bool target = false)
{
    PreviewEntry e;
    e.name = name;
    e.action = action;
    e.target = target;
    return e;
}

bool anyContains(const QStringList& lines, const QString& text)
{
    return std::any_of(lines.begin(), lines.end(), [&text](const QString& line) { return line.contains(text); });
}

}  // namespace

TEST_CASE("formatSize uses binary units like pacman", "[transaction_preview]")
{
    using TransactionPreviewText::formatSize;
    REQUIRE(formatSize(0) == "0 B");
    REQUIRE(formatSize(1023) == "1023 B");
    REQUIRE(formatSize(1536) == "1.50 KiB");
    REQUIRE(formatSize(5 * 1024 * 1024) == "5.00 MiB");
    REQUIRE(formatSize(3LL * 1024 * 1024 * 1024) == "3.00 GiB");
    REQUIRE(formatSize(-2048) == "-2.00 KiB");
    REQUIRE(formatSize(2048, true) == "+2.00 KiB");
    REQUIRE(formatSize(0, true) == "0 B");
    REQUIRE(formatSize(-2048, true) == "-2.00 KiB");
}

TEST_CASE("versionText and summary", "[transaction_preview]")
{
    using namespace TransactionPreviewText;

    PreviewEntry upgrade = entry("a", PreviewAction::Upgrade);
    upgrade.oldVersion = "1.0-1";
    upgrade.newVersion = "1.1-1";
    REQUIRE(versionText(upgrade) == "1.0-1 -> 1.1-1");
    PreviewEntry fresh = entry("b");
    fresh.newVersion = "2-1";
    REQUIRE(versionText(fresh) == "2-1");
    PreviewEntry gone = entry("c", PreviewAction::Remove);
    gone.oldVersion = "3-1";
    REQUIRE(versionText(gone) == "3-1");
    REQUIRE(actionLabel(PreviewAction::Downgrade) == "downgrade");

    TransactionPreview preview;
    REQUIRE(summary(preview).contains("could not be computed"));
    preview.outcome = Outcome::WillFail;
    REQUIRE(summary(preview).contains("refuse"));

    preview.outcome = Outcome::Ready;
    REQUIRE(summary(preview) == "Nothing to do.");

    preview.installs = { entry("app", PreviewAction::Install, true), entry("lib"), entry("lib2") };
    preview.removals = { entry("old", PreviewAction::Remove, true) };
    preview.totalDownloadSize = 2048;
    preview.totalInstalledSizeDelta = 1024 * 1024;
    REQUIRE(summary(preview)
            == "3 packages to install (2 dependencies), 1 package to remove.\n"
               "Download: 2.00 KiB. Installed size change: +1.00 MiB.");

    preview.installs.clear();
    preview.removals.append(entry("dep", PreviewAction::Remove));
    preview.totalInstalledSizeDelta = -4096;
    REQUIRE(summary(preview)
            == "2 packages to remove (1 no longer needed).\n"
               "Installed size change: -4.00 KiB.");
}

TEST_CASE("previewInstall resolves what pacman -S would install", "[transaction_preview]")
{
    FakeAlpmRoot root;
    root.addLocal(FakePackage("same", "1.0-1").sizes(0, 3000));
    root.addLocal(FakePackage("older", "1.0-1").sizes(0, 3000));
    root.addLocal(FakePackage("newer", "2.0-1").sizes(0, 3000));
    root.addLocal(FakePackage("oldtool", "1.0-1"));
    root.addSyncDb("core", { FakePackage("libdep", "1.0-1").sizes(500, 2000) });
    const FakePackage cachedPkg = FakePackage("cached", "1-1").sizes(700, 4000);
    root.addCached(cachedPkg);
    root.addSyncDb("extra",
                   { FakePackage("app", "1.0-1").dependsOn({ "libdep>=1.0" }).sizes(1000, 4000),
                     FakePackage("same", "1.0-1").sizes(1000, 3500),
                     FakePackage("older", "1.1-1").sizes(1000, 5000),
                     FakePackage("newer", "1.0-1").sizes(1000, 2000),
                     FakePackage("newtool", "1.0-1").conflictsWith({ "oldtool" }),
                     FakePackage("broken", "1.0-1").dependsOn({ "nowhere>=2" }),
                     FakePackage("rust", "1.80-1", { "cargo" }),
                     FakePackage("rustup", "1.27-1", { "cargo" }),
                     FakePackage("needs-cargo", "1-1").dependsOn({ "cargo" }),
                     cachedPkg });

    AlpmSession session(root.config());
    REQUIRE(session.ok);
    auto& alpm = AlpmWrapper::instance();

    SECTION("dependencies are pulled in, with sizes")
    {
        const TransactionPreview preview = alpm.previewInstall({ "app" });
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.errors.isEmpty());
        REQUIRE(preview.installs.size() == 2);
        REQUIRE(preview.removals.isEmpty());

        const PreviewEntry* app = find(preview.installs, "app");
        REQUIRE(app);
        REQUIRE(app->target);
        REQUIRE(app->action == PreviewAction::Install);
        REQUIRE(app->repository == "extra");
        REQUIRE(app->newVersion == "1.0-1");
        REQUIRE(app->oldVersion.isEmpty());

        const PreviewEntry* dep = find(preview.installs, "libdep");
        REQUIRE(dep);
        REQUIRE_FALSE(dep->target);
        REQUIRE(dep->repository == "core");
        REQUIRE(dep->downloadSize == 500);

        REQUIRE(preview.totalDownloadSize == 1500);
        REQUIRE(preview.totalInstalledSizeDelta == 6000);
    }

    SECTION("an installed, up-to-date package is reinstalled")
    {
        const TransactionPreview preview = alpm.previewInstall({ "same" });
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.installs.size() == 1);
        REQUIRE(preview.installs[0].action == PreviewAction::Reinstall);
        REQUIRE(preview.installs[0].oldVersion == "1.0-1");
        REQUIRE(preview.installs[0].installedSizeDelta == 500);
        REQUIRE(anyContains(preview.notes, "reinstalled"));
    }

    SECTION("upgrade and downgrade are labelled with vercmp")
    {
        const TransactionPreview up = alpm.previewInstall({ "older" });
        REQUIRE(up.outcome == Outcome::Ready);
        REQUIRE(up.installs.size() == 1);
        REQUIRE(up.installs[0].action == PreviewAction::Upgrade);
        REQUIRE(up.installs[0].oldVersion == "1.0-1");
        REQUIRE(up.installs[0].newVersion == "1.1-1");
        REQUIRE(up.installs[0].installedSizeDelta == 2000);

        const TransactionPreview down = alpm.previewInstall({ "newer" });
        REQUIRE(down.outcome == Outcome::Ready);
        REQUIRE(down.installs[0].action == PreviewAction::Downgrade);
        REQUIRE(down.installs[0].installedSizeDelta == -1000);
        REQUIRE(anyContains(down.notes, "downgraded"));
    }

    SECTION("a cached package needs no download")
    {
        const TransactionPreview preview = alpm.previewInstall({ "cached" });
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.installs.size() == 1);
        REQUIRE(preview.installs[0].downloadSize == 0);
        REQUIRE(preview.totalDownloadSize == 0);
    }

    SECTION("a conflict with an installed package fails, as with --noconfirm")
    {
        const TransactionPreview preview = alpm.previewInstall({ "newtool" });
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "newtool and oldtool are in conflict"));
        REQUIRE(preview.installs.isEmpty());
        REQUIRE(alpm.isPackageInstalled("oldtool"));
    }

    SECTION("a missing dependency fails with the dependency named")
    {
        const TransactionPreview preview = alpm.previewInstall({ "broken" });
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "broken needs nowhere>=2"));
    }

    SECTION("an unknown target fails without a transaction")
    {
        const TransactionPreview preview = alpm.previewInstall({ "app", "no-such-package" });
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "no-such-package was not found"));
        REQUIRE(preview.installs.isEmpty());
    }

    SECTION("several providers: the first is picked and the choice is noted")
    {
        const TransactionPreview preview = alpm.previewInstall({ "needs-cargo" });
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(find(preview.installs, "rust"));
        REQUIRE_FALSE(find(preview.installs, "rustup"));
        REQUIRE(anyContains(preview.notes, "Several packages provide cargo"));
    }

    SECTION("a target given by what it provides resolves like pacman -S")
    {
        const TransactionPreview preview = alpm.previewInstall({ "cargo" });
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.installs.size() == 1);
        REQUIRE(preview.installs[0].name == "rust");
        REQUIRE(preview.installs[0].target);
    }

    SECTION("no targets")
    {
        REQUIRE(alpm.previewInstall(QStringList { }).outcome == Outcome::WillFail);
    }

    SECTION("the handle is usable afterwards and no lock is taken")
    {
        REQUIRE(alpm.previewInstall({ "broken" }).outcome == Outcome::WillFail);
        REQUIRE(alpm.previewInstall({ "newtool" }).outcome == Outcome::WillFail);
        REQUIRE(alpm.previewInstall({ "no-such-package" }).outcome == Outcome::WillFail);
        REQUIRE(alpm.previewInstall({ "app" }).outcome == Outcome::Ready);
        REQUIRE(alpm.previewRemove({ "same" }, false).outcome == Outcome::Ready);
        REQUIRE(alpm.isPackageInstalled("same"));
        REQUIRE(alpm.getAvailableUpdates().size() == 1);
        REQUIRE_FALSE(root.hasLockFile());
    }
}

TEST_CASE("previewRemove follows pacman -Rs and -Rdd", "[transaction_preview]")
{
    FakeAlpmRoot root;
    root.addLocal(FakePackage("app", "1.0-1").dependsOn({ "libdep", "libshared" }).sizes(0, 4000));
    root.addLocal(FakePackage("libdep", "1.0-1").sizes(0, 2000).installedAsDependency());
    root.addLocal(FakePackage("libshared", "1.0-1").sizes(0, 1000).installedAsDependency());
    root.addLocal(FakePackage("other", "1.0-1").dependsOn({ "libshared" }));
    root.addSyncDb("core", { });

    AlpmSession session(root.config());
    REQUIRE(session.ok);
    auto& alpm = AlpmWrapper::instance();

    SECTION("recursive removal lists orphaned dependencies")
    {
        const TransactionPreview preview = alpm.previewRemove({ "app" }, false);
        INFO(preview.errors.join("; ").toStdString());
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.installs.isEmpty());
        REQUIRE(preview.removals.size() == 2);

        const PreviewEntry* app = find(preview.removals, "app");
        REQUIRE(app);
        REQUIRE(app->target);
        REQUIRE(app->action == PreviewAction::Remove);
        REQUIRE(app->oldVersion == "1.0-1");
        REQUIRE(app->installedSizeDelta == -4000);

        const PreviewEntry* dep = find(preview.removals, "libdep");
        REQUIRE(dep);
        REQUIRE_FALSE(dep->target);
        REQUIRE_FALSE(find(preview.removals, "libshared"));
        REQUIRE(preview.totalInstalledSizeDelta == -6000);
    }

    SECTION("a package others depend on is refused")
    {
        const TransactionPreview preview = alpm.previewRemove({ "libshared" }, false);
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(preview.errors.size() == 1);
        REQUIRE(anyContains(preview.errors, "libshared would be removed, but 2 installed packages depend on it"));
        REQUIRE((anyContains(preview.errors, "app, other") || anyContains(preview.errors, "other, app")));
        REQUIRE(preview.removals.isEmpty());
    }

    SECTION("a single dependent is named")
    {
        const TransactionPreview preview = alpm.previewRemove({ "libdep" }, false);
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(preview.errors == QStringList { "libdep would be removed, but app depends on it." });
    }

    SECTION("force removal skips the check and names what it breaks")
    {
        const TransactionPreview preview = alpm.previewRemove({ "libshared" }, true);
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.removals.size() == 1);
        REQUIRE(preview.removals[0].name == "libshared");
        REQUIRE(anyContains(preview.notes, "app, other"));
    }

    SECTION("force removal does not recurse")
    {
        const TransactionPreview preview = alpm.previewRemove({ "app" }, true);
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.removals.size() == 1);
        REQUIRE(preview.notes.isEmpty());
    }

    SECTION("an unknown target fails")
    {
        const TransactionPreview preview = alpm.previewRemove({ "no-such-package" }, false);
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "no-such-package is not installed"));
    }

    SECTION("the handle is usable after a refused removal")
    {
        REQUIRE(alpm.previewRemove({ "libshared" }, false).outcome == Outcome::WillFail);
        REQUIRE(alpm.previewRemove({ "app" }, false).outcome == Outcome::Ready);
        REQUIRE(alpm.isPackageInstalled("libshared"));
        REQUIRE_FALSE(root.hasLockFile());
    }
}

TEST_CASE("previews are unavailable before initialize", "[transaction_preview]")
{
    AlpmWrapper::instance().release();
    const TransactionPreview preview = AlpmWrapper::instance().previewInstall({ "glibc" });
    REQUIRE(preview.outcome == Outcome::Unavailable);
    REQUIRE_FALSE(preview.errors.isEmpty());
    REQUIRE(AlpmWrapper::instance().previewRemove({ "glibc" }, false).outcome == Outcome::Unavailable);
}

namespace
{

InstallPreviewRequest installRequest(const QStringList& targets, bool removeConflicts, bool upgradeSystem = false)
{
    InstallPreviewRequest request;
    request.targets = targets;
    request.needed = true;
    request.removeConflicts = removeConflicts;
    request.upgradeSystem = upgradeSystem;
    return request;
}

}  // namespace

// The NVIDIA case: installed nvidia-open/nvidia-utils/nvidia-settings, the
// legacy 580xx packages wanted instead (they conflict with them and provide
// the old names).
TEST_CASE("previewInstall with removeConflicts lists what pacman --ask=4 removes", "[transaction_preview]")
{
    FakeAlpmRoot root;
    root.addLocal(FakePackage("drv-open", "620-1", { "DRV-MODULE" }).dependsOn({ "drv-utils=620" }));
    root.addLocal(FakePackage("drv-utils", "620-1"));
    root.addLocal(FakePackage("drv-settings", "620-1").dependsOn({ "drv-utils" }));
    root.addLocal(FakePackage("drv-prime", "1-1").dependsOn({ "drv-utils" }));
    root.addLocal(FakePackage("headers", "6.1-1"));
    root.addLocal(FakePackage("editor", "1.0-1"));
    root.addSyncDb("core", { FakePackage("headers", "6.1-1"), FakePackage("editor", "1.1-1") });
    root.addSyncDb("chaotic-aur",
                   { FakePackage("drv-580-dkms", "580-1", { "DRV-MODULE" })
                         .dependsOn({ "drv-580-utils=580" })
                         .conflictsWith({ "DRV-MODULE" }),
                     FakePackage("drv-580-utils", "580-1", { "drv-utils" }).conflictsWith({ "drv-utils" }),
                     FakePackage("drv-580-settings", "580-1", { "drv-settings" })
                         .dependsOn({ "drv-utils" })
                         .conflictsWith({ "drv-settings" }),
                     FakePackage("one", "1-1").conflictsWith({ "two" }),
                     FakePackage("two", "1-1") });

    AlpmSession session(root.config());
    REQUIRE(session.ok);
    auto& alpm = AlpmWrapper::instance();
    const QStringList legacy { "drv-580-dkms", "drv-580-utils", "drv-580-settings", "headers" };

    SECTION("without removeConflicts the conflict fails, as with --noconfirm")
    {
        const TransactionPreview preview = alpm.previewInstall(installRequest(legacy, false));
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "uninstall it first"));
        REQUIRE(preview.conflictRemovals.isEmpty());
    }

    SECTION("with removeConflicts the installed packages are removed in the same transaction")
    {
        const TransactionPreview preview = alpm.previewInstall(installRequest(legacy, true));
        INFO(preview.errors.join('\n').toStdString());
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.conflictRemovals == QStringList { "drv-open", "drv-settings", "drv-utils" });
        REQUIRE(find(preview.removals, "drv-utils")->conflictsWith == "drv-580-utils");
        REQUIRE(find(preview.removals, "drv-open")->conflictsWith == "drv-580-dkms");
        REQUIRE(find(preview.removals, "drv-settings")->conflictsWith == "drv-580-settings");
        // drv-prime needs drv-utils, which drv-580-utils provides: it stays.
        REQUIRE_FALSE(find(preview.removals, "drv-prime"));
        REQUIRE(preview.installs.size() == 3);
        // --needed: the up-to-date target is left alone.
        REQUIRE(preview.skipped == QStringList { "headers" });
        REQUIRE_FALSE(find(preview.installs, "headers"));
        REQUIRE(TransactionPreviewText::summary(preview).startsWith(
            "3 packages to install, 3 packages to remove (3 in conflict)."));
        // Nothing was changed.
        REQUIRE(alpm.isPackageInstalled("drv-utils"));
        REQUIRE_FALSE(root.hasLockFile());
    }

    SECTION("a removal that breaks a versioned dependency fails with the reason")
    {
        // drv-open stays wanted (not replaced) but needs drv-utils=620.
        const TransactionPreview preview
            = alpm.previewInstall(installRequest({ "drv-580-utils", "drv-580-settings" }, true));
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(
            anyContains(preview.errors, "drv-open needs drv-utils=620, which nothing would provide once drv-utils"));
    }

    SECTION("two targets in conflict cannot be installed together")
    {
        const TransactionPreview preview = alpm.previewInstall(installRequest({ "one", "two" }, true));
        REQUIRE(preview.outcome == Outcome::WillFail);
        REQUIRE(anyContains(preview.errors, "cannot be installed together"));
    }

    SECTION("upgradeSystem adds the pending updates, like pacman -Su")
    {
        const TransactionPreview preview = alpm.previewInstall(installRequest(legacy, true, true));
        REQUIRE(preview.outcome == Outcome::Ready);
        const PreviewEntry* editor = find(preview.installs, "editor");
        REQUIRE(editor);
        REQUIRE_FALSE(editor->target);
        REQUIRE(editor->action == PreviewAction::Upgrade);
        REQUIRE(preview.conflictRemovals == QStringList { "drv-open", "drv-settings", "drv-utils" });
        REQUIRE(TransactionPreviewText::summary(preview).startsWith("4 packages to install (1 update)"));
    }

    SECTION("only up-to-date targets: nothing to do")
    {
        const TransactionPreview preview = alpm.previewInstall(installRequest({ "headers" }, true));
        REQUIRE(preview.outcome == Outcome::Ready);
        REQUIRE(preview.installs.isEmpty());
        REQUIRE(preview.skipped == QStringList { "headers" });
        REQUIRE(TransactionPreviewText::summary(preview) == "Nothing to do.");
    }

    SECTION("previewInstallFor computes the same on a handle of its own")
    {
        const TransactionPreview own = AlpmWrapper::previewInstallFor(root.config(), installRequest(legacy, true));
        REQUIRE(own.outcome == Outcome::Ready);
        REQUIRE(own.conflictRemovals == alpm.previewInstall(installRequest(legacy, true)).conflictRemovals);

        AlpmConfig missing = root.config();
        missing.dbPath = missing.rootDir + "no-such-db/";
        REQUIRE(AlpmWrapper::previewInstallFor(missing, installRequest(legacy, true)).outcome == Outcome::Unavailable);
    }
}

TEST_CASE("ConflictRemovals compares the confirmed set with the recomputed one", "[transaction_preview]")
{
    using namespace ConflictRemovals;
    REQUIRE(normalized({ "b", "a", "b" }) == QStringList { "a", "b" });
    REQUIRE(mismatch({ "nvidia-utils", "nvidia-open" }, { "nvidia-open", "nvidia-utils", "nvidia-open" }).isEmpty());
    REQUIRE(mismatch({ }, { }).isEmpty());

    const QString added = mismatch({ "nvidia-utils" }, { "nvidia-utils", "lib32-nvidia-utils" });
    REQUIRE(added.contains("now also lib32-nvidia-utils"));
    REQUIRE(added.contains("Nothing was changed"));
    const QString dropped = mismatch({ "nvidia-utils", "nvidia-open" }, { "nvidia-utils" });
    REQUIRE(dropped.contains("no longer nvidia-open"));
    REQUIRE_FALSE(mismatch({ "a" }, { }).isEmpty());
}
