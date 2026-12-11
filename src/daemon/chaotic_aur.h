#ifndef CHAOTIC_AUR_H
#define CHAOTIC_AUR_H

#include <QList>
#include <QString>
#include <QStringList>

// Setting up the [chaotic-aur] repository the way Chaotic-AUR documents it
// (https://aur.chaotic.cx/docs#setup):
//
//   1. pacman-key --recv-keys <key> --keyserver keyserver.ubuntu.com
//      pacman-key --lsign-key <key>
//   2. pacman -U <chaotic-keyring URL> <chaotic-mirrorlist URL>
//   3. [chaotic-aur] with Include = /etc/pacman.d/chaotic-mirrorlist at the
//      end of pacman.conf
//   4. pacman -Syu (left to the client, as for every repository change)
//
// The pacman keyring belongs to the system and the live ISO creates a fresh
// one on every boot, so every setup receives and signs the key again (both
// are harmless when it is already there). The key is pinned by its full
// fingerprint and checked after it is received, before it is signed.
//
// Everything here is fixed: nothing the client sends ends up in an argv.
// Pure, so unit-tested.
namespace ChaoticAur
{

inline constexpr char repository[] = "chaotic-aur";
// Primary key of Chaotic-AUR's keyring (chaotic-trusted in
// https://github.com/chaotic-aur/keyring); the docs give its long ID,
// 3056513887B78AEB.
inline constexpr char keyFingerprint[] = "EF925EA60F33D0CB85C44AD13056513887B78AEB";
inline constexpr char keyserver[] = "keyserver.ubuntu.com";
inline constexpr char keyringUrl[] = "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-keyring.pkg.tar.zst";
inline constexpr char mirrorlistUrl[] = "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-mirrorlist.pkg.tar.zst";
inline constexpr char mirrorlistPath[] = "/etc/pacman.d/chaotic-mirrorlist";

enum class Program
{
    PacmanKey,
    Pacman,
};

struct Step
{
    Program program = Program::Pacman;
    QStringList arguments;
    // Reported when the step fails.
    QString failure;
    // The step lists the key: its output must show the pinned fingerprint.
    bool checkFingerprint = false;
};

// pacman-key argv
[[nodiscard]] QStringList receiveKeyArguments();
[[nodiscard]] QStringList fingerprintArguments();
[[nodiscard]] QStringList localSignKeyArguments();
// pacman argv; --needed keeps a repeated setup from reinstalling them.
[[nodiscard]] QStringList installPackagesArguments();

// Steps 1 and 2, in order; the caller enables the section afterwards.
[[nodiscard]] QList<Step> setupSteps();

// The lines below the [chaotic-aur] header.
[[nodiscard]] QStringList sectionBody();

// Fingerprints of the primary keys in `pacman-key --finger` (gpg
// --fingerprint) output, upper case without spaces. Subkeys are skipped.
[[nodiscard]] QStringList primaryFingerprints(const QString& output);
// Whether the output lists the pinned key as a primary key.
[[nodiscard]] bool listsPinnedKey(const QString& output);

}  // namespace ChaoticAur

#endif  // CHAOTIC_AUR_H
