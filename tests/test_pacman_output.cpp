#include "../src/daemon/pacman_output.h"

#include <QFile>
#include <QList>

#include <catch2/catch_test_macros.hpp>

namespace
{

using Phase = OperationProgress::Phase;

QByteArray fixture(const char* name)
{
    QFile file(QStringLiteral(PACMAN_FIXTURE_DIR "/%1").arg(QLatin1String(name)));
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

struct Run
{
    QStringList lines;
    QList<OperationProgress> reports;
};

// Feeds `data` in chunks of `chunkSize` bytes, as reads from the terminal
// would deliver it, and records every log line and progress report.
Run feed(const QByteArray& data, qsizetype chunkSize = 100)
{
    PacmanOutput output;
    Run run;
    const auto take = [&](const PacmanOutput::Update& update)
    {
        run.lines << update.lines;
        if (update.progressChanged)
        {
            run.reports << output.progress();
        }
    };
    for (qsizetype i = 0; i < data.size(); i += chunkSize)
    {
        take(output.feed(data.mid(i, chunkSize)));
    }
    take(output.finish());
    return run;
}

QList<Phase> phases(const Run& run)
{
    QList<Phase> result;
    for (const OperationProgress& report : run.reports)
    {
        if (result.isEmpty() || result.last() != report.phase)
        {
            result << report.phase;
        }
    }
    return result;
}

void requireMonotonic(const Run& run)
{
    int last = -1;
    for (const OperationProgress& report : run.reports)
    {
        INFO("percent " << report.percent << " after " << last);
        REQUIRE(report.percent >= last);
        REQUIRE(report.percent < 100);
        last = report.percent;
    }
}

void requireNoTerminalNoise(const Run& run)
{
    for (const QString& line : run.lines)
    {
        INFO(line.toStdString());
        REQUIRE_FALSE(line.contains(QChar(0x1b)));
        REQUIRE_FALSE(line.contains(QLatin1Char('\r')));
        REQUIRE_FALSE(line.endsWith(QLatin1Char('%')));
    }
}

}  // namespace

TEST_CASE("PacmanOutput turns a recorded install into pacman's pipe log and real progress", "[pacman_output]")
{
    const Run run = feed(fixture("install.raw"));
    requireNoTerminalNoise(run);
    requireMonotonic(run);

    REQUIRE(run.lines
            == QStringList {
                "warning: qt6-base-6.12.1-1 is up to date -- reinstalling",
                "warning: kate-26.08.3-1 is up to date -- reinstalling",
                "warning: vlc-3.0.24-5 is up to date -- reinstalling",
                "warning: python-3.14.10-1 is up to date -- reinstalling",
                "resolving dependencies...",
                "looking for conflicting packages...",
                "Packages (4) kate-26.08.3-1  python-3.14.10-1  qt6-base-6.12.1-1  vlc-3.0.24-5",
                "Total Installed Size:  220.00 MiB",
                "Net Upgrade Size:        0.00 MiB",
                ":: Proceed with installation? [Y/n]",
                "warning: couldn't find or create package cache, using /tmp/ instead",
                "checking keys in keyring...",
                "checking package integrity...",
                "loading package files...",
                "checking for file conflicts...",
                ":: Processing package changes...",
                "(1/4) reinstalling qt6-base",
                "(2/4) reinstalling python",
                "(3/4) reinstalling kate",
                "(4/4) reinstalling vlc",
                ":: Running post-transaction hooks...",
                "(1/2) Running test hook 10-first...",
                "could not change the root directory (Operation not permitted)",
                "error: command failed to execute correctly",
                "(2/2) Running test hook 20-second...",
                "could not change the root directory (Operation not permitted)",
                "error: command failed to execute correctly",
            });

    REQUIRE(phases(run)
            == QList<Phase> { Phase::Preparing,
                              Phase::CheckingKeys,
                              Phase::CheckingIntegrity,
                              Phase::LoadingFiles,
                              Phase::CheckingConflicts,
                              Phase::Reinstalling,
                              Phase::RunningHooks });

    // The package changes report which package of how many.
    bool sawPython = false;
    for (const OperationProgress& report : run.reports)
    {
        if (report.phase == Phase::Reinstalling && report.item == QLatin1String("python"))
        {
            sawPython = true;
            REQUIRE(report.current == 2);
            REQUIRE(report.total == 4);
        }
    }
    REQUIRE(sawPython);

    // The checks don't run the bar to 100% before anything is installed
    // (the old parser showed every "100%" it saw).
    for (const OperationProgress& report : run.reports)
    {
        if (report.phase == Phase::CheckingConflicts)
        {
            REQUIRE(report.percent < 40);
        }
    }
    REQUIRE(run.reports.last().phase == Phase::RunningHooks);
    REQUIRE(run.reports.last().percent >= 90);
}

TEST_CASE("PacmanOutput gives the same result however the output is split", "[pacman_output]")
{
    const QByteArray data = fixture("download-multi.raw");
    const Run whole = feed(data, data.size());
    const Run bytes = feed(data, 1);
    REQUIRE(whole.lines == bytes.lines);
    REQUIRE(whole.reports.last() == bytes.reports.last());
}

TEST_CASE("PacmanOutput follows pacman's total bar through parallel downloads", "[pacman_output]")
{
    const Run run = feed(fixture("download-multi.raw"));
    requireNoTerminalNoise(run);
    requireMonotonic(run);

    // Neither the files announcing themselves nor their bars reach the log.
    REQUIRE(run.lines
            == QStringList { "resolving dependencies...",
                             "Packages (3) gimp-3.2.8-2  kate-26.08.3-1  vlc-3.0.24-5",
                             "Total Download Size:  40.85 MiB",
                             ":: Proceed with download? [Y/n]",
                             ":: Retrieving packages...",
                             "checking keys in keyring...",
                             "checking package integrity..." });

    int downloads = 0;
    int last = -1;
    for (const OperationProgress& report : run.reports)
    {
        if (report.phase == Phase::Downloading && report.total > 0)
        {
            ++downloads;
            REQUIRE(report.total == 3);
            last = report.percent;
        }
    }
    // Moves in many small steps, not in jumps to 100% per file.
    REQUIRE(downloads > 20);
    // Downloads are most of an install: well past half when they are done.
    REQUIRE(last >= 60);
}

TEST_CASE("PacmanOutput uses the file's own bar when there is no total bar", "[pacman_output]")
{
    const Run run = feed(fixture("download-single.raw"));
    requireMonotonic(run);
    int steps = 0;
    for (const OperationProgress& report : run.reports)
    {
        if (report.phase == Phase::Downloading && report.percent > 0)
        {
            ++steps;
            REQUIRE(report.total == 1);
        }
    }
    REQUIRE(steps >= 5);
}

TEST_CASE("PacmanOutput reports a removal, which has no checks or downloads", "[pacman_output]")
{
    const Run run = feed(fixture("remove.raw"));
    requireNoTerminalNoise(run);
    requireMonotonic(run);
    REQUIRE(run.lines.contains("(1/1) removing kate"));
    REQUIRE(run.reports.last().phase == Phase::Removing);
    REQUIRE(run.reports.last().item == QLatin1String("kate"));
    // Removing is nearly all of a removal; the rest is for hooks.
    REQUIRE(run.reports.last().percent >= 85);
}

TEST_CASE("PacmanOutput counts repositories while synchronizing, with no overall total yet", "[pacman_output]")
{
    const Run run = feed(fixture("sync.raw"));
    requireNoTerminalNoise(run);
    REQUIRE(run.lines
            == QStringList { ":: Synchronizing package databases...",
                             " alg-repo is up to date",
                             " core is up to date",
                             " multilib is up to date" });
    for (const OperationProgress& report : run.reports)
    {
        REQUIRE(report.phase == Phase::Synchronizing);
        REQUIRE(report.percent == -1);
    }
    REQUIRE(run.reports.last().current == run.reports.last().total);
    REQUIRE(run.reports.last().total == 6);
}

TEST_CASE("PacmanOutput weights an upgrade's phases and only moves forward", "[pacman_output]")
{
    PacmanOutput output;
    const auto percentAfter = [&output](const QByteArray& data)
    {
        (void)output.feed(data);
        return output.progress().percent;
    };

    REQUIRE(percentAfter(":: Synchronizing package databases...\n core\n") == -1);
    REQUIRE(percentAfter(" core   1.0 MiB  1.00 MiB/s 00:00 [####] 100%\r\n") == -1);
    REQUIRE(percentAfter(":: Starting full system upgrade...\nresolving dependencies...\n") == -1);
    // The plan is known: synchronizing is done.
    const int planned = percentAfter(
        "Total Download Size:  100.00 MiB\nTotal Installed Size:  300.00 MiB\n:: Retrieving packages...\n");
    REQUIRE(planned > 0);
    REQUIRE(planned < 10);
    const int halfway = percentAfter(" Total ( 1/2)   50.0 MiB  5.00 MiB/s 00:10 [###---]  50%\r");
    REQUIRE(halfway > 30);
    REQUIRE(halfway < 50);
    // A file's bar does not override the total.
    REQUIRE(percentAfter(" foo-1-1-x86_64   1.0 MiB  5.00 MiB/s 00:00 [######] 100%\r") == halfway);
    REQUIRE(output.progress().current == 1);
    REQUIRE(output.progress().total == 2);

    const int downloaded = percentAfter(" Total ( 2/2)  100.0 MiB  5.00 MiB/s 00:00 [######] 100%\n");
    REQUIRE(downloaded >= 60);
    // A check that restarts at 0% does not move the bar back.
    REQUIRE(percentAfter("(0/2) checking keys in keyring    [------]   0%\r") >= downloaded);

    const int upgrading = percentAfter(":: Processing package changes...\n(1/2) upgrading foo   [###---]  50%\r");
    REQUIRE(upgrading > downloaded);
    REQUIRE(output.progress().phase == Phase::Upgrading);
    REQUIRE(output.progress().item == QLatin1String("foo"));
    const int hooks = percentAfter("(2/2) upgrading bar   [######] 100%\n:: Running post-transaction hooks...\n"
                                   "(1/1) Arming ConditionNeedsUpdate...\n");
    REQUIRE(hooks > upgrading);
    REQUIRE(hooks < 100);
    REQUIRE(output.progress().phase == Phase::RunningHooks);
    REQUIRE(output.progress().item == QLatin1String("Arming ConditionNeedsUpdate"));
}

TEST_CASE("PacmanOutput keeps unknown bars in the log once and plain text as it is", "[pacman_output]")
{
    PacmanOutput output;
    PacmanOutput::Update update = output.feed("(1/3) doing something new   [#---]  10%\r(2/3) doing something new   "
                                              "[##--]  60%\rfake pacman: line 1\n");
    REQUIRE(update.lines == QStringList { "(1/3) doing something new", "fake pacman: line 1" });
    REQUIRE_FALSE(update.progressChanged);
    REQUIRE(output.progress().percent == -1);
}

TEST_CASE("PacmanOutput drops escape sequences and control characters", "[pacman_output]")
{
    PacmanOutput output;
    const PacmanOutput::Update update = output.feed("\x1b[?25lone\x1b[Ktwo\x07\n\x1b");
    REQUIRE(update.lines == QStringList { "one", "two" });
    // The rest of a split escape sequence is still dropped.
    REQUIRE(output.feed("[2Fthree").lines.isEmpty());
    REQUIRE(output.finish().lines == QStringList { "three" });
}

TEST_CASE("PacmanOutput decodes UTF-8 split across chunks and cuts long fragments", "[pacman_output]")
{
    PacmanOutput output;
    const QByteArray umlaut = QString::fromUtf8("\xc3\xbc").toUtf8();
    REQUIRE(output.feed(QByteArray("gr") + umlaut.left(1)).lines.isEmpty());
    REQUIRE(output.feed(umlaut.mid(1) + "n\n").lines == QStringList { QString::fromUtf8("gr\xc3\xbcn") });

    const QStringList lines = output.feed(QByteArray(PacmanOutput::maxFragmentBytes * 2, 'x') + "\n").lines;
    REQUIRE(lines.size() == 1);
    REQUIRE(lines.first().size() == PacmanOutput::maxFragmentBytes);
}
