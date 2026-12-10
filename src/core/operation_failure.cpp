#include "operation_failure.h"

#include <QRegularExpression>
#include <QSet>

#include <array>

namespace
{

using Kind = OperationFailure::Kind;

// Unique strings in first-seen order, at most maxDetails; the rest counted.
struct DetailList
{
    QStringList items;
    qsizetype more = 0;

    void add(const QString& item)
    {
        if (item.isEmpty() || items.contains(item))
        {
            return;
        }
        if (items.size() < OperationFailure::maxDetails)
        {
            items << item;
        }
        else
        {
            ++more;
        }
    }
};

enum DetailSlot
{
    SignatureSlot,
    DownloadSlot,
    BreaksSlot,
    UnsatisfiedSlot,
    ConflictSlot,
    TargetSlot,
    SlotCount,
};

// What one pass over the output found, per kind.
struct Findings
{
    bool cancelled = false;
    bool locked = false;
    bool keyring = false;
    bool diskSpace = false;
    bool conflictingFiles = false;
    bool signature = false;
    bool download = false;
    // gpgme found no signature data: the mirror served something that is not
    // a signature (an error page, an empty file), not a keyring problem.
    bool noSignatureData = false;
    bool breaksDependency = false;
    bool unsatisfied = false;
    bool packageConflicts = false;
    bool targetNotFound = false;

    QString lockFile;
    QString partition;
    QList<FileConflict> files;
    qsizetype moreFiles = 0;
    QSet<QString> seenFiles;
    std::array<DetailList, SlotCount> details;
};

bool containsAny(const QString& line, std::initializer_list<const char*> needles)
{
    for (const char* needle : needles)
    {
        if (line.contains(QLatin1String(needle)))
        {
            return true;
        }
    }
    return false;
}

void scanLine(const QString& rawLine, Findings& found)
{
    const QString line = rawLine.trimmed();
    if (line.isEmpty())
    {
        return;
    }

    // The helper's "Operation cancelled", or PackageManager's "... by user".
    if (line.startsWith(QLatin1String("Operation cancelled")))
    {
        found.cancelled = true;
    }

    // error: failed to init transaction (unable to lock database)
    // error: could not lock database: File exists
    //   running, you can remove /var/lib/pacman/db.lck
    if (containsAny(line, { "unable to lock database", "could not lock database" }))
    {
        found.locked = true;
    }
    static const QRegularExpression lockFile(QStringLiteral("you can remove (\\S+db\\.lck)"));
    if (const QRegularExpressionMatch match = lockFile.match(line); match.hasMatch())
    {
        found.lockFile = match.captured(1);
    }

    // warning: Public keyring not found; have you run 'pacman-key --init'?
    // error: keyring is not writable
    if (containsAny(line, { "Public keyring not found", "keyring is not writable" }))
    {
        found.keyring = true;
    }

    // error: Partition /mnt/var too full: 1234 blocks needed, 12 blocks free
    // error: not enough free disk space
    static const QRegularExpression partition(QStringLiteral("Partition (\\S+) too full"));
    if (const QRegularExpressionMatch match = partition.match(line); match.hasMatch())
    {
        found.diskSpace = true;
        found.partition = match.captured(1);
    }
    if (line.contains(QLatin1String("not enough free disk space")))
    {
        found.diskSpace = true;
    }

    // error: failed to commit transaction (conflicting files)
    // foo: /usr/bin/foo exists in filesystem (owned by bar)
    static const QRegularExpression fileConflict(
        QStringLiteral("^(\\S+): (/.*) exists in filesystem(?: \\(owned by (\\S+)\\))?$"));
    if (const QRegularExpressionMatch match = fileConflict.match(line); match.hasMatch())
    {
        found.conflictingFiles = true;
        // Each file once: the helper's result repeats the output's last lines.
        const QString key = match.captured(1) + QLatin1Char(' ') + match.captured(2);
        if (!found.seenFiles.contains(key))
        {
            found.seenFiles.insert(key);
            if (found.files.size() < OperationFailure::maxDetails)
            {
                found.files << FileConflict { match.captured(1), match.captured(2), match.captured(3) };
            }
            else
            {
                ++found.moreFiles;
            }
        }
    }
    if (line.contains(QLatin1String("(conflicting files)")))
    {
        found.conflictingFiles = true;
    }

    // error: foo: signature from "Name <mail>" is unknown trust (also
    // "marginal trust", "invalid", "should never be trusted")
    // error: foo: key "ABCD..." is unknown
    // error: key "ABCD..." could not be looked up remotely
    // error: required key missing from keyring
    // :: File /var/cache/pacman/pkg/foo.pkg.tar.zst is corrupted (invalid or corrupted package (PGP signature)).
    static const QRegularExpression signer(
        QStringLiteral("^(?:error: )?(\\S+): (?:signature from \".*\" (?:is|should)|key \".*\" is unknown)"));
    if (const QRegularExpressionMatch match = signer.match(line); match.hasMatch())
    {
        found.signature = true;
        found.details[SignatureSlot].add(match.captured(1));
    }
    if (containsAny(line,
                    { "(PGP signature)",
                      "could not be looked up remotely",
                      "could not be imported",
                      "required key missing from keyring" }))
    {
        found.signature = true;
    }

    // error: failed retrieving file 'foo.pkg.tar.zst' from mirror : The requested URL returned error: 404
    // warning: failed to retrieve some files
    // error: failed to synchronize all databases (download library error)
    // error: GPGME error: No data
    static const QRegularExpression retrieving(QStringLiteral("failed retrieving file '([^']+)'"));
    if (const QRegularExpressionMatch match = retrieving.match(line); match.hasMatch())
    {
        found.download = true;
        found.details[DownloadSlot].add(match.captured(1));
    }
    if (containsAny(line,
                    { "failed to retrieve some files", "failed to synchronize all databases", "returned error: 404" }))
    {
        found.download = true;
    }
    if (line.contains(QLatin1String("GPGME error: No data")))
    {
        found.noSignatureData = true;
    }

    // :: removing foo breaks dependency 'foo' required by bar
    static const QRegularExpression breaks(
        QStringLiteral("removing \\S+ breaks dependency '[^']+' required by (\\S+)"));
    if (const QRegularExpressionMatch match = breaks.match(line); match.hasMatch())
    {
        found.breaksDependency = true;
        found.details[BreaksSlot].add(match.captured(1));
    }

    // error: failed to prepare transaction (could not satisfy dependencies)
    // :: unable to satisfy dependency 'lib>=2' required by foo
    // warning: cannot resolve "lib>=2", a dependency of "foo"
    static const QRegularExpression unsatisfied(
        QStringLiteral("unable to satisfy dependency '([^']+)' required by (\\S+)"));
    static const QRegularExpression unresolved(
        QStringLiteral("cannot resolve \"([^\"]+)\", a dependency of \"([^\"]+)\""));
    for (const QRegularExpression* expression : { &unsatisfied, &unresolved })
    {
        if (const QRegularExpressionMatch match = expression->match(line); match.hasMatch())
        {
            found.unsatisfied = true;
            found.details[UnsatisfiedSlot].add(
                QStringLiteral("%1 (required by %2)").arg(match.captured(1), match.captured(2)));
        }
    }
    if (line.contains(QLatin1String("could not satisfy dependencies")))
    {
        found.unsatisfied = true;
    }

    // error: unresolvable package conflicts detected
    // error: failed to prepare transaction (conflicting dependencies)
    // :: foo and bar are in conflict
    static const QRegularExpression inConflict(QStringLiteral(":: (\\S+) and (\\S+) are in conflict"));
    if (const QRegularExpressionMatch match = inConflict.match(line); match.hasMatch())
    {
        found.packageConflicts = true;
        found.details[ConflictSlot].add(match.captured(1));
        found.details[ConflictSlot].add(match.captured(2));
    }
    if (containsAny(line, { "unresolvable package conflicts", "(conflicting dependencies)" }))
    {
        found.packageConflicts = true;
    }

    // error: target not found: foo
    static const QRegularExpression target(QStringLiteral("target not found: (\\S+)"));
    if (const QRegularExpressionMatch match = target.match(line); match.hasMatch())
    {
        found.targetNotFound = true;
        found.details[TargetSlot].add(match.captured(1));
    }
}

OperationFailure withDetails(Kind kind, const DetailList& details)
{
    OperationFailure failure;
    failure.kind = kind;
    failure.packages = details.items;
    failure.morePackages = details.more;
    return failure;
}

}  // namespace

