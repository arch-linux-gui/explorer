#ifndef OUTPUT_BUFFER_H
#define OUTPUT_BUFFER_H

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <deque>

// Splits a child's merged stdout/stderr into lines (on '\n' or '\r', so
// progress updates become lines too) and remembers the last few for the
// failure message. Bounded memory: over-long lines are cut.
class OutputBuffer
{
public:
    static constexpr int defaultTailLines = 50;
    static constexpr qsizetype maxLineBytes = 4096;

    explicit OutputBuffer(int tailLines = defaultTailLines);

    // Returns the complete lines in `chunk` (plus any held-over partial line).
    [[nodiscard]] QStringList feed(const QByteArray& chunk);
    // Returns the trailing partial line, if any, once the child has exited.
    [[nodiscard]] QStringList finish();
    // Adds a line that didn't come from the child (e.g. a status message).
    void addLine(const QString& line);

    [[nodiscard]] QString tail() const;

private:
    void remember(const QString& line);

    int m_tailLines;
    QByteArray m_partial;
    std::deque<QString> m_tail;
};

#endif  // OUTPUT_BUFFER_H
