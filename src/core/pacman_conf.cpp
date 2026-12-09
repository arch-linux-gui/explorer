#include "pacman_conf.h"

#include <QStringList>

namespace PacmanConf
{

bool isRepositoryEnabled(const QString& contents, const QString& repository)
{
    const QString header = QStringLiteral("[%1]").arg(repository);
    bool inSection = false;

    const QStringList lines = contents.split('\n');
    for (const QString& rawLine : lines)
    {
        const QString line = rawLine.trimmed();
        if (line.startsWith('['))
        {
            // Another active header ends the section; a repeated header
            // starts a new one.
            inSection = line == header;
            continue;
        }
        if (inSection && (line.startsWith(QLatin1String("Include")) || line.startsWith(QLatin1String("Server"))))
        {
            return true;
        }
    }

    return false;
}

bool isMultilibEnabled(const QString& contents)
{
    return isRepositoryEnabled(contents, QStringLiteral("multilib"));
}

bool isChaoticAurEnabled(const QString& contents)
{
    return isRepositoryEnabled(contents, QStringLiteral("chaotic-aur"));
}

}  // namespace PacmanConf
