#include "chaotic_aur.h"

#include <QRegularExpression>

namespace ChaoticAur
{

QStringList receiveKeyArguments()
{
    return { QStringLiteral("--recv-keys"),
             QString::fromLatin1(keyFingerprint),
             QStringLiteral("--keyserver"),
             QString::fromLatin1(keyserver) };
}

QStringList fingerprintArguments()
{
    return { QStringLiteral("--finger"), QString::fromLatin1(keyFingerprint) };
}

QStringList localSignKeyArguments()
{
    return { QStringLiteral("--lsign-key"), QString::fromLatin1(keyFingerprint) };
}

QStringList installPackagesArguments()
{
    return { QStringLiteral("-U"), QStringLiteral("--needed"),      QStringLiteral("--noconfirm"),
             QStringLiteral("--"), QString::fromLatin1(keyringUrl), QString::fromLatin1(mirrorlistUrl) };
}

QList<Step> setupSteps()
{
    const QString key = QString::fromLatin1(keyFingerprint);
    return {
        { Program::PacmanKey,
          receiveKeyArguments(),
          QStringLiteral("Could not receive the Chaotic-AUR key %1 from %2. Check the internet connection, and that "
                         "the pacman keyring is initialized (pacman-key --init).")
              .arg(key, QString::fromLatin1(keyserver)),
          false },
        { Program::PacmanKey,
          fingerprintArguments(),
          QStringLiteral("The received key does not have the Chaotic-AUR fingerprint %1; it was not signed.").arg(key),
          true },
        { Program::PacmanKey,
          localSignKeyArguments(),
          QStringLiteral("Could not locally sign the Chaotic-AUR key %1.").arg(key),
          false },
        { Program::Pacman,
          installPackagesArguments(),
          QStringLiteral("Could not install chaotic-keyring and chaotic-mirrorlist from cdn-mirror.chaotic.cx."),
          false },
    };
}

QStringList sectionBody()
{
    return { QStringLiteral("Include = %1").arg(QString::fromLatin1(mirrorlistPath)) };
}

QStringList primaryFingerprints(const QString& output)
{
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    static const QRegularExpression fingerprint(QStringLiteral("^[0-9A-Fa-f]{40}$"));

    QStringList fingerprints;
    // The fingerprint line follows its "pub" line; older gpg versions print
    // it as "Key fingerprint = ...".
    bool afterPrimary = false;
    for (const QString& rawLine : output.split(QLatin1Char('\n')))
    {
        const QString line = rawLine.trimmed();
        const QString keyword = line.section(QLatin1Char(' '), 0, 0);
        if (keyword == QLatin1String("pub"))
        {
            afterPrimary = true;
            continue;
        }
        if (keyword == QLatin1String("sub") || keyword == QLatin1String("uid"))
        {
            afterPrimary = false;
            continue;
        }
        if (!afterPrimary)
        {
            continue;
        }
        QString candidate = line.contains(QLatin1Char('=')) ? line.section(QLatin1Char('='), 1) : line;
        candidate.remove(whitespace);
        if (fingerprint.match(candidate).hasMatch())
        {
            fingerprints << candidate.toUpper();
            afterPrimary = false;
        }
    }
    return fingerprints;
}

bool listsPinnedKey(const QString& output)
{
    return primaryFingerprints(output).contains(QString::fromLatin1(keyFingerprint));
}

}  // namespace ChaoticAur
