#include "package_commands.h"

#include <QRegularExpression>

namespace PackageCommands
{

namespace
{

// Options that make yay non-interactive (there is no terminal to answer its
// menus). yay runs as the user and elevates only its own pacman calls: the
// one remaining pkexec use, removed when AUR builds move into explorer.
QStringList yayCommonArgs()
{
    return {
        "--sudo", "pkexec", "--noconfirm", "--answerclean", "None", "--answerdiff", "None", "--answeredit", "None"
    };
}

}  // namespace

bool isValidPackageName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$"));
    return pattern.match(name).hasMatch();
}

Command yayInstall(const QString& packageName)
{
    return { "yay", QStringList { "-S" } + yayCommonArgs() + QStringList { "--", packageName } };
}

Command yayUpgradeAll()
{
    return { "yay", QStringList { "-Syu" } + yayCommonArgs() };
}

}  // namespace PackageCommands
