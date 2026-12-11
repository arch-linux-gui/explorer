#include "keyring_refresh.h"

namespace KeyringRefresh
{

QStringList updateKeyring()
{
    return { QStringLiteral("-Sy"),
             QStringLiteral("--needed"),
             QStringLiteral("--noconfirm"),
             QStringLiteral("archlinux-keyring") };
}

QStringList upgradeSystem()
{
    return { QStringLiteral("-Su"), QStringLiteral("--noconfirm") };
}

}  // namespace KeyringRefresh
