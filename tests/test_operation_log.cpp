#include "../src/core/operation_log.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("OperationLog splits chunks into lines and drops blank ones", "[operation_log]")
{
    CHECK(OperationLog::splitLines(">> Executing: pacman -S (explorer-helper)\n")
          == QStringList { ">> Executing: pacman -S (explorer-helper)" });
    CHECK(OperationLog::splitLines("\n>>> Could not cancel: busy <<<\n")
          == QStringList { ">>> Could not cancel: busy <<<" });
    CHECK(OperationLog::splitLines("a\r\n\n   \nb  \n") == QStringList { "a", "b" });
    CHECK(OperationLog::splitLines("") == QStringList { });
}

TEST_CASE("OperationLog keeps what a carriage return redraws last", "[operation_log]")
{
    CHECK(OperationLog::splitLines("Receiving objects:  10%\rReceiving objects: 100%, done.\n")
          == QStringList { "Receiving objects: 100%, done." });
}

TEST_CASE("OperationLog hands out pending lines once, in batches", "[operation_log]")
{
    OperationLog log;
    log.append("one\n");
    log.append("two\nthree");
    CHECK(log.hasPending());
    CHECK(log.takePending() == QStringList { "one", "two", "three" });
    CHECK_FALSE(log.hasPending());
    CHECK(log.takePending().isEmpty());

    log.append("four\n");
    CHECK(log.takePending() == QStringList { "four" });
    CHECK(log.lines() == QStringList { "one", "two", "three", "four" });
}

TEST_CASE("OperationLog limits a batch to the newest lines a view can show", "[operation_log]")
{
    OperationLog log;
    for (int i = 1; i <= 10; ++i)
    {
        log.append(QString("line %1").arg(i));
    }
    CHECK(log.takePending(3) == QStringList { "line 8", "line 9", "line 10" });
    // The whole log is still there.
    CHECK(log.lines().size() == 10);
}

TEST_CASE("OperationLog keeps at most maxLines and says how many it dropped", "[operation_log]")
{
    OperationLog log(8);
    for (int i = 1; i <= 100; ++i)
    {
        log.append(QString("line %1\n").arg(i));
    }
    // Trimmed in chunks: never more than maxLines plus an eighth.
    CHECK(log.lines().size() <= 9);
    CHECK(log.lines().size() >= 8);
    CHECK(log.lines().last() == "line 100");
    CHECK(log.droppedLines() + log.lines().size() == 100);
    CHECK(log.text().startsWith(QString("[%1 earlier line(s) not kept]\n").arg(log.droppedLines())));
    CHECK(log.text().endsWith("line 99\nline 100\n"));
    CHECK(log.takePending().size() <= 8);
}

TEST_CASE("OperationLog text and clear", "[operation_log]")
{
    OperationLog log;
    CHECK(log.isEmpty());
    CHECK(log.text().isEmpty());
    log.append("a\nb");
    CHECK_FALSE(log.isEmpty());
    CHECK(log.text() == "a\nb\n");
    log.clear();
    CHECK(log.isEmpty());
    CHECK_FALSE(log.hasPending());
}
