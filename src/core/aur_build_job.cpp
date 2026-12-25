#include "aur_build_job.h"
#include "../utils/logging.h"
#include "package_commands.h"
#include "pgp_keys.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QTimer>
#include <csignal>
#include <unistd.h>

namespace
{

// makepkg's E_ALREADY_BUILT: the package file for this version exists.
constexpr int MakepkgAlreadyBuilt = 13;
// gpg's exit code for any error, including "a listed key is not in the
// keyring" and a failed import or receive. Whether the keys are there is
// decided by listing them afterwards, not by this code.
constexpr int GpgError = 2;
constexpr int KillTimeoutMs = 5000;

}  // namespace

AurBuildJob::AurBuildJob(const QString& pkgbase, QObject* parent)
    : AurBuildJob(pkgbase, AurBuildJobConfig { }, parent)
{
}

AurBuildJob::AurBuildJob(const QString& pkgbase, const AurBuildJobConfig& config, QObject* parent)
    : QObject(parent)
    , m_pkgbase(pkgbase)
    , m_config(config)
{
    if (m_config.cacheRoot.isEmpty())
    {
        m_config.cacheRoot = defaultCacheRoot();
    }
}

AurBuildJob::~AurBuildJob()
{
    if (m_process && m_process->state() != QProcess::NotRunning)
    {
        // The QProcess destructor reaps it; take the whole group down first.
        m_process->disconnect(this);
        const pid_t group = static_cast<pid_t>(m_process->processId());
        if (group > 0)
        {
            ::kill(-group, SIGKILL);
        }
    }
}

QString AurBuildJob::defaultCacheRoot()
{
    // Not CacheLocation: it includes the organization name ("Arch Linux
    // GUI"), and some PKGBUILDs break on spaces in their build path.
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/explorer/aur");
}

QString AurBuildJob::buildDirectory() const
{
    return m_config.cacheRoot + '/' + m_pkgbase;
}

void AurBuildJob::setStage(Stage stage)
{
    if (m_stage != stage)
    {
        m_stage = stage;
        emit stageChanged(stage);
    }
}

void AurBuildJob::fail(const QString& message)
{
    spdlog::error("AUR build of {} failed: {}", m_pkgbase.toStdString(), message.toStdString());
    setStage(Stage::Failed);
    emit failed(message);
}

void AurBuildJob::start()
{
    if (m_stage != Stage::Idle)
    {
        return;
    }
    setStage(Stage::Fetching);

    QString problem;
    if (m_config.runningAsRoot && m_config.runningAsRoot())
    {
        problem = tr("AUR packages are never built as root");
    }
    else if (!PackageCommands::isValidPackageName(m_pkgbase))
    {
        problem = tr("Invalid AUR package name: %1").arg(m_pkgbase);
    }

    if (!problem.isEmpty())
    {
        QMetaObject::invokeMethod(this, [this, problem]() { fail(problem); }, Qt::QueuedConnection);
        return;
    }

    fetch();
}

void AurBuildJob::fetch()
{
    const QString dir = buildDirectory();
    if (QFileInfo::exists(dir + QStringLiteral("/.git")))
    {
        run(m_config.gitProgram,
            { "-C", dir, "rev-parse", "HEAD" },
            dir,
            true,
            [this](const QByteArray& out)
            {
                m_oldHead = QString::fromUtf8(out).trimmed();
                pull();
            });
        return;
    }

    if (!QDir().mkpath(m_config.cacheRoot))
    {
        fail(tr("Cannot create %1").arg(m_config.cacheRoot));
        return;
    }
    // A leftover directory without .git (interrupted clone) would make git refuse.
    if (QFileInfo::exists(dir) && !QDir(dir).removeRecursively())
    {
        fail(tr("Cannot remove the incomplete clone in %1").arg(dir));
        return;
    }

    const QString url = m_config.aurUrl + '/' + m_pkgbase + QStringLiteral(".git");
    run(m_config.gitProgram,
        { "clone", "--depth=1", "--", url, dir },
        m_config.cacheRoot,
        false,
        [this, dir](const QByteArray&)
        {
            // Cloning a name the AUR doesn't have gives an empty repository.
            if (!QFileInfo::exists(dir + QStringLiteral("/PKGBUILD")))
            {
                QDir(dir).removeRecursively();
                fail(tr("%1 was not found in the AUR").arg(m_pkgbase));
                return;
            }
            readSrcInfo();
        });
}

void AurBuildJob::pull()
{
    const QString dir = buildDirectory();
    run(m_config.gitProgram,
        { "-C", dir, "pull", "--ff-only" },
        dir,
        false,
        [this, dir](const QByteArray&)
        {
            run(m_config.gitProgram,
                { "-C", dir, "rev-parse", "HEAD" },
                dir,
                true,
                [this, dir](const QByteArray& out)
                {
                    const QString newHead = QString::fromUtf8(out).trimmed();
                    if (newHead == m_oldHead || m_oldHead.isEmpty())
                    {
                        readSrcInfo();
                        return;
                    }
                    run(m_config.gitProgram,
                        { "-C", dir, "diff", m_oldHead, newHead, "--" },
                        dir,
                        true,
                        [this](const QByteArray& diff)
                        {
                            m_diff = QString::fromUtf8(diff);
                            readSrcInfo();
                        });
                });
        });
}

