#include "../src/core/pgp_keys.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

const QString Spotify = QStringLiteral("E1096BCBFF6D418796DE78515384CE82BA52C83A");

// The shape of `gpg --with-colons --list-keys` for a key with a subkey.
const QString Listing = QStringLiteral("tru::1:1735000000:0:3:1:5\n"
                                       "pub:-:4096:1:5384CE82BA52C83A:1680000000:1750000000::-:::scESC::::::23::0:\n"
                                       "fpr:::::::::E1096BCBFF6D418796DE78515384CE82BA52C83A:\n"
                                       "uid:-::::1680000000::0123::Spotify Public Repository Signing Key "
                                       "<tux@spotify.com>::::::::::0:\n"
                                       "sub:-:4096:1:AAAABBBBCCCCDDDD:1680000000::::::e::::::23:\n"
                                       "fpr:::::::::1111222233334444555566667777AAAABBBBCCCC:\n");

SrcInfo parsed(const QString& text)
{
    const SrcInfoParseResult result = parseSrcInfo(text);
    REQUIRE(result.ok);
    return result.srcinfo;
}

}  // namespace

TEST_CASE("PgpKeys accepts only full fingerprints", "[pgp_keys]")
{
    REQUIRE(PgpKeys::isValidFingerprint(Spotify));
    REQUIRE(PgpKeys::isValidFingerprint(Spotify.toLower()));
    REQUIRE(PgpKeys::isValidFingerprint(QString(64, 'a')));

    REQUIRE_FALSE(PgpKeys::isValidFingerprint(""));
    // Long and short key IDs are not fingerprints.
    REQUIRE_FALSE(PgpKeys::isValidFingerprint("5384CE82BA52C83A"));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint("BA52C83A"));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint(Spotify.left(39)));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint(Spotify + "0"));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint("0x" + Spotify.left(38)));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint("E109 6BCB FF6D 4187 96DE  7851 5384 CE82 BA52 C83A"));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint("-" + Spotify.left(39)));
    REQUIRE_FALSE(PgpKeys::isValidFingerprint(Spotify.left(39) + "G"));
}

TEST_CASE("PgpKeys reads validpgpkeys from .SRCINFO", "[pgp_keys]")
{
    SECTION("spotify")
    {
        const SrcInfo srcinfo = parsed("pkgbase = spotify\n\tpkgver = 1.3.12.2781\n\tpkgrel = 1\n\tepoch = 1\n"
                                       "\tarch = x86_64\n\tsource = spotify.sh\n\tvalidpgpkeys = "
                                       + Spotify + "\n\tsha512sums = SKIP\n\npkgname = spotify\n");
        const PgpKeys::ValidPgpKeys keys = PgpKeys::validPgpKeys(srcinfo);
        REQUIRE(keys.fingerprints == QStringList { Spotify });
        REQUIRE(keys.invalid.isEmpty());
    }

    SECTION("upper case, deduplicated, invalid entries apart")
    {
        const SrcInfo srcinfo = parsed("pkgbase = foo\n\tpkgver = 1\n\tpkgrel = 1\n"
                                       "\tvalidpgpkeys = "
                                       + Spotify.toLower()
                                       + "\n"
                                         "\tvalidpgpkeys = 5384CE82BA52C83A\n"
                                         "\tvalidpgpkeys = "
                                       + Spotify
                                       + "\n"
                                         "\tvalidpgpkeys = --homedir=/tmp\n"
                                         "\tvalidpgpkeys = "
                                       + QString(40, 'b') + "\n\npkgname = foo\n");
        const PgpKeys::ValidPgpKeys keys = PgpKeys::validPgpKeys(srcinfo);
        REQUIRE(keys.fingerprints == QStringList { Spotify, QString(40, 'B') });
        REQUIRE(keys.invalid == QStringList { "5384CE82BA52C83A", "--homedir=/tmp" });
    }

    SECTION("none")
    {
        const SrcInfo srcinfo = parsed("pkgbase = foo\n\tpkgver = 1\n\tpkgrel = 1\n\npkgname = foo\n");
        REQUIRE(PgpKeys::validPgpKeys(srcinfo).fingerprints.isEmpty());
        REQUIRE(PgpKeys::validPgpKeys(srcinfo).invalid.isEmpty());
    }
}

TEST_CASE("PgpKeys finds the keys missing from a gpg listing", "[pgp_keys]")
{
    REQUIRE(PgpKeys::fingerprintsInColonListing(Listing)
            == QStringList { Spotify, "1111222233334444555566667777AAAABBBBCCCC" });
    REQUIRE(PgpKeys::fingerprintsInColonListing("").isEmpty());
    REQUIRE(PgpKeys::fingerprintsInColonListing("fpr:::::::::not-hex:\nfpr:short\n").isEmpty());

    const QString other = QString(40, 'C');
    REQUIRE(PgpKeys::missingKeys({ Spotify }, Listing).isEmpty());
    REQUIRE(PgpKeys::missingKeys({ Spotify.toLower() }, Listing).isEmpty());
    REQUIRE(PgpKeys::missingKeys({ Spotify, other }, Listing) == QStringList { other });
    // gpg prints nothing on stdout for keys it doesn't have.
    REQUIRE(PgpKeys::missingKeys({ Spotify, other }, "") == QStringList { Spotify, other });
    // A key ID in a uid or pub line is not a fingerprint match.
    REQUIRE(PgpKeys::missingKeys({ Spotify }, "pub:-:4096:1:5384CE82BA52C83A:\nuid:" + Spotify + ":\n")
            == QStringList { Spotify });
}

TEST_CASE("PgpKeys picks only the listed keys' files from keys/pgp", "[pgp_keys]")
{
    const QString other = QString(40, 'C');
    const QStringList files { "README", other + ".asc", Spotify.toLower() + ".asc", "evil.asc", Spotify + ".gpg" };
    REQUIRE(PgpKeys::keyFilesFor({ Spotify }, files) == QStringList { Spotify.toLower() + ".asc" });
    REQUIRE(PgpKeys::keyFilesFor({ Spotify, other }, files)
            == QStringList { Spotify.toLower() + ".asc", other + ".asc" });
    REQUIRE(PgpKeys::keyFilesFor({ QString(40, 'D') }, files).isEmpty());
    REQUIRE(PgpKeys::keyFilesFor({ Spotify }, { }).isEmpty());
}

TEST_CASE("PgpKeys builds gpg argv with -- before untrusted values", "[pgp_keys]")
{
    REQUIRE(PgpKeys::listArgs({ Spotify }) == QStringList { "--batch", "--with-colons", "--list-keys", "--", Spotify });
    REQUIRE(PgpKeys::importArgs({ "/c/keys/pgp/a.asc", "/c/keys/pgp/b.asc" })
            == QStringList { "--batch", "--import", "--", "/c/keys/pgp/a.asc", "/c/keys/pgp/b.asc" });
    REQUIRE(PgpKeys::receiveArgs({ Spotify }, { }) == QStringList { "--batch", "--recv-keys", "--", Spotify });
    REQUIRE(PgpKeys::receiveArgs({ Spotify }, "hkps://keyserver.ubuntu.com")
            == QStringList { "--batch", "--keyserver", "hkps://keyserver.ubuntu.com", "--recv-keys", "--", Spotify });
}
