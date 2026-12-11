#include "aur_pipeline_backend.h"

#include "../utils/logging.h"
#include "alpm_wrapper.h"
#include "aur_helper.h"
#include "helper_operations.h"
#include "operation_outcome.h"

#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QPromise>
#include <QRegularExpression>
#include <QThreadPool>
#include <fcntl.h>
#include <memory>
#include <unistd.h>

// ---------------------------------------------------------------------------
// Pure helpers
// ---------------------------------------------------------------------------

QString describeAurPlan(const AurDependencyPlan& plan)
{
    QString text;
    if (plan.repoPackages.isEmpty())
    {
        text += AurPipelineBackend::tr("No packages from the repositories are needed.\n");
    }
    else
    {
        text += AurPipelineBackend::tr("From the repositories, installed as dependencies:\n");
        text += QStringLiteral("    ") + plan.repoPackages.join(QStringLiteral(", ")) + '\n';
    }

    text += AurPipelineBackend::tr("Built from the AUR as your user, in this order:\n");
    int index = 1;
    for (const auto& step : plan.aurBuilds)
    {
        QString line = QStringLiteral("    %1. %2 %3").arg(index++).arg(step.pkgbase, step.srcinfo.fullVersion());
        if (step.packageNames != QStringList { step.pkgbase })
        {
            line += QStringLiteral(" (") + step.packageNames.join(QStringLiteral(", ")) + ')';
        }
        if (step.asDependency)
        {
            line += AurPipelineBackend::tr(", as a dependency");
        }
        text += line + '\n';
    }
    return text;
}

QString packageNameFromFile(const QString& path)
{
    // <name>-<[epoch:]pkgver>-<pkgrel>-<arch>.pkg.tar[.ext]; the name may
    // contain '-', the version, release and architecture don't.
    static const QRegularExpression pattern(
        QStringLiteral(R"(^(.+)-[^-/]+-[^-/]+-[^-/]+\.pkg\.tar(\.[A-Za-z0-9]+)?$)"));
    const QRegularExpressionMatch match = pattern.match(QFileInfo(path).fileName());
    return match.hasMatch() ? match.captured(1) : QString();
}

QStringList selectPackageFiles(const QStringList& files, const QStringList& packageNames)
{
    QStringList selected;
    for (const auto& name : packageNames)
    {
        for (const auto& file : files)
        {
            if (packageNameFromFile(file) == name)
            {
                selected.append(file);
                break;
            }
        }
    }
    return selected;
}

// ---------------------------------------------------------------------------
// AurPipelineBackend
// ---------------------------------------------------------------------------

AurPipelineBackend::AurPipelineBackend(QObject* parent)
    : AurPipelineBackend(new HelperClientOperations(), AurPipelineServices { }, parent)
{
    m_services = systemServices(new AurHelper(this));
}

AurPipelineBackend::AurPipelineBackend(HelperOperations* helper, const AurPipelineServices& services, QObject* parent)
    : AurBackend(parent)
    , m_helper(helper)
    , m_services(services)
{
    m_helper->setParent(this);
    connect(m_helper, &HelperOperations::operationStarted, this, &AurPipelineBackend::onHelperStarted);
    connect(m_helper, &HelperOperations::operationOutput, this, &AurPipelineBackend::onHelperOutput);
    connect(m_helper, &HelperOperations::operationProgress, this, &AurPipelineBackend::onHelperProgress);
    connect(m_helper, &HelperOperations::operationFinished, this, &AurPipelineBackend::onHelperFinished);
    connect(m_helper, &HelperOperations::requestFailed, this, &AurPipelineBackend::onHelperRequestFailed);
}

AurPipelineBackend::~AurPipelineBackend()
{
    // Jobs are children; disconnect so their teardown reports nothing here.
    for (const auto& fetched : std::as_const(m_fetched))
    {
        if (fetched.job)
        {
            fetched.job->disconnect(this);
        }
    }
    if (m_currentJob)
    {
        m_currentJob->disconnect(this);
    }
}

