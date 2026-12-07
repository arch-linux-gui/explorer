#include "../src/core/output_tail.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("OutputTail joins lines split across chunks", "[output_tail]")
{
    OutputTail tail;
    tail.append("error: failed to ");
    tail.append("init transaction\nerror: unable to lock");
    tail.append(" database\n");

    CHECK(tail.lines() == QStringList { "error: failed to init transaction", "error: unable to lock database" });
}

TEST_CASE("OutputTail keeps only the newest lines", "[output_tail]")
{
    OutputTail tail(3);
    for (int i = 1; i <= 10; ++i)
    {
        tail.append(QString("line %1\n").arg(i));
    }

    CHECK(tail.lines() == QStringList { "line 8", "line 9", "line 10" });
    CHECK(tail.text() == "line 8\nline 9\nline 10");
}

TEST_CASE("OutputTail includes an unterminated last line within the bound", "[output_tail]")
{
    OutputTail tail(2);
    tail.append("a\nb\nc");

    CHECK(tail.lines() == QStringList { "b", "c" });
}

TEST_CASE("OutputTail treats carriage returns as line ends and drops blank lines", "[output_tail]")
{
    OutputTail tail;
    tail.append("downloading 10%\rdownloading 100%\r\n\n   \nerror: boom\n");

    CHECK(tail.lines() == QStringList { "downloading 10%", "downloading 100%", "error: boom" });
}

TEST_CASE("OutputTail clear empties the buffer", "[output_tail]")
{
    OutputTail tail;
    tail.append("x\ny");
    tail.clear();

    CHECK(tail.lines().isEmpty());
    CHECK(tail.text().isEmpty());
}

TEST_CASE("OutputTail bounds a huge unterminated line", "[output_tail]")
{
    OutputTail tail;
    tail.append(QString(100000, u'x'));

    REQUIRE(tail.lines().size() == 1);
    CHECK(tail.lines().first().size() <= 4096);
}
