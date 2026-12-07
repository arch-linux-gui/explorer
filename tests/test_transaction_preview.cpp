#include "../src/core/transaction_preview.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

namespace
{

using Outcome = TransactionPreview::Outcome;

PreviewEntry entry(const QString& name, PreviewAction action = PreviewAction::Install, bool target = false)
{
    PreviewEntry e;
    e.name = name;
    e.action = action;
    e.target = target;
    return e;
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