AurPipelineServices AurPipelineBackend::systemServices(AurHelper* aur)
{
    AurPipelineServices services;
    services.isSatisfiedLocally
        = [](const QString& dependency) { return AlpmWrapper::instance().isSatisfiedLocally(dependency); };
    services.findSyncSatisfier
        = [](const QString& dependency) { return AlpmWrapper::instance().findSyncSatisfier(dependency); };
    services.refreshDatabases = []() { AlpmWrapper::instance().refreshDatabases(); };
    services.findPendingUpdates = [aur](const AurPipelineServices::PendingUpdatesDone& done)
    {
        // libalpm off the GUI thread; the answer comes back on it.
        auto promise = std::make_shared<QPromise<QVector<UpdateInfo>>>();
        auto* watcher = new QFutureWatcher<QVector<UpdateInfo>>(aur);
        connect(watcher,
                &QFutureWatcher<QVector<UpdateInfo>>::finished,
                watcher,
                [watcher, done]()
                {
                    watcher->deleteLater();
                    done(watcher->future().resultCount() > 0 ? watcher->result() : QVector<UpdateInfo> { });
                });
        watcher->setFuture(promise->future());
        promise->start();
        QThreadPool::globalInstance()->start(
            [promise]()
            {
                promise->addResult(AlpmWrapper::instance().getAvailableUpdates());
                promise->finish();
            });
    };

    services.lookupPackageBases = [aur](const QStringList& names, const AurPipelineServices::PackageBasesDone& done)
    {
        // One context per request: deleting it drops both connections.
        auto* context = new QObject(aur);
        const quint64 id = aur->requestInfo(names);
        connect(aur,
                &AurHelper::infoReceived,
                context,
                [context, id, done](quint64 requestId, const QVector<PackageInfo>& packages)
                {
                    if (requestId != id)
                    {
                        return;
                    }
                    QHash<QString, QString> bases;
                    for (const auto& pkg : packages)
                    {
                        bases.insert(pkg.name, pkg.packageBase.isEmpty() ? pkg.name : pkg.packageBase);
                    }
                    context->deleteLater();
                    done(bases, QString());
                });
        connect(aur,
                &AurHelper::infoFailed,
                context,
                [context, id, done](quint64 requestId, const QString& message)
                {
                    if (requestId != id)
                    {
                        return;
                    }
                    context->deleteLater();
                    done({ }, message);
                });
    };

    services.findAurUpdates = [aur](const AurPipelineServices::UpdatesDone& done)
    {
        auto* context = new QObject(aur);
        const quint64 id = aur->checkUpdates();
        connect(aur,
                &AurHelper::updatesChecked,
                context,
                [context, id, done](quint64 requestId, const QVector<UpdateInfo>& updates)
                {
                    if (requestId != id)
                    {
                        return;
                    }
                    QStringList names;
                    for (const auto& update : updates)
                    {
                        names.append(update.name);
                    }
                    context->deleteLater();
                    done(names, QString());
                });
        connect(aur,
                &AurHelper::updatesCheckFailed,
                context,
                [context, id, done](quint64 requestId, const QString& message)
                {
                    if (requestId != id)
                    {
                        return;
                    }
                    context->deleteLater();
                    done({ }, message);
                });
    };

    return services;
}

QString AurPipelineBackend::name() const
{
    return QStringLiteral("makepkg");
}

void AurPipelineBackend::setState(State state)
{
    if (m_state != state)
    {
        m_state = state;
        emit stateChanged(state);
    }
}

void AurPipelineBackend::say(const QString& text)
{
    spdlog::info("{}", text.trimmed().toStdString());
    emit output(text);
}

