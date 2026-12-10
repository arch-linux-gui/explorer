#include "pseudo_terminal.h"

#include <QProcess>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace
{

QString errnoText(const char* what)
{
    return QStringLiteral("%1: %2").arg(QLatin1String(what), QString::fromLocal8Bit(std::strerror(errno)));
}

void closeFd(int& fd)
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
}

}  // namespace

PseudoTerminal::~PseudoTerminal()
{
    closeFd(m_slave);
    closeFd(m_master);
}

bool PseudoTerminal::open(QString& error, unsigned short columns)
{
    closeFd(m_slave);
    closeFd(m_master);
    m_atEnd = false;

    m_master = ::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (m_master < 0)
    {
        error = errnoText("cannot open a pseudo-terminal");
        return false;
    }
    std::array<char, 128> name { };
    if (::grantpt(m_master) != 0 || ::unlockpt(m_master) != 0 || ::ptsname_r(m_master, name.data(), name.size()) != 0)
    {
        error = errnoText("cannot set up the pseudo-terminal");
        closeFd(m_master);
        return false;
    }
    m_slave = ::open(name.data(), O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (m_slave < 0)
    {
        error = errnoText("cannot open the pseudo-terminal's slave");
        closeFd(m_master);
        return false;
    }

    termios attributes { };
    const winsize size { .ws_row = defaultRows, .ws_col = columns, .ws_xpixel = 0, .ws_ypixel = 0 };
    bool ok = ::tcgetattr(m_slave, &attributes) == 0;
    if (ok)
    {
        ::cfmakeraw(&attributes);
        ok = ::tcsetattr(m_slave, TCSANOW, &attributes) == 0 && ::ioctl(m_slave, TIOCSWINSZ, &size) == 0;
    }
    const int flags = ok ? ::fcntl(m_master, F_GETFL) : -1;
    if (flags < 0 || ::fcntl(m_master, F_SETFL, flags | O_NONBLOCK) != 0)
    {
        error = errnoText("cannot configure the pseudo-terminal");
        closeFd(m_slave);
        closeFd(m_master);
        return false;
    }
    return true;
}

void PseudoTerminal::attach(QProcess& process) const
{
    // QProcess sets up /dev/null, then the modifier replaces it in the child,
    // between fork and exec: async-signal-safe calls only. dup2 clears
    // close-on-exec on the copies.
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    const int slave = m_slave;
    process.setChildProcessModifier(
        [slave]()
        {
            ::dup2(slave, STDOUT_FILENO);
            ::dup2(slave, STDERR_FILENO);
        });
}

void PseudoTerminal::closeSlave()
{
    closeFd(m_slave);
}

QByteArray PseudoTerminal::readAvailable()
{
    QByteArray data;
    if (m_master < 0 || m_atEnd)
    {
        return data;
    }
    std::array<char, 64 * 1024> buffer { };
    for (;;)
    {
        const ssize_t got = ::read(m_master, buffer.data(), buffer.size());
        if (got > 0)
        {
            data.append(buffer.data(), got);
            continue;
        }
        if (got < 0 && errno == EINTR)
        {
            continue;
        }
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            break;
        }
        // 0, or EIO once every slave descriptor is closed.
        m_atEnd = true;
        break;
    }
    return data;
}
