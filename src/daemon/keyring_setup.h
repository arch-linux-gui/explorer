#ifndef KEYRING_SETUP_H
#define KEYRING_SETUP_H

#include "core/systemd_unit.h"

#include <QList>
#include <QString>
#include <QStringList>

// InitializeKeyring: what pacman-init.service does on the live ISO, for a
// system whose pacman keyring is missing (pacman then fails with "Public
// keyring not found"). Pure, so unit-tested.
namespace KeyringSetup
{

struct Step
{
    // pacman-key's arguments (the program is the configured pacman-key).
    QStringList arguments;
    // Added to the output if the step fails.
    QString failure;
};

// pacman-key --init, then pacman-key --populate (every keyring package
// installed under /usr/share/pacman/keyrings, as pacman-init.service does).
[[nodiscard]] QList<Step> steps();

// Why the keyring must not be set up now, or empty if it may: never while
// pacman holds its database lock, and never next to pacman-init.service,
// which writes the same keyring.
[[nodiscard]] QString refusal(bool lockPresent, SystemdUnit::State pacmanInit);

}  // namespace KeyringSetup

#endif  // KEYRING_SETUP_H