bool AurPipelineBackend::begin()
{
    if (isRunning())
    {
        emit failedToStart(tr("Another AUR operation is already running"));
        return false;
    }
    m_upgrading = false;
    m_cancelRequested = false;
    m_targets.clear();
    m_outputTail.clear();
    m_reportedProgress = { };
    m_pkgbaseByName.clear();
    m_notInAur.clear();
    m_fetched.clear();
    m_fetchQueue.clear();
    m_plan = { };
    m_planSummary.clear();
    m_reviewId = 0;
    m_confirmationId = 0;
    m_upgradeForDeps = false;
    m_request = 0;
    m_cancelRequest = 0;
    m_operationId.clear();
    return true;
}

void AurPipelineBackend::install(const QString& packageName)
{
    if (!begin())
    {
        return;
    }
    m_targets = { packageName };
    m_progress.startInstall();
    startResolving();
}

void AurPipelineBackend::upgradeAll()
{
    if (!begin())
    {
        return;
    }
    m_upgrading = true;
    m_progress.startUpgrade();
    m_progress.upgradingRepositories();
    setState(State::UpgradingRepositories);
    say(tr(">> Upgrading repository packages (pacman -Syu, explorer-helper)\n"));
    reportProgress();
    startHelper(m_helper->upgrade(), HelperStep::RepoUpgrade);
}

void AurPipelineBackend::finish(bool success, const QString& message)
{
    ++m_generation;
    if (m_state == State::Reviewing && m_reviewId != 0)
    {
        emit reviewWithdrawn(m_reviewId);
    }
    m_reviewId = 0;
    if (m_state == State::ConfirmingUpgrade && m_confirmationId != 0)
    {
        emit upgradeConfirmationWithdrawn(m_confirmationId);
    }
    m_confirmationId = 0;

    // Jobs still waiting for their build hold no process; a running one is
    // stopped by its destructor.
    for (const auto& fetched : std::as_const(m_fetched))
    {
        fetched.job->disconnect(this);
        fetched.job->deleteLater();
    }
    if (m_currentJob && !m_fetched.contains(m_currentJob->pkgbase()))
    {
        m_currentJob->disconnect(this);
        m_currentJob->deleteLater();
    }
    m_currentJob = nullptr;
    m_fetched.clear();
    m_fetchQueue.clear();
    m_request = 0;
    m_cancelRequest = 0;
    m_operationId.clear();
    m_cancelRequested = false;
    setState(State::Idle);

    if (success)
    {
        spdlog::info("{}", message.toStdString());
    }
    else
    {
        spdlog::error("{}", QString("AUR operation failed: %1").arg(message).toStdString());
    }
    emit finished(success, message);
}

void AurPipelineBackend::finishCancelled()
{
    finish(false, tr("Operation cancelled by user"));
}

void AurPipelineBackend::fail(const QString& message, bool withOutput)
{
    if (m_cancelRequested)
    {
        finishCancelled();
        return;
    }
    QString text = message;
    const QString tail = m_outputTail.text();
    if (withOutput && !tail.isEmpty())
    {
        text += QStringLiteral("\n\n") + tr("Last output:") + '\n' + tail;
    }
    finish(false, text);
}

void AurPipelineBackend::cancel()
{
    if (!isRunning() || m_cancelRequested)
    {
        return;
    }
    m_cancelRequested = true;
    spdlog::warn("Cancelling the AUR operation");

    switch (m_state)
    {
    case State::UpgradingRepositories:
    case State::InstallingRepoDeps:
    case State::InstallingBuilt:
        // Without an id the authorization is still pending: cancelled in
        // onHelperStarted. pacman finishes a running commit first.
        if (!m_operationId.isEmpty())
        {
            m_cancelRequest = m_helper->cancel(m_operationId);
        }
        break;
    case State::Fetching:
    case State::Building:
        if (m_currentJob)
        {
            m_currentJob->cancel();  // emits cancelled(): finishCancelled()
        }
        else
        {
            finishCancelled();
        }
        break;
    case State::CheckingUpdates:
    case State::Resolving:
    case State::CheckingPendingUpdates:
    case State::ConfirmingUpgrade:
    case State::Reviewing:
        finishCancelled();
        break;
    case State::Idle:
        break;
    }
}

// ---------------------------------------------------------------------------
// Helper steps
// ---------------------------------------------------------------------------

