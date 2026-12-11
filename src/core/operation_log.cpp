#include "operation_log.h"

#include <QCoreApplication>

#include <algorithm>

OperationLog::OperationLog(qsizetype maxLines)
    : m_maxLines(std::max<qsizetype>(maxLines, 1))
{
}

QStringList OperationLog::splitLines(const QString& text)
{
    QStringList result;
    const QStringList parts = text.split(QLatin1Char('\n'));
    for (QString line : parts)
    {
        // "\r\n" ends a line; a '\r' before other text redraws it.
        while (line.endsWith(QLatin1Char('\r')))
        {
            line.chop(1);
        }
        const qsizetype redraw = line.lastIndexOf(QLatin1Char('\r'));
        if (redraw >= 0)
        {
            line = line.mid(redraw + 1);
        }
        qsizetype end = line.size();
        while (end > 0 && line.at(end - 1).isSpace())
        {
            --end;
        }
        line.truncate(end);
        if (!line.isEmpty())
        {
            result.append(line);
        }
    }
    return result;
}

void OperationLog::append(const QString& text)
{
    const QStringList added = splitLines(text);
    if (added.isEmpty())
    {
        return;
    }
    m_lines.append(added);
    m_pending.append(added);

    // Dropped in chunks, so a long log does not move its lines on every append.
    if (m_lines.size() > m_maxLines + m_maxLines / 8)
    {
        const qsizetype excess = m_lines.size() - m_maxLines;
        m_lines.remove(0, excess);
        m_dropped += excess;
    }
    if (m_pending.size() > m_maxLines)
    {
        m_pending.remove(0, m_pending.size() - m_maxLines);
    }
}

void OperationLog::clear()
{
    m_lines.clear();
    m_pending.clear();
    m_dropped = 0;
}

QStringList OperationLog::takePending(qsizetype limit)
{
    QStringList taken;
    taken.swap(m_pending);
    if (limit >= 0 && taken.size() > limit)
    {
        taken.remove(0, taken.size() - limit);
    }
    return taken;
}

QString OperationLog::text() const
{
    QString result;
    if (m_dropped > 0)
    {
        result += QCoreApplication::translate("OperationLog", "[%n earlier line(s) not kept]", nullptr, int(m_dropped));
        result += QLatin1Char('\n');
    }
    for (const QString& line : m_lines)
    {
        result += line;
        result += QLatin1Char('\n');
    }
    return result;
}
