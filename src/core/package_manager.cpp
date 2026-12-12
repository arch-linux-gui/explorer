#include "package_manager.h"

#include "../utils/logging.h"
#include "aur_backend.h"
#include "operation_outcome.h"

#include <QMetaMethod>

PackageManager& PackageManager::instance()
{
    static PackageManager instance;
    return instance;
}

PackageManager::PackageManager()
    : QObject(nullptr)
    , m_helper(new HelperClient(this))
{
    connect(m_helper, &HelperClient::operationStarted, this, &PackageManager::onHelperOperationStarted);
    connect(m_helper, &HelperClient::operationOutput, this, &PackageManager::onHelperOutput);
    connect(m_helper, &HelperClient::operationProgress, this, &PackageManager::onHelperProgress);
    connect(m_helper, &HelperClient::operationFinished, this, &PackageManager::onHelperFinished);
    connect(m_helper, &HelperClient::requestFailed, this, &PackageManager::onHelperRequestFailed);
}

void PackageManager::setAurBackend(AurBackend* backend)
{
    if (isOperationRunning())
    {
        spdlog::warn("Not replacing the AUR backend while an operation is running");
        return;
    }
    if (m_aurBackend == backend)
    {
        return;
    }
    if (m_aurBackend)
    {
        m_aurBackend->disconnect(this);
        m_aurBackend->deleteLater();
    }
    m_aurBackend = backend;
    if (!m_aurBackend)
    {
        return;
    }
    m_aurBackend->setParent(this);
    connect(m_aurBackend, &AurBackend::output, this, &PackageManager::onAurOutput);
    connect(m_aurBackend,
            &AurBackend::progress,
            this,
            [this](const QString& text, int percent)
            {
                if (m_running == Running::Aur)
                {
                    emit operationStatus(text, percent);
                }
            });
    connect(m_aurBackend, &AurBackend::finished, this, &PackageManager::onAurFinished);
    connect(m_aurBackend, &AurBackend::failedToStart, this, &PackageManager::onAurFailedToStart);
}

bool PackageManager::isAurRepository(const QString& repository)
{
    return repository.compare(QLatin1String("aur"), Qt::CaseInsensitive) == 0;
}

bool PackageManager::checkCanStart(const QString& packageName)
{
    if (!packageName.isEmpty() && !PackageCommands::isValidPackageName(packageName))
    {
        spdlog::error("{}", QString("Refusing invalid package name: %1").arg(packageName).toStdString());
        emit operationError(tr("Invalid package name: %1").arg(packageName));
        return false;
    }
    if (isOperationRunning())
    {
        spdlog::warn("Another operation is already running");
        emit operationError(tr("Another operation is already in progress"));
        return false;
    }
    return true;
}

void PackageManager::installPackage(const QString& packageName, const QString& repository)
{
    if (!checkCanStart(packageName))
    {
        return;
    }
    if (isAurRepository(repository) && !m_aurBackend)
    {
        emit operationError(
            tr("%1 is an AUR package, and building AUR packages is not available here.").arg(packageName));
        return;
    }

    spdlog::info("{}",
                 QString("Installing package: %1 from %2")
                     .arg(packageName, repository.isEmpty() ? "default" : repository)
                     .toStdString());
    if (isAurRepository(repository))
    {
        startAurOperation(packageName, tr("Installing %1...").arg(packageName));
        return;
    }
    emit operationStarted(tr("Installing %1...").arg(packageName));
    // Official repositories and chaotic-aur: pacman through the helper.
    startHelperOperation(m_helper->install({ packageName }),
                         QStringLiteral("pacman -S --noconfirm --needed -- ") + packageName);
}

void PackageManager::uninstallPackage(const QString& packageName,
                                      const QString& repository,
                                      PackageCommands::RemoveMode mode)
{
    if (!checkCanStart(packageName))
    {
        return;
    }

    const bool force = mode == PackageCommands::RemoveMode::Force;
    spdlog::info("{}",
                 QString("Uninstalling package: %1 from %2%3")
                     .arg(packageName,
                          repository.isEmpty() ? "default" : repository,
                          force ? " (force, skipping dependency checks)" : "")
                     .toStdString());
    emit operationStarted(tr("Uninstalling %1...").arg(packageName));

    // Always pacman through the helper: AUR packages are in the local DB too.
    startHelperOperation(m_helper->remove({ packageName }, force),
                         QStringLiteral("pacman %1 --noconfirm -- %2").arg(force ? "-Rdd" : "-Rs", packageName));
}

