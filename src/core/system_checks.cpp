#include "system_checks.h"

#include "alpm_config.h"
#include "proc_scan.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>

#include <algorithm>

namespace
{

// For lupdate: SystemChecks is the translation context.
struct Text
{
    Q_DECLARE_TR_FUNCTIONS(SystemChecks)
};

const QString defaultGpgDir = QStringLiteral("/etc/pacman.d/gnupg/");

QString withTrailingSlash(QString path)
{
    if (!path.endsWith(QLatin1Char('/')))
    {
        path.append(QLatin1Char('/'));
    }
    return path;
}

// The line without its comment, trimmed.
QString stripComment(const QString& rawLine)
{
    QString line = rawLine;
    const qsizetype hash = line.indexOf(QLatin1Char('#'));
    if (hash >= 0)
    {
        line.truncate(hash);
    }
    return line.trimmed();
}

// Splits "Key = Value"; false for lines without a value.
bool splitDirective(const QString& line, QString& key, QString& value)
{
    const qsizetype eq = line.indexOf(QLatin1Char('='));
    if (eq < 0)
    {
        return false;
    }
    key = line.left(eq).trimmed();
    value = line.mid(eq + 1).trimmed();
    return !value.isEmpty();
}

QString readFile(const QString& path, bool* ok = nullptr)
{
    QFile file(path);
    const bool opened = file.open(QIODevice::ReadOnly);
    if (ok)
    {
        *ok = opened;
    }
    return opened ? QString::fromUtf8(file.readAll()) : QString();
}

// An Include value, with globs expanded as pacman does (sorted).
QStringList expandInclude(const QString& include)
{
    if (!include.contains(QLatin1Char('*')) && !include.contains(QLatin1Char('?'))
        && !include.contains(QLatin1Char('[')))
    {
        return { include };
    }
    const QFileInfo info(include);
    const QDir dir = info.dir();
    QStringList files;
    for (const QString& name : dir.entryList({ info.fileName() }, QDir::Files | QDir::Readable, QDir::Name))
    {
        files << dir.filePath(name);
    }
    return files.isEmpty() ? QStringList { include } : files;
}

QString joinNames(const QStringList& names)
{
    return names.join(QStringLiteral(", "));
}

}  // namespace

namespace SystemChecks
{

ConfigSummary parseConfig(const QString& contents)
{
    ConfigSummary summary;
    // DBPath with RootDir taken into account, as AlpmWrapper opens it.
    summary.dbPath = withTrailingSlash(parseAlpmConfig(contents).dbPath);
    summary.gpgDir = defaultGpgDir;

    QString section;
    RepositorySection* repository = nullptr;
    const QStringList lines = contents.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines)
    {
        const QString line = stripComment(rawLine);
        if (line.isEmpty())
        {
            continue;
        }
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']')))
        {
            section = line.mid(1, line.length() - 2).trimmed();
            repository = nullptr;
            if (section.isEmpty() || section == QLatin1String("options"))
            {
                continue;
            }
            const auto existing = std::find_if(summary.repositories.begin(),
                                               summary.repositories.end(),
                                               [&section](const RepositorySection& r) { return r.name == section; });
            if (existing != summary.repositories.end())
            {
                repository = &*existing;
            }
            else
            {
                summary.repositories.append(RepositorySection { .name = section, .includes = { }, .servers = 0 });
                repository = &summary.repositories.last();
            }
            continue;
        }

        QString key;
        QString value;
        if (!splitDirective(line, key, value))
        {
            continue;
        }
        if (section == QLatin1String("options"))
        {
            // Not relative to RootDir, as in pacman.
            if (key == QLatin1String("GpgDir"))
            {
                summary.gpgDir = withTrailingSlash(value);
            }
        }
        else if (repository)
        {
            if (key == QLatin1String("Include"))
            {
                repository->includes << value;
            }
            else if (key == QLatin1String("Server"))
            {
                ++repository->servers;
            }
        }
    }
    return summary;
}

int countServers(const QString& contents)
{
    int servers = 0;
    const QStringList lines = contents.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines)
    {
        QString key;
        QString value;
        if (splitDirective(stripComment(rawLine), key, value) && key == QLatin1String("Server"))
        {
            ++servers;
        }
    }
    return servers;
}