void AurPipelineBackend::startHelper(quint64 request, HelperStep step)
{
    m_helperStep = step;
    m_request = request;
    m_cancelRequest = 0;
    m_operationId.clear();
}

void AurPipelineBackend::onHelperStarted(quint64 request, const QString& operationId)
{
    if (request == 0 || request != m_request || !m_operationId.isEmpty())
    {
        return;
    }
    m_operationId = operationId;
    if (m_cancelRequested)
    {
        // Cancel was pressed while the authorization dialog was open.
        m_cancelRequest = m_helper->cancel(operationId);
    }
}

void AurPipelineBackend::onHelperOutput(const QString& operationId, const QString& line)
{
    if (m_operationId.isEmpty() || operationId != m_operationId)
    {
        return;
    }
    m_outputTail.append(line + '\n');
    emit output(line + '\n');
}

void AurPipelineBackend::onHelperProgress(const QString& operationId, const OperationProgress& progress)
{
    if (m_operationId.isEmpty() || operationId != m_operationId)
    {
        return;
    }
    m_progress.helperProgress(progress);
    reportProgress();
}

void AurPipelineBackend::reportProgress()
{
    if (m_progress.state() == m_reportedProgress)
    {
        return;
    }
    m_reportedProgress = m_progress.state();
    emit progress(m_reportedProgress.text, m_reportedProgress.value);
}

void AurPipelineBackend::onHelperFinished(const QString& operationId, bool success, const QString& message)
{
    if (m_operationId.isEmpty() || operationId != m_operationId)
    {
        return;
    }
    m_operationId.clear();
    m_request = 0;

    if (m_cancelRequested)
    {
        finish(false, helperOperationMessage(success, true, message));
        return;
    }
    if (!success)
    {
        QString context;
        switch (m_helperStep)
        {
        case HelperStep::RepoUpgrade:
            context = tr("Upgrading the repository packages failed; no AUR package was built.");
            break;
        case HelperStep::RepoDeps:
            context = tr("Installing the dependencies from the repositories failed; nothing was built.");
            break;
        case HelperStep::InstallBuilt:
            context = tr("Installing the built package %1 failed.").arg(m_plan.aurBuilds.value(m_buildIndex).pkgbase);
            break;
        }
        finish(false, context + QStringLiteral("\n\n") + helperOperationMessage(false, false, message));
        return;
    }
    onHelperStepDone();
}

void AurPipelineBackend::onHelperRequestFailed(quint64 request, const QString& message)
{
    if (request != 0 && request == m_request)
    {
        // Refused (not authorized, busy, helper missing): nothing ran.
        m_request = 0;
        if (m_cancelRequested)
        {
            finishCancelled();
            return;
        }
        finish(false, message);
        return;
    }
    if (request != 0 && request == m_cancelRequest)
    {
        spdlog::warn("{}", QString("Cancelling failed: %1").arg(message).toStdString());
        m_cancelRequest = 0;
        m_cancelRequested = false;
        emit output(tr("\n>>> Could not cancel: %1 <<<\n").arg(message));
    }
}

void AurPipelineBackend::onHelperStepDone()
{
    if (m_services.refreshDatabases)
    {
        m_services.refreshDatabases();
    }

    switch (m_helperStep)
    {
    case HelperStep::RepoUpgrade:
        checkUpdates();
        break;
    case HelperStep::RepoDeps:
        startBuild(0);
        break;
    case HelperStep::InstallBuilt:
        if (m_buildIndex + 1 < m_plan.aurBuilds.size())
        {
            startBuild(m_buildIndex + 1);
            return;
        }
        if (m_upgrading)
        {
            finish(true, tr("The system is up to date. Updated from the AUR: %1").arg(m_targets.join(", ")));
        }
        else
        {
            finish(true, tr("%1 was built and installed.").arg(m_targets.join(", ")));
        }
        break;
    }
}

// ---------------------------------------------------------------------------
// Updates and resolving
// ---------------------------------------------------------------------------

