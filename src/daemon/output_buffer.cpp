#include "output_buffer.h"

OutputBuffer::OutputBuffer(int tailLines)
    : m_tailLines(tailLines > 0 ? tailLines : 1)
{
}

QStringList OutputBuffer::feed(const QByteArray& chunk)
{
    QStringList lines;
    for (const char c : chunk)
    {
        if (c == '\n' || c == '\r')
        {
            // "\r\n" and bare progress redraws must not produce empty lines.
            if (!m_partial.isEmpty())
            {
                const QString line = QString::fromUtf8(m_partial);
                remember(line);
                lines << line;
                m_partial.clear();
            }
        }
        else if (m_partial.size() < maxLineBytes)
        {
            m_partial += c;
        }
    }
    return lines;
}

QStringList OutputBuffer::finish()
{
    if (m_partial.isEmpty())
    {
        return { };
    }
    const QString line = QString::fromUtf8(m_partial);
    m_partial.clear();
    remember(line);
    return { line };
}

void OutputBuffer::addLine(const QString& line)
{
    remember(line);
}

QString OutputBuffer::tail() const
{
    QStringList lines;
    for (const QString& line : m_tail)
    {
        lines << line;
    }
    return lines.join('\n');
}

void OutputBuffer::remember(const QString& line)
{
    m_tail.push_back(line);
    while (static_cast<int>(m_tail.size()) > m_tailLines)
    {
        m_tail.pop_front();
    }
}
