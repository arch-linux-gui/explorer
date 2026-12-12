#include "helper_commands.h"

#include "chaotic_aur.h"
#include "core/package_commands.h"

#include <alpm.h>

namespace HelperCommands
{

bool validatePackageNames(const QStringList& names, QString& error)
{
    if (names.isEmpty())
    {
        error = QStringLiteral("no package names given");
        return false;
    }
    for (const QString& name : names)
    {
        if (!PackageCommands::isValidPackageName(name))
        {
            error = QStringLiteral("invalid package name: \"%1\"").arg(name.left(256));
            return false;
        }
    }
    return true;
}

QStringList install(const QStringList& names, bool asDeps)
{
    QStringList args { QStringLiteral("-S"), QStringLiteral("--noconfirm"), QStringLiteral("--needed") };
    if (asDeps)
    {
        args << QStringLiteral("--asdeps");
    }
    return args << QStringLiteral("--") << names;
}

QStringList remove(const QStringList& names, bool force)
{
    return QStringList { force ? QStringLiteral("-Rdd") : QStringLiteral("-Rs"),
                         QStringLiteral("--noconfirm"),
                         QStringLiteral("--") }
    + names;
}

QStringList upgrade()
{
    return { QStringLiteral("-Syu"), QStringLiteral("--noconfirm") };
}

QStringList upgradeAndInstall(const QStringList& names)
{
    return QStringList {
        QStringLiteral("-Syu"), QStringLiteral("--noconfirm"), QStringLiteral("--needed"), QStringLiteral("--")
    }
    + names;
}

QStringList markAsDependencies(const QStringList& names)
{
    return QStringList { QStringLiteral("-D"), QStringLiteral("--asdeps"), QStringLiteral("--") } + names;
}

QStringList installFiles(const QStringList& files, bool asDeps)
{
    QStringList args { QStringLiteral("-U"), QStringLiteral("--noconfirm") };
    if (asDeps)
    {
        args << QStringLiteral("--asdeps");
    }
    return args << QStringLiteral("--") << files;
}

QStringList syncDatabases()
{
    return { QStringLiteral("-Sy"), QStringLiteral("--noconfirm") };
}

QStringList finishUpgrade()
{
    return { QStringLiteral("-Su"), QStringLiteral("--noconfirm") };
}

QStringList installRemovingConflicts(const QStringList& names, bool upgrade)
{
    return QStringList { upgrade ? QStringLiteral("-Su") : QStringLiteral("-S"),
                         QStringLiteral("--noconfirm"),
                         QStringLiteral("--needed"),
                         QStringLiteral("--ask=%1").arg(int(ALPM_QUESTION_CONFLICT_PKG)),
                         QStringLiteral("--") }
    + names;
}

bool isConfigurableRepository(const QString& repository)
{
    return !defaultSectionBody(repository).isEmpty();
}

QStringList defaultSectionBody(const QString& repository)
{
    if (repository == QLatin1String("multilib"))
    {
        return { QStringLiteral("Include = /etc/pacman.d/mirrorlist") };
    }
    if (repository == QLatin1String(ChaoticAur::repository))
    {
        return ChaoticAur::sectionBody();
    }
    if (repository == QLatin1String("alg-repo") || repository == QLatin1String("alg-settings"))
    {
        // pacman expands $repo and $arch itself.
        return { QStringLiteral("SigLevel = Optional TrustedOnly"),
                 QStringLiteral("Server = https://arch-linux-gui.github.io/$repo/$arch") };
    }
    return { };
}

}  // namespace HelperCommands