void AurPipelineBackend::checkUpdates()
{
    setState(State::CheckingUpdates);
    say(tr(">> Checking the AUR for updates of installed AUR packages\n"));
    m_progress.checkingUpdates();
    reportProgress();
    if (!m_services.findAurUpdates)
    {
        finish(true, tr("The system is up to date."));
        return;
    }

    const quint64 generation = m_generation;
    QPointer<AurPipelineBackend> self(this);
    m_services.findAurUpdates(
        [self, generation](const QStringList& names, const QString& error)
        {
            if (!self || self->m_generation != generation || self->m_state != State::CheckingUpdates)
            {
                return;
            }
            if (!error.isEmpty())
            {
                self->finish(false,
                             tr("The repository packages were upgraded, but checking the AUR for updates failed: %1")
                                 .arg(error));
                return;
            }
            if (names.isEmpty())
            {
                self->finish(true, tr("The system is up to date. No AUR package has an update."));
                return;
            }
            self->m_targets = names;
            self->say(tr("AUR updates: %1\n").arg(names.join(", ")));
            self->startResolving();
        });
}

void AurPipelineBackend::startResolving()
{
    setState(State::Resolving);
    say(tr(">> Resolving the dependencies of %1\n").arg(m_targets.join(", ")));
    m_progress.resolving(m_targets);
    reportProgress();
    replan();
}

std::optional<SrcInfo> AurPipelineBackend::cachedSrcInfo(const QString& name)
{
    if (m_notInAur.contains(name))
    {
        return std::nullopt;
    }
    const QString base = m_pkgbaseByName.value(name);
    if (base.isEmpty())
    {
        if (!m_missingNames.contains(name))
        {
            m_missingNames.append(name);
        }
        return std::nullopt;
    }
    const auto it = m_fetched.constFind(base);
    if (it != m_fetched.constEnd())
    {
        return it->srcinfo;
    }
    if (!m_missingBases.contains(base))
    {
        m_missingBases.append(base);
    }
    return std::nullopt;
}

void AurPipelineBackend::replan()
{
    // Plan with what is known so far; every name or base the planner asked
    // for and we don't have yet is fetched, then we plan again. Each round
    // learns something new, so this ends.
    m_missingNames.clear();
    m_missingBases.clear();

    AurLookups lookups;
    lookups.isSatisfiedLocally = m_services.isSatisfiedLocally;
    lookups.findSyncSatisfier = m_services.findSyncSatisfier;
    lookups.fetchSrcInfo = [this](const QString& name) { return cachedSrcInfo(name); };
    m_plan = planAurBuild(m_targets, lookups, m_services.arch);

    if (!m_plan.error.isEmpty())
    {
        fail(tr("Cannot install %1: %2").arg(m_targets.join(", "), m_plan.error));
        return;
    }

    if (!m_missingNames.isEmpty())
    {
        const QStringList names = m_missingNames;
        spdlog::debug("Looking up in the AUR: {}", names.join(' ').toStdString());
        const quint64 generation = m_generation;
        QPointer<AurPipelineBackend> self(this);
        m_services.lookupPackageBases(
            names,
            [self, generation, names](const QHash<QString, QString>& bases, const QString& error)
            {
                if (!self || self->m_generation != generation || self->m_state != State::Resolving)
                {
                    return;
                }
                if (!error.isEmpty())
                {
                    self->fail(tr("Could not look up %1 in the AUR: %2").arg(names.join(", "), error));
                    return;
                }
                for (const auto& name : names)
                {
                    const QString base = bases.value(name);
                    if (base.isEmpty())
                    {
                        self->m_notInAur.insert(name);
                    }
                    else
                    {
                        self->m_pkgbaseByName.insert(name, base);
                    }
                }
                self->replan();
            });
        return;
    }

    if (!m_missingBases.isEmpty())
    {
        m_fetchQueue = m_missingBases;
        fetchNext();
        return;
    }

    onPlanComplete();
}

