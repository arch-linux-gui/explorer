#include "../src/daemon/chaotic_aur.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

// `pacman-key --finger 3056513887B78AEB` with Chaotic-AUR's key received.
const QString chaoticFinger = QStringLiteral("pub   rsa2048 2018-10-20 [SC]\n"
                                             "      EF92 5EA6 0F33 D0CB 85C4  4AD1 3056 5138 87B7 8AEB\n"
                                             "uid           [  full  ] Pedro Henrique Lara Campos <root@pedrohlc.com>\n"
                                             "sub   rsa2048 2020-12-29 [S]\n"
                                             "sub   rsa2048 2020-07-14 [S]\n"
                                             "sub   rsa2048 2018-10-20 [E]\n"
                                             "\n");

}  // namespace

TEST_CASE("ChaoticAur builds the documented pacman-key argv for the full fingerprint", "[chaotic_aur]")
{
    REQUIRE(QString::fromLatin1(ChaoticAur::keyFingerprint).endsWith("3056513887B78AEB"));
    REQUIRE(ChaoticAur::receiveKeyArguments()
            == QStringList {
                "--recv-keys", "EF925EA60F33D0CB85C44AD13056513887B78AEB", "--keyserver", "keyserver.ubuntu.com" });
    REQUIRE(ChaoticAur::fingerprintArguments()
            == QStringList { "--finger", "EF925EA60F33D0CB85C44AD13056513887B78AEB" });
    REQUIRE(ChaoticAur::localSignKeyArguments()
            == QStringList { "--lsign-key", "EF925EA60F33D0CB85C44AD13056513887B78AEB" });
}

TEST_CASE("ChaoticAur installs keyring and mirrorlist from the Chaotic-AUR CDN", "[chaotic_aur]")
{
    REQUIRE(ChaoticAur::installPackagesArguments()
            == QStringList { "-U",
                             "--needed",
                             "--noconfirm",
                             "--",
                             "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-keyring.pkg.tar.zst",
                             "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-mirrorlist.pkg.tar.zst" });
    REQUIRE(ChaoticAur::sectionBody() == QStringList { "Include = /etc/pacman.d/chaotic-mirrorlist" });
}

TEST_CASE("ChaoticAur setup steps: receive, check, sign, then install", "[chaotic_aur]")
{
    const QList<ChaoticAur::Step> steps = ChaoticAur::setupSteps();
    REQUIRE(steps.size() == 4);

    REQUIRE(steps[0].program == ChaoticAur::Program::PacmanKey);
    REQUIRE(steps[0].arguments == ChaoticAur::receiveKeyArguments());
    REQUIRE(steps[0].failure.contains("keyserver.ubuntu.com"));
    REQUIRE_FALSE(steps[0].checkFingerprint);

    REQUIRE(steps[1].program == ChaoticAur::Program::PacmanKey);
    REQUIRE(steps[1].arguments == ChaoticAur::fingerprintArguments());
    REQUIRE(steps[1].checkFingerprint);

    REQUIRE(steps[2].program == ChaoticAur::Program::PacmanKey);
    REQUIRE(steps[2].arguments == ChaoticAur::localSignKeyArguments());
    REQUIRE_FALSE(steps[2].checkFingerprint);

    REQUIRE(steps[3].program == ChaoticAur::Program::Pacman);
    REQUIRE(steps[3].arguments == ChaoticAur::installPackagesArguments());
    REQUIRE_FALSE(steps[3].checkFingerprint);

    for (const ChaoticAur::Step& step : steps)
    {
        REQUIRE_FALSE(step.failure.isEmpty());
    }
}

TEST_CASE("ChaoticAur::primaryFingerprints reads gpg --fingerprint output", "[chaotic_aur]")
{
    REQUIRE(ChaoticAur::primaryFingerprints(chaoticFinger)
            == QStringList { "EF925EA60F33D0CB85C44AD13056513887B78AEB" });
    REQUIRE(ChaoticAur::listsPinnedKey(chaoticFinger));

    // Older gpg, lower case, and several keys.
    const QString legacy = "pub   2048R/87B78AEB 2018-10-20\n"
                           "      Key fingerprint = ef92 5ea6 0f33 d0cb 85c4  4ad1 3056 5138 87b7 8aeb\n"
                           "uid                  Someone\n"
                           "pub   rsa4096 2020-01-01 [SC]\n"
                           "      1111222233334444555566667777888899990000\n";
    REQUIRE(ChaoticAur::primaryFingerprints(legacy)
            == QStringList { "EF925EA60F33D0CB85C44AD13056513887B78AEB", "1111222233334444555566667777888899990000" });
    REQUIRE(ChaoticAur::listsPinnedKey(legacy));
}

TEST_CASE("ChaoticAur::listsPinnedKey rejects other keys and subkey matches", "[chaotic_aur]")
{
    REQUIRE_FALSE(ChaoticAur::listsPinnedKey(""));
    REQUIRE_FALSE(ChaoticAur::listsPinnedKey("gpg: error reading key: No public key\n"));

    // A different key with the same long ID.
    REQUIRE_FALSE(ChaoticAur::listsPinnedKey("pub   rsa2048 2024-01-01 [SC]\n"
                                             "      0000 0000 0000 0000 0000  0000 3056 5138 87B7 8AEB\n"
                                             "uid           [ unknown] Impostor\n"));

    // The pinned fingerprint as a subkey of another primary key.
    REQUIRE_FALSE(ChaoticAur::listsPinnedKey("pub   rsa2048 2024-01-01 [SC]\n"
                                             "      1111 2222 3333 4444 5555  6666 7777 8888 9999 0000\n"
                                             "uid           [ unknown] Impostor\n"
                                             "sub   rsa2048 2024-01-01 [S]\n"
                                             "      EF92 5EA6 0F33 D0CB 85C4  4AD1 3056 5138 87B7 8AEB\n"));

    // A truncated fingerprint.
    REQUIRE_FALSE(ChaoticAur::listsPinnedKey("pub   rsa2048 2018-10-20 [SC]\n"
                                             "      5EA6 0F33 D0CB 85C4  4AD1 3056 5138 87B7 8AEB\n"));
}
