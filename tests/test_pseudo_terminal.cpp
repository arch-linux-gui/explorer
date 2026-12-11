#include "../src/daemon/pseudo_terminal.h"

#include <QElapsedTimer>
#include <QProcess>

#include <catch2/catch_test_macros.hpp>

namespace
{

// Reads until the child has closed the terminal (polling: no event loop).
QByteArray readToEnd(PseudoTerminal& terminal)
{
    QByteArray data;
    QElapsedTimer timer;
    timer.start();
    while (!terminal.atEnd() && timer.elapsed() < 10000)
    {
        data += terminal.readAvailable();
    }
    return data;
}

}  // namespace

TEST_CASE("PseudoTerminal is the child's stdout and stderr, in raw mode", "[pseudo_terminal]")
{
    PseudoTerminal terminal;
    QString error;
    REQUIRE(terminal.open(error));
    REQUIRE(error.isEmpty());

    QProcess process;
    process.setProgram("/bin/sh");
    process.setArguments({ "-c",
                           "[ -t 0 ] && echo stdin-is-a-terminal; [ -t 1 ] && printf 'out\\n'; "
                           "[ -t 2 ] && printf 'err\\r' >&2; stty size <&1" });
    process.setStandardInputFile(QProcess::nullDevice());
    terminal.attach(process);
    process.start();
    REQUIRE(process.waitForStarted());
    terminal.closeSlave();

    const QByteArray data = readToEnd(terminal);
    REQUIRE(process.waitForFinished());
    REQUIRE(process.exitStatus() == QProcess::NormalExit);
    REQUIRE(process.exitCode() == 0);
    REQUIRE(terminal.atEnd());
    // No "\r\n" translation; stdin stays /dev/null; pacman sees 200 columns.
    REQUIRE(data
            == QByteArray("out\nerr\r") + QByteArray::number(PseudoTerminal::defaultRows) + ' '
                + QByteArray::number(PseudoTerminal::defaultColumns) + '\n');
}

TEST_CASE("PseudoTerminal reads nothing, without blocking, before there is output", "[pseudo_terminal]")
{
    PseudoTerminal terminal;
    QString error;
    REQUIRE(terminal.open(error));
    REQUIRE(terminal.readAvailable().isEmpty());
    REQUIRE_FALSE(terminal.atEnd());
}