void AurPipelineBackend::fetchNext()
{
    if (m_fetchQueue.isEmpty())
    {
        setState(State::Resolving);
        m_progress.resolving(m_targets);
        reportProgress();
        replan();
        return;
    }

    const QString base = m_fetchQueue.takeFirst();
    setState(State::Fetching);
    say(tr(">> Fetching %1 from the AUR\n").arg(base));
    m_progress.fetching(base);
    reportProgress();

    auto* job = new AurBuildJob(base, m_services.buildJobConfig, this);
    m_currentJob = job;
    connect(job,
            &AurBuildJob::outputLine,
            this,
            [this](const QString& line)
            {
                m_outputTail.append(line + '\n');
                emit output(line + '\n');
                if (m_state == State::Building)
                {
                    m_progress.buildOutput(line);
                    reportProgress();
                }
            });
    connect(job,
            &AurBuildJob::reviewRequested,
            this,
            [this, job, base](const QString& pkgbuild, const QString& diff)
            {
                m_fetched.insert(base, FetchedBase { job, pkgbuild, diff, job->srcinfo() });
                m_currentJob = nullptr;
                // From the event loop, not from inside the job's signal.
                const quint64 generation = m_generation;
                QMetaObject::invokeMethod(
                    this,
                    [this, generation]()
                    {
                        if (m_generation == generation && m_state == State::Fetching)
                        {
                            fetchNext();
                        }
                    },
                    Qt::QueuedConnection);
            });
    connect(job, &AurBuildJob::finished, this, &AurPipelineBackend::onBuilt);
    connect(job,
            &AurBuildJob::failed,
            this,
            [this, base](const QString& message)
            {
                if (m_state == State::Building)
                {
                    fail(tr("Building %1 failed: %2").arg(base, message), true);
                }
                else
                {
                    fail(tr("Fetching %1 from the AUR failed: %2").arg(base, message), true);
                }
            });
    connect(job, &AurBuildJob::cancelled, this, &AurPipelineBackend::finishCancelled);
    job->start();
}

void AurPipelineBackend::onPlanComplete()
{
    if (!m_plan.unresolvable.isEmpty())
    {
        QStringList targets;
        QStringList dependencies;
        for (const auto& name : std::as_const(m_plan.unresolvable))
        {
            (m_targets.contains(name) ? targets : dependencies).append(name);
        }
        QStringList problems;
        if (!targets.isEmpty())
        {
            problems << tr("%1 was not found in the AUR.").arg(targets.join(", "));
        }
        if (!dependencies.isEmpty())
        {
            problems << tr("Can't resolve %1: no installed package, repository package or AUR package of that "
                           "name provides it. (AUR packages are looked up by exact name; install a package that "
                           "provides it first.)")
                            .arg(dependencies.join(", "));
        }
        fail(tr("Cannot install %1.").arg(m_targets.join(", ")) + '\n' + problems.join('\n'));
        return;
    }
    if (m_plan.aurBuilds.isEmpty())
    {
        fail(tr("Nothing to build for %1.").arg(m_targets.join(", ")));
        return;
    }

    m_planSummary = describeAurPlan(m_plan);
    say(m_planSummary);
    QStringList bases;
    for (const auto& step : std::as_const(m_plan.aurBuilds))
    {
        bases.append(step.pkgbase);
    }
    m_progress.planned(!m_plan.repoPackages.isEmpty(), bases);
    checkPendingUpdates();
}

void AurPipelineBackend::checkPendingUpdates()
{
    // Nothing from the repositories, or Update All (pacman -Syu has just
    // run): planAurDependencies would not ask, so skip the scan.
    if (m_plan.repoPackages.isEmpty() || m_upgrading || !m_services.findPendingUpdates)
    {
        startReview(0);
        return;
    }
    setState(State::CheckingPendingUpdates);
    const quint64 generation = m_generation;
    QPointer<AurPipelineBackend> self(this);
    m_services.findPendingUpdates(
        [self, generation](const QVector<UpdateInfo>& pending)
        {
            if (!self || self->m_generation != generation || self->m_state != State::CheckingPendingUpdates)
            {
                return;
            }
            self->onPendingUpdates(pending);
        });
}

