#include "output_tail.h"

#include <algorithm>

OutputTail::OutputTail(qsizetype maxLines)
    : m_maxLines(std::max<qsizetype>(1, maxLines))
{
}

void OutputTail::append(const QString& chunk)
{
    qsizetype start = 0;
    for (qsizetype i = 0; i < chunk.size(); ++i)
    {
        const QChar c = chunk.at(i);
        if (c == u'\n' || c == u'\r')
        {
            m_partial += chunk.mid(start, i - start);
            pushLine(m_partial);
            m_partial.clear();
            start = i + 1;
        }
    }
    m_partial += chunk.mid(start);

    // A single unterminated line must not grow without bound either.
    constexpr qsizetype maxPartial = 4096;
    if (m_partial.size() > maxPartial)
    {
        m_partial = m_partial.right(maxPartial);
    }
}

void OutputTail::clear()
{
    m_lines.clear();
    m_partial.clear();
}

QStringList OutputTail::lines() const
{
    QStringList result = m_lines;
    const QString partial = m_partial.trimmed();
    if (!partial.isEmpty())
    {
        if (result.size() >= m_maxLines)
        {
            result.removeFirst();
        }
        result.append(partial);
    }
    return result;
}

QString OutputTail::text() const
{
    return lines().join(u'\n');
}

void OutputTail::pushLine(const QString& line)
{
    const QString trimmed = line.trimmed();
    if (trimmed.isEmpty())
    {
        return;
    }
    m_lines.append(trimmed);
    while (m_lines.size() > m_maxLines)
    {
        m_lines.removeFirst();
    }
}