bool hasKeyring(const QString& gpgDir)
{
    const QDir dir(gpgDir);
    for (const char* name : { "pubring.gpg", "pubring.kbx" })
    {
        const QFileInfo info(dir.filePath(QString::fromLatin1(name)));
        if (info.isFile() && info.size() > 0)
        {
            return true;
        }
    }
    return false;
}

Snapshot takeSnapshot(const Paths& paths)
{
    Snapshot snapshot;
    snapshot.configPath = paths.pacmanConf;
    const QString contents = readFile(paths.pacmanConf, &snapshot.configRead);
    const ConfigSummary config = parseConfig(contents);

    snapshot.gpgDir = config.gpgDir;
    snapshot.keyringPresent = hasKeyring(config.gpgDir);

    snapshot.lockPath = config.dbPath + QStringLiteral("db.lck");
    const QFileInfo lock(snapshot.lockPath);
    snapshot.lockPresent = lock.exists() || lock.isSymLink();
    snapshot.pacmanRunning = ProcScan::isProcessRunning(paths.procRoot, QStringLiteral("pacman"));

    snapshot.repositoryCount = static_cast<int>(config.repositories.size());
    // Each mirrorlist is read once, however many repositories include it.
    QHash<QString, int> serversInFile;
    for (const RepositorySection& repository : config.repositories)
    {
        const QFileInfo db(config.dbPath + QStringLiteral("sync/") + repository.name + QStringLiteral(".db"));
        snapshot.databases << Database {
            .repository = repository.name,
            .exists = db.isFile(),
            .modified = db.isFile() ? db.lastModified() : QDateTime(),
        };

        int servers = repository.servers;
        QStringList files;
        for (const QString& include : repository.includes)
        {
            for (const QString& file : expandInclude(include))
            {
                files << file;
                if (!serversInFile.contains(file))
                {
                    serversInFile.insert(file, countServers(readFile(file)));
                }
                servers += serversInFile.value(file);
            }
        }
        if (servers == 0)
        {
            snapshot.mirrorGaps << MirrorGap { .repository = repository.name, .files = files };
        }
    }
    return snapshot;
}

Result keyringResult(bool keyringPresent, SystemdUnit::State pacmanInit)
{
    Result result { .check = Check::Keyring, .level = Level::Ok, .text = { }, .action = Action::None };
    if (pacmanInit == SystemdUnit::State::Busy)
    {
        // Half-built until pacman-init.service is done, even if pubring.gpg exists.
        result.level = Level::Pending;
        result.text = Text::tr("Preparing package signing keys…");
    }
    else if (!keyringPresent)
    {
        result.level = Level::Blocking;
        result.text = Text::tr("The package signing keys are not set up, so packages cannot be verified.");
        result.action = Action::SetUpKeys;
    }
    else
    {
        result.text = Text::tr("Package signing keys are ready.");
    }
    return result;
}

Result lockResult(bool lockPresent, bool pacmanRunning)
{
    Result result { .check = Check::Lock, .level = Level::Ok, .text = { }, .action = Action::None };
    if (!lockPresent)
    {
        result.text = Text::tr("No other package manager is running.");
    }
    else if (pacmanRunning)
    {
        result.level = Level::Blocking;
        result.text = Text::tr("Another package manager is running. Explorer continues when it has finished.");
    }
    else
    {
        result.level = Level::Blocking;
        result.text = Text::tr("The package database is locked, but no package manager is running. An "
                               "interrupted update may have left the lock behind.");
        result.action = Action::RemoveStaleLock;
    }
    return result;
}

Result databasesResult(const QList<Database>& databases, const QDateTime& now, int staleHours)
{
    Result result { .check = Check::Databases, .level = Level::Ok, .text = { }, .action = Action::None };
    QStringList missing;
    QDateTime newest;
    for (const Database& database : databases)
    {
        if (!database.exists)
        {
            missing << database.repository;
        }
        else if (!newest.isValid() || database.modified > newest)
        {
            newest = database.modified;
        }
    }

    if (!missing.isEmpty())
    {
        result.level = Level::Blocking;
        result.text = Text::tr("The package lists of %1 have never been downloaded.").arg(joinNames(missing));
        result.action = Action::UpdateSystem;
        return result;
    }

    // A clock behind the mirror's gives a negative age: up to date.
    const qint64 ageSeconds = newest.isValid() ? std::max<qint64>(0, newest.secsTo(now)) : 0;
    const qint64 hours = ageSeconds / 3600;
    if (newest.isValid() && staleHours > 0 && hours >= staleHours)
    {
        result.level = Level::Warning;
        result.action = Action::UpdateSystem;
        // %n is plural-aware with a translation; without one, English
        // needs the singular spelled out (hours is at least 1 here, days 2).
        if (hours >= 48)
        {
            result.text = Text::tr(
                "Package lists are out of date: updated %n days ago.", nullptr, static_cast<int>(hours / 24));
        }
        else if (hours == 1)
        {
            result.text = Text::tr("Package lists are out of date: updated an hour ago.");
        }
        else
        {
            result.text
                = Text::tr("Package lists are out of date: updated %n hours ago.", nullptr, static_cast<int>(hours));
        }
        return result;
    }
    result.text = Text::tr("Package lists are up to date.");
    return result;
}

