#include "pacman_conf_edit.h"

#include <QList>
#include <QRegularExpression>
#include <QStringList>

namespace PacmanConfEdit
{

namespace
{

struct Header
{
    bool isHeader = false;
    bool commented = false;
    QString name;
};

Header parseHeader(const QString& line)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*(#*)\\s*\\[([^\\]\\s]+)\\]\\s*$"));
    const QRegularExpressionMatch match = pattern.match(line);
    if (!match.hasMatch())
    {
        return { };
    }
    return { true, !match.captured(1).isEmpty(), match.captured(2) };
}

bool isActiveServerLine(const QString& line)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*(Include|Server)\\s*="));
    return pattern.match(line).hasMatch();
}

// "#Include = x", "# Server = x" and the like; returns the uncommented line,
// or a null string if `line` isn't such a directive.
QString uncommentDirective(const QString& line)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*#+\\s*((Include|Server|SigLevel|Usage)\\s*=.*)$"));
    const QRegularExpressionMatch match = pattern.match(line);
    return match.hasMatch() ? match.captured(1) : QString();
}

// The directive name of an active "Name = value" line, or a null string.
QString activeDirective(const QString& line)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*([A-Za-z]+)\\s*="));
    const QRegularExpressionMatch match = pattern.match(line);
    return match.hasMatch() ? match.captured(1) : QString();
}

bool isBlankOrComment(const QString& line)
{
    const QString trimmed = line.trimmed();
    return trimmed.isEmpty() || trimmed.startsWith('#');
}

struct Section
{
    qsizetype header = -1;
    qsizetype end = -1;  // one past the last line of the body
    bool commented = false;
};

// Finds every [repository] / #[repository] section. A commented section's
// body ends at the first blank line, an active one's at the next header.
QList<Section> findSections(const QStringList& lines, const QString& repository)
{
    QList<Section> sections;
    for (qsizetype i = 0; i < lines.size(); ++i)
    {
        const Header header = parseHeader(lines[i]);
        if (!header.isHeader || header.name != repository)
        {
            continue;
        }
        Section section { i, lines.size(), header.commented };
        for (qsizetype j = i + 1; j < lines.size(); ++j)
        {
            if (parseHeader(lines[j]).isHeader || (header.commented && lines[j].trimmed().isEmpty()))
            {
                section.end = j;
                break;
            }
        }
        sections.append(section);
    }
    return sections;
}

bool hasActiveServer(const QStringList& lines, const Section& section)
{
    for (qsizetype i = section.header + 1; i < section.end; ++i)
    {
        if (isActiveServerLine(lines[i]))
        {
            return true;
        }
    }
    return false;
}

void enableSection(QStringList& lines, const Section& section, const QString& repository)
{
    lines[section.header] = QStringLiteral("[%1]").arg(repository);
    if (hasActiveServer(lines, section))
    {
        return;
    }
    for (qsizetype i = section.header + 1; i < section.end; ++i)
    {
        const QString uncommented = uncommentDirective(lines[i]);
        if (!uncommented.isNull())
        {
            lines[i] = uncommented;
        }
    }
}

// Inserts the lines of `body` whose directive the section does not set yet
// right below its header.
void addMissingDirectives(QStringList& lines, const Section& section, const QStringList& body)
{
    QStringList present;
    for (qsizetype i = section.header + 1; i < section.end; ++i)
    {
        const QString directive = activeDirective(lines[i]);
        if (!directive.isNull())
        {
            present << directive;
        }
    }
    qsizetype at = section.header + 1;
    for (const QString& line : body)
    {
        if (!present.contains(activeDirective(line)))
        {
            lines.insert(at++, line);
        }
    }
}

}  // namespace

QString
setRepositoryEnabled(const QString& contents, const QString& repository, bool enabled, const QStringList& defaultBody)
{
    QStringList lines = contents.split('\n');
    const QList<Section> sections = findSections(lines, repository);

    if (!enabled)
    {
        for (const Section& section : sections)
        {
            if (section.commented)
            {
                continue;
            }
            lines[section.header] = QStringLiteral("#[%1]").arg(repository);
            for (qsizetype i = section.header + 1; i < section.end; ++i)
            {
                if (!isBlankOrComment(lines[i]))
                {
                    lines[i] = '#' + lines[i];
                }
            }
        }
        return lines.join('\n');
    }

    // Prefer an active header (possibly with a commented body), then the
    // first commented block that names a server, then any commented block.
    const Section* target = nullptr;
    for (const Section& section : sections)
    {
        if (!section.commented)
        {
            target = &section;
            break;
        }
    }
    if (!target)
    {
        for (const Section& section : sections)
        {
            for (qsizetype i = section.header + 1; i < section.end && !target; ++i)
            {
                if (!uncommentDirective(lines[i]).isNull() && isActiveServerLine(uncommentDirective(lines[i])))
                {
                    target = &section;
                }
            }
        }
    }
    if (!target && !sections.isEmpty())
    {
        target = &sections.first();
    }

    if (target)
    {
        enableSection(lines, *target, repository);
        if (!hasActiveServer(lines, *target))
        {
            addMissingDirectives(lines, *target, defaultBody);
        }
        return lines.join('\n');
    }

    // No section at all: append one, keeping the file newline-terminated.
    QString result = contents;
    if (!result.isEmpty() && !result.endsWith('\n'))
    {
        result += '\n';
    }
    result += QStringLiteral("\n[%1]\n").arg(repository);
    for (const QString& line : defaultBody)
    {
        result += line + '\n';
    }
    return result;
}

QString dbPath(const QString& contents)
{
    static const QRegularExpression pattern(QStringLiteral("^\\s*DBPath\\s*=\\s*(\\S.*?)\\s*$"));
    bool inOptions = false;
    const QStringList lines = contents.split('\n');
    for (const QString& line : lines)
    {
        const Header header = parseHeader(line);
        if (header.isHeader)
        {
            if (!header.commented)
            {
                inOptions = header.name == QLatin1String("options");
            }
            continue;
        }
        if (inOptions)
        {
            const QRegularExpressionMatch match = pattern.match(line);
            if (match.hasMatch())
            {
                return match.captured(1);
            }
        }
    }
    return QStringLiteral("/var/lib/pacman/");
}

}  // namespace PacmanConfEdit
