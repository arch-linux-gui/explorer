#include "pgp_keys.h"

#include <QSet>

namespace PgpKeys
{

bool isValidFingerprint(const QString& fingerprint)
{
    if (fingerprint.size() != 40 && fingerprint.size() != 64)
    {
        return false;
    }
    for (const QChar c : fingerprint)
    {
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!hex)
        {
            return false;
        }
    }
    return true;
}

ValidPgpKeys validPgpKeys(const SrcInfo& srcinfo)
{
    ValidPgpKeys keys;
    const QStringList values = srcinfo.baseFields.value(QStringLiteral("validpgpkeys"));
    for (const auto& value : values)
    {
        const QString key = value.trimmed();
        if (key.isEmpty())
        {
            continue;
        }
        if (!isValidFingerprint(key))
        {
            keys.invalid.append(value);
            continue;
        }
        const QString upper = key.toUpper();
        if (!keys.fingerprints.contains(upper))
        {
            keys.fingerprints.append(upper);
        }
    }
    return keys;
}

QStringList fingerprintsInColonListing(const QString& output)
{
    QStringList fingerprints;
    const QStringList lines = output.split('\n', Qt::SkipEmptyParts);
    for (const auto& line : lines)
    {
        if (!line.startsWith(QLatin1String("fpr:")))
        {
            continue;
        }
        const QStringList fields = line.split(':');
        if (fields.size() > 9)
        {
            const QString fingerprint = fields.at(9).trimmed().toUpper();
            if (isValidFingerprint(fingerprint))
            {
                fingerprints.append(fingerprint);
            }
        }
    }
    return fingerprints;
}

QStringList missingKeys(const QStringList& wanted, const QString& listing)
{
    const QStringList listed = fingerprintsInColonListing(listing);
    const QSet<QString> present(listed.cbegin(), listed.cend());
    QStringList missing;
    for (const auto& fingerprint : wanted)
    {
        if (!present.contains(fingerprint.toUpper()))
        {
            missing.append(fingerprint);
        }
    }
    return missing;
}

QStringList keyFilesFor(const QStringList& fingerprints, const QStringList& fileNames)
{
    QStringList files;
    for (const auto& fingerprint : fingerprints)
    {
        const QString wanted = fingerprint + QStringLiteral(".asc");
        for (const auto& name : fileNames)
        {
            if (name.compare(wanted, Qt::CaseInsensitive) == 0)
            {
                files.append(name);
                break;
            }
        }
    }
    return files;
}

QStringList listArgs(const QStringList& fingerprints)
{
    QStringList args { QStringLiteral("--batch"), QStringLiteral("--with-colons"), QStringLiteral("--list-keys") };
    args << QStringLiteral("--");
    return args + fingerprints;
}

QStringList importArgs(const QStringList& files)
{
    return QStringList { QStringLiteral("--batch"), QStringLiteral("--import"), QStringLiteral("--") } + files;
}

QStringList receiveArgs(const QStringList& fingerprints, const QString& keyserver)
{
    QStringList args { QStringLiteral("--batch") };
    if (!keyserver.isEmpty())
    {
        args << QStringLiteral("--keyserver") << keyserver;
    }
    args << QStringLiteral("--recv-keys") << QStringLiteral("--");
    return args + fingerprints;
}

}  // namespace PgpKeys