void AurPipelineBackend::onPendingUpdates(const QVector<UpdateInfo>& pending)
{
    const auto plan = PartialUpgrade::planAurDependencies(m_plan.repoPackages, pending, m_upgrading);
    if (!plan.upgradeFirst)
    {
        startReview(0);
        return;
    }

    setState(State::ConfirmingUpgrade);
    AurUpgradeConfirmation confirmation;
    confirmation.id = m_nextConfirmationId++;
    confirmation.targets = m_targets;
    confirmation.repoPackages = m_plan.repoPackages;
    confirmation.plan = plan;
    m_confirmationId = confirmation.id;
    say(tr(">> Updates are pending: installing %1 from the repositories requires updating the system first. "
           "Waiting for your answer\n")
            .arg(m_plan.repoPackages.join(", ")));
    emit upgradeConfirmationRequested(confirmation);
}

void AurPipelineBackend::acceptUpgrade(quint64 confirmationId)
{
    if (m_state != State::ConfirmingUpgrade || confirmationId == 0 || confirmationId != m_confirmationId)
    {
        return;
    }
    m_confirmationId = 0;
    m_upgradeForDeps = true;
    const QString note = tr("The system is updated first, in the same step as these dependencies (pacman -Syu).\n");
    m_planSummary += note;
    say(note);
    startReview(0);
}

void AurPipelineBackend::rejectUpgrade(quint64 confirmationId)
{
    if (m_state != State::ConfirmingUpgrade || confirmationId == 0 || confirmationId != m_confirmationId)
    {
        return;
    }
    m_confirmationId = 0;
    finish(false,
           tr("Cancelled: installing %1 needs packages from the repositories, which requires updating the system "
              "first. Nothing was built or installed.")
               .arg(m_targets.join(", ")));
}

// ---------------------------------------------------------------------------
// Review, dependencies, build, install
// ---------------------------------------------------------------------------

void AurPipelineBackend::startReview(int index)
{
    setState(State::Reviewing);
    m_reviewIndex = index;
    const AurBuildStep& step = m_plan.aurBuilds.at(index);
    const FetchedBase fetched = m_fetched.value(step.pkgbase);

    AurReview review;
    review.id = m_nextReviewId++;
    review.pkgbase = step.pkgbase;
    review.packageNames = step.packageNames;
    review.version = step.srcinfo.fullVersion();
    review.asDependency = step.asDependency;
    review.pkgbuild = fetched.pkgbuild;
    review.diff = fetched.diff;
    review.step = index + 1;
    review.stepCount = static_cast<int>(m_plan.aurBuilds.size());
    if (index == 0)
    {
        review.planSummary = m_planSummary;
    }
    m_reviewId = review.id;

    say(tr(">> Waiting for you to review the PKGBUILD of %1 (%2 of %3)\n")
            .arg(step.pkgbase)
            .arg(review.step)
            .arg(review.stepCount));
    m_progress.reviewing(index);
    reportProgress();
    emit reviewRequested(review);
}

void AurPipelineBackend::acceptReview(quint64 reviewId)
{
    if (m_state != State::Reviewing || reviewId == 0 || reviewId != m_reviewId)
    {
        return;
    }
    m_reviewId = 0;
    say(tr("PKGBUILD of %1 approved\n").arg(m_plan.aurBuilds.at(m_reviewIndex).pkgbase));
    if (m_reviewIndex + 1 < m_plan.aurBuilds.size())
    {
        startReview(m_reviewIndex + 1);
        return;
    }
    installRepoDeps();
}

void AurPipelineBackend::rejectReview(quint64 reviewId)
{
    if (m_state != State::Reviewing || reviewId == 0 || reviewId != m_reviewId)
    {
        return;
    }
    const QString base = m_plan.aurBuilds.at(m_reviewIndex).pkgbase;
    m_reviewId = 0;
    finish(false, tr("Cancelled: the PKGBUILD of %1 was not approved. Nothing was built or installed.").arg(base));
}