void PackageManager::updatePackage(const QString& packageName, const QString& repository)
{
    if (!checkCanStart(packageName))
    {
        return;
    }
    if (isAurRepository(repository) && !m_aurBackend)
    {
        emit operationError(
            tr("%1 is an AUR package, and building AUR packages is not available here.").arg(packageName));
        return;
    }

    spdlog::info("{}",
                 QString("Updating package: %1 from %2")
                     .arg(packageName, repository.isEmpty() ? "default" : repository)
                     .toStdString());
    // An AUR package is rebuilt at its newer version.
    if (isAurRepository(repository))
    {
        startAurOperation(packageName, tr("Updating %1...").arg(packageName));
        return;
    }
    // A repository package only with the rest of the system: pacman -S of
    // it alone against newer databases would be a partial upgrade.
    emit operationStarted(tr("Updating %1 with the rest of the system...").arg(packageName));
    startHelperOperation(m_helper->upgrade(), QStringLiteral("pacman -Syu --noconfirm"));
}

void PackageManager::updateAllPackages(UpgradeScope scope)
{
    if (!checkCanStart(QString()))
    {
        return;
    }

    const bool includeAur = scope == UpgradeScope::IncludingAur && m_aurBackend;
    spdlog::info("Updating all packages{}", includeAur ? " (including AUR)" : "");
    if (includeAur)
    {
        m_running = Running::Aur;
        m_cancelRequested = false;
        emit operationStarted(tr("Updating all packages..."));
        m_aurBackend->upgradeAll();
        return;
    }
    emit operationStarted(tr("Upgrading the system..."));
    startHelperOperation(m_helper->upgrade(), QStringLiteral("pacman -Syu --noconfirm"));
}

void PackageManager::refreshKeyring()
{
    if (!checkCanStart(QString()))
    {
        return;
    }
    spdlog::info("Refreshing archlinux-keyring, then upgrading the system");
    emit operationStarted(tr("Updating the signing keys and the system..."));
    startHelperOperation(m_helper->refreshKeyring(),
                         QStringLiteral("pacman -Sy --needed --noconfirm archlinux-keyring && pacman -Su --noconfirm"));
}

bool PackageManager::requestKeyringSetup()
{
    if (!isSignalConnected(QMetaMethod::fromSignal(&PackageManager::keyringSetupRequested)))
    {
        return false;
    }
    emit keyringSetupRequested();
    return true;
}

void PackageManager::upgradeAndInstall(const QString& packageName)
{
    if (packageName.isEmpty())
    {
        emit operationError(tr("No package to install"));
        return;
    }
    if (!checkCanStart(packageName))
    {
        return;
    }

    spdlog::info("{}", QString("Upgrading the system and installing %1").arg(packageName).toStdString());
    emit operationStarted(tr("Updating the system and installing %1...").arg(packageName));
    startHelperOperation(m_helper->upgradeAndInstall({ packageName }),
                         QStringLiteral("pacman -Syu --noconfirm --needed -- ") + packageName);
}

void PackageManager::installRepoPackages(const QStringList& names,
                                         bool upgradeSystem,
                                         const QStringList& conflictRemovals)
{
    if (names.isEmpty())
    {
        emit operationError(tr("No package to install"));
        return;
    }
    for (const QString& name : names)
    {
        if (!checkCanStart(name))
        {
            return;
        }
    }

    const QString list = names.join(QLatin1Char(' '));
    const QString shown = names.join(QStringLiteral(", "));
    spdlog::info("{}",
                 QString("Installing %1%2%3")
                     .arg(list,
                          upgradeSystem ? QStringLiteral(" with a system upgrade") : QString(),
                          conflictRemovals.isEmpty()
                              ? QString()
                              : QStringLiteral(", removing %1").arg(conflictRemovals.join(QLatin1Char(' '))))
                     .toStdString());
    emit operationStarted(upgradeSystem ? tr("Updating the system and installing %1...").arg(shown)
                                        : tr("Installing %1...").arg(shown));
    if (!conflictRemovals.isEmpty())
    {
        startHelperOperation(m_helper->installRemovingConflicts(names, conflictRemovals, upgradeSystem),
                             QStringLiteral("%1pacman %2 --noconfirm --needed --ask=4 -- %3 (removes %4)")
                                 .arg(upgradeSystem ? QStringLiteral("pacman -Sy --noconfirm && ") : QString(),
                                      upgradeSystem ? QStringLiteral("-Su") : QStringLiteral("-S"),
                                      list,
                                      conflictRemovals.join(QStringLiteral(", "))));
        return;
    }
    if (upgradeSystem)
    {
        startHelperOperation(m_helper->upgradeAndInstall(names),
                             QStringLiteral("pacman -Syu --noconfirm --needed -- ") + list);
        return;
    }
    startHelperOperation(m_helper->install(names), QStringLiteral("pacman -S --noconfirm --needed -- ") + list);
}

void PackageManager::startHelperOperation(HelperClient::RequestId request, const QString& description)
{
    m_running = Running::HelperRequest;
    m_request = request;
    m_cancelRequest = 0;
    m_operationId.clear();
    m_cancelRequested = false;
    m_outputTail.clear();
    spdlog::debug("{}", QString("explorer-helper: %1").arg(description).toStdString());
    emit operationOutput(tr(">> Executing: %1 (explorer-helper)\n").arg(description));
}