void AurBuildJob::readSrcInfo()
{
    setStage(Stage::ReadingSrcInfo);
    const QString dir = buildDirectory();

    // The AUR requires a .SRCINFO in every commit. It is read as data:
    // `makepkg --printsrcinfo` would source the PKGBUILD, running code from
    // the AUR before the user has reviewed it.
    QFile srcinfoFile(dir + QStringLiteral("/.SRCINFO"));
    if (!srcinfoFile.open(QIODevice::ReadOnly))
    {
        fail(tr("%1 has no .SRCINFO file").arg(m_pkgbase));
        return;
    }
    const SrcInfoParseResult parsed = parseSrcInfo(QString::fromUtf8(srcinfoFile.readAll()));
    if (!parsed.ok)
    {
        fail(tr("Could not read the package information of %1: %2").arg(m_pkgbase, parsed.error));
        return;
    }
    m_srcinfo = parsed.srcinfo;

    QFile pkgbuild(dir + QStringLiteral("/PKGBUILD"));
    if (!pkgbuild.open(QIODevice::ReadOnly))
    {
        fail(tr("Cannot read the PKGBUILD of %1").arg(m_pkgbase));
        return;
    }

    setStage(Stage::AwaitingReview);
    emit reviewRequested(QString::fromUtf8(pkgbuild.readAll()), m_diff);
}

void AurBuildJob::continueBuild()
{
    if (m_stage != Stage::AwaitingReview)
    {
        return;
    }

    const PgpKeys::ValidPgpKeys keys = PgpKeys::validPgpKeys(m_srcinfo);
    for (const auto& entry : keys.invalid)
    {
        emit outputLine(
            tr("Ignoring validpgpkeys entry \"%1\" of %2: not a full key fingerprint").arg(entry, m_pkgbase));
    }
    m_pgpKeys = keys.fingerprints;
    if (m_pgpKeys.isEmpty())
    {
        build();
        return;
    }

    setStage(Stage::ImportingKeys);
    emit outputLine(tr(">> Checking your GnuPG keyring for the PGP keys that the sources of %1 are signed with: %2")
                        .arg(m_pkgbase, m_pgpKeys.join(", ")));
    checkKeys(0);
}

void AurBuildJob::checkKeys(int attempt)
{
    const QString dir = buildDirectory();
    run(
        m_config.gpgProgram,
        PgpKeys::listArgs(m_pgpKeys),
        dir,
        true,
        [this, attempt, dir](const QByteArray& out)
        {
            const QStringList missing = PgpKeys::missingKeys(m_pgpKeys, QString::fromUtf8(out));
            if (missing.isEmpty())
            {
                build();
                return;
            }

            int next = attempt;
            if (next == 0)
            {
                // The AUR package's own copy of its keys, as makepkg --source
                // exports them. Only files named after a listed fingerprint.
                const QDir keyDir(dir + QStringLiteral("/keys/pgp"));
                const QStringList names
                    = PgpKeys::keyFilesFor(missing, keyDir.entryList(QDir::Files | QDir::NoSymLinks));
                if (!names.isEmpty())
                {
                    QStringList files;
                    for (const auto& name : names)
                    {
                        files.append(keyDir.filePath(name));
                    }
                    emit outputLine(
                        tr(">> Importing PGP keys from %1's keys/pgp: %2").arg(m_pkgbase, names.join(", ")));
                    run(
                        m_config.gpgProgram,
                        PgpKeys::importArgs(files),
                        dir,
                        false,
                        [this](const QByteArray&) { checkKeys(1); },
                        GpgError);
                    return;
                }
                next = 1;
            }

            const int index = next - 1;
            if (index < m_config.keyservers.size())
            {
                const QString keyserver = m_config.keyservers.at(index);
                emit outputLine(
                    tr(">> Receiving PGP keys %1 from %2")
                        .arg(missing.join(", "), keyserver.isEmpty() ? tr("gpg's default keyserver") : keyserver));
                run(
                    m_config.gpgProgram,
                    PgpKeys::receiveArgs(missing, keyserver),
                    dir,
                    false,
                    [this, next](const QByteArray&) { checkKeys(next + 1); },
                    GpgError);
                return;
            }

            fail(tr("The sources of %1 are signed with PGP keys that could not be imported into your GnuPG keyring: "
                    "%2. Neither the package's keys/pgp nor a keyserver provided them (is the internet "
                    "connection working?). Without them makepkg fails with \"One or more PGP keys could "
                    "not be verified!\". Import them yourself with: gpg --recv-keys %3")
                     .arg(m_pkgbase, missing.join(", "), missing.join(' ')));
        },
        GpgError);
}

