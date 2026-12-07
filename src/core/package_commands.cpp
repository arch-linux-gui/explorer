#include "package_commands.h"

#include <QRegularExpression>

namespace PackageCommands
{

bool isValidPackageName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$"));
    return pattern.match(name).hasMatch();
}

}  // namespace PackageCommands
