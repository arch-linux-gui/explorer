#include "keyring_setup.h"

namespace KeyringSetup
{

QList<Step> steps()
{
    return {
        Step { .arguments = { QStringLiteral("--init") },
               .failure = QStringLiteral("Could not create the pacman keyring (pacman-key --init failed).") },
        Step { .arguments = { QStringLiteral("--populate") },
               .failure = QStringLiteral("Could not add the distribution's signing keys to the pacman keyring "
                                         "(pacman-key --populate failed).") },
    };
}

QString refusal(bool lockPresent, SystemdUnit::State pacmanInit)
{
    if (pacmanInit == SystemdUnit::State::Busy)
    {
        return QStringLiteral("pacman-init.service is still setting up the package signing keys; wait for it "
                              "to finish");
    }
    if (lockPresent)
    {
        return QStringLiteral("pacman's database is locked: another package manager is running, or a stale "
                              "lock is left behind");
    }
    return { };
}

}  // namespace KeyringSetup