void AurBuildJob::build()
{
    setStage(Stage::Building);
    run(
        m_config.makepkgProgram,
        { "--noconfirm" },
        buildDirectory(),
        false,
        [this](const QByteArray&) { listPackages(); },
        MakepkgAlreadyBuilt);
}

void AurBuildJob::listPackages()
{
    setStage(Stage::ListingPackages);
    run(m_config.makepkgProgram,
        { "--packagelist" },
        buildDirectory(),
        true,
        [this](const QByteArray& out)
        {
            QStringList files;
            const QStringList lines = QString::fromUtf8(out).split('\n', Qt::SkipEmptyParts);
            for (const auto& line : lines)
            {
                const QString path = line.trimmed();
                if (QFileInfo(path).isAbsolute() && QFileInfo::exists(path))
                {
                    files.append(path);
                }
            }

            if (files.isEmpty())
            {
                fail(tr("makepkg finished but no package file of %1 was found").arg(m_pkgbase));
                return;
            }

            setStage(Stage::Finished);
            emit finished(files);
        });
}

void AurBuildJob::cancel()
{
    if (m_stage == Stage::Idle || m_stage == Stage::Finished || m_stage == Stage::Failed || m_stage == Stage::Cancelled)
    {
        return;
    }

    setStage(Stage::Cancelled);
    if (m_process && m_process->state() != QProcess::NotRunning)
    {
        QPointer<QProcess> process = m_process;
        const pid_t group = static_cast<pid_t>(process->processId());
        if (group > 0)
        {
            ::kill(-group, SIGTERM);
        }
        QTimer::singleShot(KillTimeoutMs,
                           process,
                           [process, group]()
                           {
                               if (process && process->state() != QProcess::NotRunning && group > 0)
                               {
                                   ::kill(-group, SIGKILL);
                               }
                           });
    }
    emit cancelled();
}

void AurBuildJob::forwardLines(QByteArray& buffer, const QByteArray& data, bool flush)
{
    buffer += data;
    qsizetype newline;
    while ((newline = buffer.indexOf('\n')) >= 0)
    {
        emit outputLine(QString::fromUtf8(buffer.left(newline)).trimmed());
        buffer.remove(0, newline + 1);
    }
    if (flush && !buffer.isEmpty())
    {
        emit outputLine(QString::fromUtf8(buffer).trimmed());
        buffer.clear();
    }
}

void AurBuildJob::run(const QString& program,
                      const QStringList& args,
                      const QString& workingDirectory,
                      bool captureStdout,
                      const Continuation& onSuccess,
                      int extraOkCode)
{
    if (m_process)
    {
        m_process->deleteLater();
    }
    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();
    m_captured.clear();

    auto* process = new QProcess(this);
    m_process = process;
    process->setProgram(program);
    process->setArguments(args);
    process->setWorkingDirectory(workingDirectory);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    // Own process group, so cancel() reaches makepkg's compilers too.
    process->setChildProcessModifier([]() { ::setpgid(0, 0); });

    connect(process,
            &QProcess::readyReadStandardOutput,
            this,
            [this, process, captureStdout]()
            {
                const QByteArray data = process->readAllStandardOutput();
                if (captureStdout)
                {
                    m_captured += data;
                }
                else
                {
                    forwardLines(m_stdoutBuffer, data, false);
                }
            });
    connect(process,
            &QProcess::readyReadStandardError,
            this,
            [this, process]() { forwardLines(m_stderrBuffer, process->readAllStandardError(), false); });

    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, process, program](QProcess::ProcessError error)
            {
                if (error == QProcess::FailedToStart && process == m_process && m_stage != Stage::Cancelled)
                {
                    fail(tr("Could not run %1: %2").arg(program, process->errorString()));
                }
            });

    connect(process,
            &QProcess::finished,
            this,
            [this, process, program, captureStdout, onSuccess, extraOkCode](int exitCode, QProcess::ExitStatus status)
            {
                if (process != m_process || m_stage == Stage::Cancelled || m_stage == Stage::Failed)
                {
                    return;
                }
                if (!captureStdout)
                {
                    forwardLines(m_stdoutBuffer, process->readAllStandardOutput(), true);
                }
                else
                {
                    m_captured += process->readAllStandardOutput();
                }
                forwardLines(m_stderrBuffer, process->readAllStandardError(), true);

                if (status != QProcess::NormalExit)
                {
                    fail(tr("%1 crashed").arg(program));
                    return;
                }
                if (exitCode != 0 && exitCode != extraOkCode)
                {
                    fail(tr("%1 exited with code %2").arg(program).arg(exitCode));
                    return;
                }
                const QByteArray captured = m_captured;  // run() in onSuccess clears m_captured
                onSuccess(captured);
            });

    spdlog::debug("AUR build {}: {} {}", m_pkgbase.toStdString(), program.toStdString(), args.join(' ').toStdString());
    process->start();
    process->closeWriteChannel();
}
