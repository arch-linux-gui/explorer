#ifndef KEYRING_REFRESH_H
#define KEYRING_REFRESH_H

#include <QStringList>

// The two pacman runs of RefreshKeyring, Arch's documented recovery from
// signature errors caused by an outdated archlinux-keyring
// (wiki.archlinux.org/title/Pacman/Package_signing#Upgrade_system_regularly):
// `pacman -Sy archlinux-keyring && pacman -Su`.
//
// The first run syncs the databases and installs only the keyring, which on
// its own would leave a partial upgrade; the helper starts the second, a full
// -Su against the same databases, in the same operation and only if the first
// succeeded. If the first fails nothing is installed (pacman installs the
// keyring in one transaction), so no partial upgrade is left either way. The
// databases are then newer than the installed packages, as after any failed
// -Syu; the next upgrade fixes that.
namespace KeyringRefresh
{

// -Sy --needed --noconfirm archlinux-keyring
[[nodiscard]] QStringList updateKeyring();
// -Su --noconfirm
[[nodiscard]] QStringList upgradeSystem();

}  // namespace KeyringRefresh

#endif  // KEYRING_REFRESH_H