void AurPipelineBackend::installRepoDeps()
{
    if (m_plan.repoPackages.isEmpty())
    {
        startBuild(0);
        return;
    }
    setState(State::InstallingRepoDeps);
    m_progress.installingRepoDependencies();
    if (m_upgradeForDeps)
    {
        // Updates are pending: pacman -S from the newer databases alone would
        // be a partial upgrade.
        say(tr(">> Updating the system and installing dependencies from the repositories: %1 (pacman -Syu, "
               "explorer-helper)\n")
                .arg(m_plan.repoPackages.join(", ")));
        reportProgress();
        startHelper(m_helper->upgradeAndInstallDeps(m_plan.repoPackages), HelperStep::RepoDeps);
        return;
    }
    say(tr(">> Installing dependencies from the repositories: %1 (explorer-helper)\n")
            .arg(m_plan.repoPackages.join(", ")));
    reportProgress();
    startHelper(m_helper->install(m_plan.repoPackages, true), HelperStep::RepoDeps);
}

void AurPipelineBackend::startBuild(int index)
{
    m_buildIndex = index;
    const AurBuildStep& step = m_plan.aurBuilds.at(index);

    // makepkg without -s needs every dependency installed: check again now
    // that the earlier steps have run.
    QStringList missing;
    const QStringList dependencies = step.srcinfo.buildDependencies(m_services.arch);
    for (const auto& dependency : dependencies)
    {
        if (step.srcinfo.packageSatisfying(dependency))
        {
            continue;
        }
        if (!m_services.isSatisfiedLocally || !m_services.isSatisfiedLocally(dependency))
        {
            missing.append(dependency);
        }
    }
    if (!missing.isEmpty())
    {
        fail(tr("Cannot build %1: still not installed: %2").arg(step.pkgbase, missing.join(", ")));
        return;
    }

    AurBuildJob* job = m_fetched.value(step.pkgbase).job;
    if (!job)
    {
        fail(tr("Internal error: %1 was not fetched.").arg(step.pkgbase));
        return;
    }
    setState(State::Building);
    m_currentJob = job;
    m_outputTail.clear();
    say(tr(">> Building %1 %2 with makepkg as your user (%3 of %4)\n")
            .arg(step.pkgbase, step.srcinfo.fullVersion())
            .arg(index + 1)
            .arg(m_plan.aurBuilds.size()));
    m_progress.building(index);
    reportProgress();
    job->continueBuild();
}

void AurPipelineBackend::onBuilt(const QStringList& files)
{
    if (m_state != State::Building)
    {
        return;
    }
    m_currentJob = nullptr;
    const AurBuildStep& step = m_plan.aurBuilds.at(m_buildIndex);
    const QStringList selected = selectPackageFiles(files, step.packageNames);
    if (selected.size() != step.packageNames.size())
    {
        fail(tr("makepkg finished, but not every package of %1 was built (wanted %2, got %3).")
                 .arg(step.pkgbase, step.packageNames.join(", "), files.join(", ")));
        return;
    }

    QList<QDBusUnixFileDescriptor> descriptors;
    for (const auto& path : selected)
    {
        const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
        {
            fail(tr("Cannot open the built package %1").arg(path));
            return;
        }
        descriptors.append(QDBusUnixFileDescriptor(fd));  // keeps its own duplicate
        ::close(fd);
    }

    setState(State::InstallingBuilt);
    QStringList fileNames;
    for (const auto& path : selected)
    {
        fileNames.append(QFileInfo(path).fileName());
    }
    say(tr(">> Installing %1%2 (explorer-helper)\n")
            .arg(fileNames.join(", "), step.asDependency ? tr(" as a dependency") : QString()));
    m_progress.installingBuilt(m_buildIndex);
    reportProgress();
    startHelper(m_helper->installBuilt(descriptors, step.asDependency), HelperStep::InstallBuilt);
}
