#include "package_commands.h"

#include <QRegularExpression>

namespace PackageCommands
{

namespace
{

// Options that make yay non-interactive (there is no terminal to answer its
// menus) and route its privileged pacman calls through polkit.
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

Command install(const QString& packageName, bool useAurHelper)
{
    if (useAurHelper)
    {
        // Not under pkexec: yay/makepkg must run as the user.
        return { "yay", QStringList { "-S" } + yayCommonArgs() + QStringList { "--", packageName } };
    }
    return { "pkexec", { "pacman", "-S", "--noconfirm", "--", packageName } };
}

Command uninstall(const QString& packageName)
{
    // -Rdd (skip dependency checks) is the existing behaviour; replacing it is
    // tracked separately in PLAN.md 0.4.2.
    return { "pkexec", { "pacman", "-Rdd", "--noconfirm", "--", packageName } };
}

Command upgradeAll(bool useAurHelper)
{
    if (useAurHelper)
    {
        return { "yay", QStringList { "-Syu" } + yayCommonArgs() };
    }
    return { "pkexec", { "pacman", "-Syu", "--noconfirm" } };
}

Command interruptAsRoot(qint64 pid)
{
    return { "pkexec", { "kill", "-s", "INT", "--", QString::number(pid) } };
}

}  // namespace PackageCommands
