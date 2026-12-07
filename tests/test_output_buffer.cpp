#include "../src/daemon/output_buffer.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("OutputBuffer splits chunks into lines across boundaries", "[output_buffer]")
{
    OutputBuffer buffer;
    REQUIRE(buffer.feed("resolving dep").isEmpty());
    REQUIRE(buffer.feed("endencies...\nlooking ") == QStringList { "resolving dependencies..." });
    REQUIRE(buffer.feed("for conflicts\r\n 50%\r100%\n") == QStringList { "looking for conflicts", " 50%", "100%" });
    REQUIRE(buffer.feed("done") == QStringList { });
    REQUIRE(buffer.finish() == QStringList { "done" });
    REQUIRE(buffer.finish().isEmpty());
}

TEST_CASE("OutputBuffer keeps only the last lines for the tail", "[output_buffer]")
{
    OutputBuffer buffer(3);
    (void)buffer.feed("1\n2\n3\n4\n");
    buffer.addLine("5");
    REQUIRE(buffer.tail() == "3\n4\n5");
}

TEST_CASE("OutputBuffer decodes UTF-8 split across chunks and cuts long lines", "[output_buffer]")
{
    OutputBuffer buffer;
    const QByteArray umlaut = QString::fromUtf8("\xc3\xbc").toUtf8();
    REQUIRE(buffer.feed(QByteArray("gr") + umlaut.left(1)).isEmpty());
    REQUIRE(buffer.feed(umlaut.mid(1) + "n\n") == QStringList { QString::fromUtf8("gr\xc3\xbcn") });

    const QStringList lines = buffer.feed(QByteArray(OutputBuffer::maxLineBytes * 2, 'x') + "\n");
    REQUIRE(lines.size() == 1);
    REQUIRE(lines.first().size() == OutputBuffer::maxLineBytes);
}
