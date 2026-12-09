#include "helper_commands.h"

#include "core/package_commands.h"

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
    QStringList args { QStringLiteral("-S"), QStringLiteral("--noconfirm") };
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

QStringList installFiles(const QStringList& files, bool asDeps)
{
    QStringList args { QStringLiteral("-U"), QStringLiteral("--noconfirm") };
    if (asDeps)
    {
        args << QStringLiteral("--asdeps");
    }
    return args << QStringLiteral("--") << files;
}

QStringList installChaoticKeyring()
{
    return { QStringLiteral("-S"), QStringLiteral("--needed"),        QStringLiteral("--noconfirm"),
             QStringLiteral("--"), QStringLiteral("chaotic-keyring"), QStringLiteral("chaotic-mirrorlist") };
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
    if (repository == QLatin1String("chaotic-aur"))
    {
        return { QStringLiteral("Include = /etc/pacman.d/chaotic-mirrorlist") };
    }
    if (repository == QLatin1String("alg-repo") || repository == QLatin1String("alg-settings"))
    {
        // pacman expands $repo and $arch itself.
        return { QStringLiteral("SigLevel = Optional TrustedOnly"),
                 QStringLiteral("Server = https://arch-linux-gui.github.io/$repo/$arch") };
    }
    return { };
}

QString requiredRepository(const QString& repository)
{
    return repository == QLatin1String("chaotic-aur") ? QStringLiteral("alg-repo") : QString();
}

}  // namespace HelperCommands
