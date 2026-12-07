#ifndef OUTPUT_TAIL_H
#define OUTPUT_TAIL_H

#include <QString>
#include <QStringList>

/**
 * @brief Bounded buffer of the last N lines of a process's output.
 *
 * Output arrives in arbitrary chunks; a line split across two chunks is
 * joined before it is stored. Both '\n' and '\r' end a line (pacman redraws
 * progress bars with '\r'), and blank lines are dropped. Only the newest
 * maxLines lines are kept, so a long build log cannot grow without bound.
 */
class OutputTail
{
public:
    explicit OutputTail(qsizetype maxLines = 50);

    void append(const QString& chunk);
    void clear();

    // Completed lines plus any unterminated final line, oldest first.
    [[nodiscard]] QStringList lines() const;
    // lines() joined with '\n'.
    [[nodiscard]] QString text() const;

private:
    void pushLine(const QString& line);

    qsizetype m_maxLines;
    QStringList m_lines;
    QString m_partial;
};

#endif  // OUTPUT_TAIL_H