namespace OperationFailures
{

OperationFailure classify(const QStringList& lines, int exitCode)
{
    if (exitCode == 0)
    {
        return { };
    }

    Findings found;
    for (const QString& line : lines)
    {
        scanLine(line, found);
    }

    // Root causes first: a lock stops pacman before anything else happens; a
    // missing keyring causes the signature errors that follow it.
    if (found.cancelled)
    {
        return withDetails(Kind::Cancelled, { });
    }
    if (found.locked)
    {
        OperationFailure failure = withDetails(Kind::DatabaseLocked, { });
        failure.path = found.lockFile;
        return failure;
    }
    if (found.keyring)
    {
        return withDetails(Kind::KeyringNotSetUp, { });
    }
    if (found.diskSpace)
    {
        OperationFailure failure = withDetails(Kind::NotEnoughDiskSpace, { });
        failure.path = found.partition;
        return failure;
    }
    if (found.conflictingFiles)
    {
        OperationFailure failure = withDetails(Kind::ConflictingFiles, { });
        failure.files = found.files;
        failure.moreFiles = found.moreFiles;
        DetailList packages;
        for (const FileConflict& file : found.files)
        {
            packages.add(file.package);
        }
        failure.packages = packages.items;
        return failure;
    }
    // A signature that cannot be checked because the download failed is a
    // download problem, unless pacman did check one and rejected it.
    if (found.noSignatureData || (found.download && !found.signature))
    {
        return withDetails(Kind::DownloadFailed, found.details[DownloadSlot]);
    }
    if (found.signature)
    {
        return withDetails(Kind::SignatureProblem, found.details[SignatureSlot]);
    }
    if (found.breaksDependency)
    {
        return withDetails(Kind::BreaksDependency, found.details[BreaksSlot]);
    }
    if (found.unsatisfied)
    {
        return withDetails(Kind::UnsatisfiedDependencies, found.details[UnsatisfiedSlot]);
    }
    if (found.packageConflicts)
    {
        return withDetails(Kind::PackageConflicts, found.details[ConflictSlot]);
    }
    if (found.targetNotFound)
    {
        return withDetails(Kind::TargetNotFound, found.details[TargetSlot]);
    }
    return withDetails(Kind::Unknown, { });
}

}  // namespace OperationFailures
