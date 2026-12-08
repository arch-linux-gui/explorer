#include "alpm_config.h"

namespace
{

QString withTrailingSlash(QString path)
{
    if (!path.endsWith('/'))
    {
        path.append('/');
    }
    return path;
}

}  // namespace

AlpmConfig parseAlpmConfig(const QString& contents)
{
    AlpmConfig config;
    QString rootDir;
    QString dbPath;
    QString section;

    const QStringList lines = contents.split('\n');
    for (const QString& rawLine : lines)
    {
        // pacman treats everything after '#' as a comment.
        QString line = rawLine;
        const qsizetype hash = line.indexOf('#');
        if (hash >= 0)
        {
            line.truncate(hash);
        }
        line = line.trimmed();
        if (line.isEmpty())
        {
            continue;
        }

        if (line.startsWith('[') && line.endsWith(']'))
        {
            section = line.mid(1, line.length() - 2).trimmed();
            if (!section.isEmpty() && section != QLatin1String("options") && !config.repositories.contains(section))
            {
                config.repositories.append(section);
            }
            continue;
        }

        if (section != QLatin1String("options"))
        {
            continue;
        }

        const qsizetype eq = line.indexOf('=');
        if (eq < 0)
        {
            continue;
        }
        const QString key = line.left(eq).trimmed();
        const QString value = line.mid(eq + 1).trimmed();
        if (value.isEmpty())
        {
            continue;
        }
        if (key == QLatin1String("RootDir"))
        {
            rootDir = value;
        }
        else if (key == QLatin1String("DBPath"))
        {
            dbPath = value;
        }
        else if (key == QLatin1String("CacheDir"))
        {
            for (const QString& dir : value.split(' ', Qt::SkipEmptyParts))
            {
                config.cacheDirs.append(withTrailingSlash(dir));
            }
        }
    }

    if (!rootDir.isEmpty())
    {
        config.rootDir = withTrailingSlash(rootDir);
    }
    if (!dbPath.isEmpty())
    {
        config.dbPath = withTrailingSlash(dbPath);
    }
    else if (!rootDir.isEmpty())
    {
        config.dbPath = config.rootDir + QStringLiteral("var/lib/pacman/");
    }

    if (config.cacheDirs.isEmpty())
    {
        config.cacheDirs.append(QStringLiteral("/var/cache/pacman/pkg/"));
    }

    return config;
}