void PackageManager::startAurOperation(const QString& packageName, const QString& startedMessage)
{
    m_running = Running::Aur;
    m_cancelRequested = false;
    emit operationStarted(startedMessage);
    m_aurBackend->install(packageName);
}

void PackageManager::finishOperation()
{
    m_running = Running::Nothing;
    m_request = 0;
    m_cancelRequest = 0;
    m_operationId.clear();
    m_cancelRequested = false;
}

void PackageManager::onHelperOperationStarted(HelperClient::RequestId request, const QString& operationId)
{
    if (m_running != Running::HelperRequest || request != m_request)
    {
        return;
    }
    m_running = Running::HelperOperation;
    m_operationId = operationId;
    spdlog::info("{}", QString("explorer-helper started operation %1").arg(operationId).toStdString());
    if (m_cancelRequested)
    {
        // Cancel was pressed while the authorization dialog was open.
        m_cancelRequest = m_helper->cancel(operationId);
    }
}

void PackageManager::onHelperOutput(const QString& operationId, const QString& line)
{
    if (m_running != Running::HelperOperation || operationId != m_operationId)
    {
        return;
    }
    m_outputTail.append(line + QLatin1Char('\n'));
    spdlog::debug("{}", QString("Helper output: %1").arg(line).toStdString());
    emit operationOutput(line + QLatin1Char('\n'));
}

void PackageManager::onHelperProgress(const QString& operationId, const OperationProgress& progress)
{
    if (m_running != Running::HelperOperation || operationId != m_operationId)
    {
        return;
    }
    emit operationProgress(progress);
}

void PackageManager::onHelperFinished(const QString& operationId, bool success, const QString& message)
{
    if (m_running != Running::HelperOperation || operationId != m_operationId)
    {
        return;
    }
    const QString text = helperOperationMessage(success, m_cancelRequested, message);
    finishOperation();
    if (success)
    {
        spdlog::info("Operation completed successfully");
    }
    else
    {
        spdlog::error("{}", QString("Operation failed: %1").arg(message).toStdString());
    }
    emit operationCompleted(success, text);
}

void PackageManager::onHelperRequestFailed(HelperClient::RequestId request,
                                           HelperClient::RequestError /*error*/,
                                           const QString& message)
{
    if (m_running == Running::HelperRequest && request == m_request)
    {
        spdlog::error("{}", QString("explorer-helper refused the operation: %1").arg(message).toStdString());
        finishOperation();
        emit operationError(message);
        return;
    }
    if (m_cancelRequest != 0 && request == m_cancelRequest)
    {
        // e.g. authorization dismissed: allow another try.
        spdlog::warn("{}", QString("Cancelling failed: %1").arg(message).toStdString());
        m_cancelRequest = 0;
        m_cancelRequested = false;
        emit operationOutput(tr("\n>>> Could not cancel: %1 <<<\n").arg(message));
    }
}

void PackageManager::onAurOutput(const QString& text)
{
    if (m_running == Running::Aur)
    {
        emit operationOutput(text);
    }
}

void PackageManager::onAurFinished(bool success, const QString& message)
{
    if (m_running != Running::Aur)
    {
        return;
    }
    finishOperation();
    if (success)
    {
        spdlog::info("Operation completed successfully");
    }
    emit operationCompleted(success, message);
}

void PackageManager::onAurFailedToStart(const QString& error)
{
    if (m_running != Running::Aur)
    {
        return;
    }
    finishOperation();
    emit operationError(error);
}

void PackageManager::cancelRunningOperation()
{
    if (m_running == Running::Nothing)
    {
        spdlog::warn("No operation is currently running");
        return;
    }
    if (m_cancelRequested)
    {
        spdlog::info("Cancellation already requested");
        return;
    }

    m_cancelRequested = true;
    emit operationOutput(tr("\n>>> Cancelling operation... <<<\n"));

    // Only ever our own operation, never pkill by name: that would hit a
    // pacman the user runs in a terminal. operationCompleted follows once the
    // operation actually ends; pacman finishes a running commit first.
    switch (m_running)
    {
    case Running::Aur:
        m_aurBackend->cancel();
        break;
    case Running::HelperOperation:
        spdlog::warn("{}", QString("Asking explorer-helper to cancel %1").arg(m_operationId).toStdString());
        m_cancelRequest = m_helper->cancel(m_operationId);
        break;
    case Running::HelperRequest:
        // No id yet (authorization pending): cancelled as soon as it starts.
        break;
    case Running::Nothing:
        break;
    }
}

bool PackageManager::isOperationRunning() const
{
    return m_running != Running::Nothing;
}