Result mirrorsResult(bool configRead, const QString& configPath, int repositoryCount, const QList<MirrorGap>& gaps)
{
    Result result { .check = Check::Mirrors, .level = Level::Blocking, .text = { }, .action = Action::None };
    if (!configRead)
    {
        result.text = Text::tr("Cannot read %1, so no package repositories are known.").arg(configPath);
        return result;
    }
    if (repositoryCount == 0)
    {
        result.text = Text::tr("No package repositories are enabled in %1.").arg(configPath);
        return result;
    }
    if (gaps.isEmpty())
    {
        result.level = Level::Ok;
        result.text = Text::tr("Package mirrors are enabled.");
        return result;
    }

    QStringList repositories;
    QStringList files;
    for (const MirrorGap& gap : gaps)
    {
        repositories << gap.repository;
        for (const QString& file : gap.files)
        {
            if (!files.contains(file))
            {
                files << file;
            }
            // Archer edits the official mirror list.
            if (QFileInfo(file).fileName() == QLatin1String("mirrorlist"))
            {
                result.action = Action::OpenMirrorlist;
            }
        }
    }
    result.text = files.isEmpty()
        ? Text::tr("No package mirrors are enabled for %1.").arg(joinNames(repositories))
        : Text::tr("No package mirrors are enabled for %1 (in %2).").arg(joinNames(repositories), joinNames(files));
    return result;
}

QList<Result> evaluate(const Snapshot& snapshot, SystemdUnit::State pacmanInit, const QDateTime& now, int staleHours)
{
    return {
        keyringResult(snapshot.keyringPresent, pacmanInit),
        lockResult(snapshot.lockPresent, snapshot.pacmanRunning),
        databasesResult(snapshot.databases, now, staleHours),
        mirrorsResult(snapshot.configRead, snapshot.configPath, snapshot.repositoryCount, snapshot.mirrorGaps),
    };
}

QList<Result> pendingResults()
{
    return {
        Result { .check = Check::Keyring,
                 .level = Level::Pending,
                 .text = Text::tr("Checking package signing keys…"),
                 .action = Action::None },
        Result { .check = Check::Lock,
                 .level = Level::Pending,
                 .text = Text::tr("Checking for other package managers…"),
                 .action = Action::None },
        Result { .check = Check::Databases,
                 .level = Level::Pending,
                 .text = Text::tr("Checking package lists…"),
                 .action = Action::None },
        Result { .check = Check::Mirrors,
                 .level = Level::Pending,
                 .text = Text::tr("Checking package mirrors…"),
                 .action = Action::None },
    };
}

QString blockingReason(const QList<Result>& results, Operation operation)
{
    for (const Result& result : results)
    {
        if (result.level != Level::Blocking && result.level != Level::Pending)
        {
            continue;
        }
        if (operation == Operation::Upgrade && result.check == Check::Databases && result.level == Level::Blocking)
        {
            continue;
        }
        return result.text;
    }
    return { };
}

bool allOk(const QList<Result>& results)
{
    return std::all_of(results.cbegin(), results.cend(), [](const Result& r) { return r.level == Level::Ok; });
}

bool shouldRecheckSoon(const QList<Result>& results)
{
    return std::any_of(results.cbegin(),
                       results.cend(),
                       [](const Result& r)
                       {
                           return (r.check == Check::Lock && r.level == Level::Blocking)
                               || (r.check == Check::Keyring && r.level == Level::Pending);
                       });
}

}  // namespace SystemChecks
