#ifndef PGP_KEYS_H
#define PGP_KEYS_H

#include "srcinfo.h"

#include <QString>
#include <QStringList>

/**
 * @brief The PGP keys an AUR build needs in the user's GnuPG keyring.
 *
 * makepkg checks source signatures against the keyring of the user who runs
 * it and accepts a signature only from a key in the PKGBUILD's validpgpkeys.
 * It never imports keys itself, so on a fresh system a package such as
 * spotify fails with "One or more PGP keys could not be verified!". AUR
 * packages ship those keys as keys/pgp/<FINGERPRINT>.asc; AurBuildJob imports
 * them (else receives them from a keyserver) before makepkg runs.
 *
 * Fingerprints come from the AUR: only valid ones are passed to gpg, always
 * after "--". Pure functions, so this is unit-testable.
 */
namespace PgpKeys
{

// A full fingerprint: 40 (v4 key) or 64 (v5 key) hex digits, nothing else.
[[nodiscard]] bool isValidFingerprint(const QString& fingerprint);

struct ValidPgpKeys
{
    // Valid fingerprints, upper case, deduplicated, in first-seen order.
    QStringList fingerprints;
    // Entries that are not full fingerprints, as written. makepkg can't
    // match a signature against them, so they are not imported.
    QStringList invalid;
};

// validpgpkeys of the pkgbase (makepkg allows it only there).
[[nodiscard]] ValidPgpKeys validPgpKeys(const SrcInfo& srcinfo);

// Primary and subkey fingerprints (upper case) in the output of
// `gpg --with-colons --list-keys`: field 10 of its "fpr" records.
[[nodiscard]] QStringList fingerprintsInColonListing(const QString& output);

// The entries of `wanted` that `gpg --with-colons --list-keys` output lacks.
[[nodiscard]] QStringList missingKeys(const QStringList& wanted, const QString& listing);

// Of `fileNames` (the entries of a clone's keys/pgp), the key files of
// `fingerprints`: "<FINGERPRINT>.asc", the name case-insensitive. Others
// are ignored, so nothing but the listed keys is imported.
[[nodiscard]] QStringList keyFilesFor(const QStringList& fingerprints, const QStringList& fileNames);

// gpg argv (without the program). Every one is --batch, so gpg never asks.
// --batch --with-colons --list-keys -- fingerprints
[[nodiscard]] QStringList listArgs(const QStringList& fingerprints);
// --batch --import -- files
[[nodiscard]] QStringList importArgs(const QStringList& files);
// --batch [--keyserver keyserver] --recv-keys -- fingerprints; an empty
// keyserver uses gpg's own (dirmngr.conf, else its default).
[[nodiscard]] QStringList receiveArgs(const QStringList& fingerprints, const QString& keyserver);

}  // namespace PgpKeys

#endif  // PGP_KEYS_H
