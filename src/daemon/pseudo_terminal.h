#ifndef PSEUDO_TERMINAL_H
#define PSEUDO_TERMINAL_H

#include <QByteArray>
#include <QString>

class QProcess;

// A pseudo-terminal for a child's stdout and stderr. pacman draws progress
// bars only on a terminal, and writes to a pipe in blocks, so that nothing of
// a download appears until it is over; on a terminal its stdout is line
// buffered. Raw mode ("\n" stays "\n"), a fixed size, and a non-blocking
// master. Owns both descriptors (close-on-exec); not copyable or movable.
class PseudoTerminal
{
public:
    // Wide enough that pacman does not shorten package names in its bars.
    static constexpr unsigned short defaultColumns = 200;
    static constexpr unsigned short defaultRows = 50;

    PseudoTerminal() = default;
    ~PseudoTerminal();

    PseudoTerminal(const PseudoTerminal&) = delete;
    PseudoTerminal& operator=(const PseudoTerminal&) = delete;
    PseudoTerminal(PseudoTerminal&&) = delete;
    PseudoTerminal& operator=(PseudoTerminal&&) = delete;

    [[nodiscard]] bool open(QString& error, unsigned short columns = defaultColumns);

    [[nodiscard]] int masterFd() const { return m_master; }
    // Makes the terminal the stdout and stderr of `process` (set up before
    // it starts; stdin is left alone). Call closeSlave() once it has started.
    void attach(QProcess& process) const;
    // So that the master sees the end of the output once the child (and
    // anything it started) has closed the terminal.
    void closeSlave();

    // Everything that can be read now, without blocking. Sets atEnd() once
    // no writer is left (EIO on Linux) or on a read error.
    [[nodiscard]] QByteArray readAvailable();
    [[nodiscard]] bool atEnd() const { return m_atEnd; }

private:
    int m_master = -1;
    int m_slave = -1;
    bool m_atEnd = false;
};

#endif  // PSEUDO_TERMINAL_H
