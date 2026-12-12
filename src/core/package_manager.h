#ifndef PACKAGE_MANAGER_H
#define PACKAGE_MANAGER_H

#include "helper_client.h"
#include "output_tail.h"
#include "package_commands.h"

#include <QObject>
#include <QString>

class AurBackend;

/**
 * @brief Singleton that runs package operations (install, uninstall, update).
 *
 * Repository packages are installed, removed and upgraded by explorer-helper
 * through HelperClient; the helper asks polkit and runs pacman as root.
 * AUR packages go to an AurBackend: the GUI installs an AurPipelineBackend
 * (built in-app, reviewed by the user) with setAurBackend() at startup;
 * without one, AUR operations are refused. One operation at a time.
 *
 * Every started operation reports operationStarted(), then
 * operationOutput() chunks (one line each for helper operations) and, for
 * helper operations, operationProgress() reports (AUR operations:
 * operationStatus(), the status text and overall percent, -1 while
 * unknown), then
 * exactly one of operationCompleted() (it ran; success or not) or
 * operationError() (it was refused or could not start; nothing changed).
 *
 * Lives on the GUI thread; call it from there only.
 */
class PackageManager : public QObject
{
    Q_OBJECT

public:
    enum class UpgradeScope
    {
        // Repositories and AUR packages when an AUR backend is available,
        // otherwise repositories only.
        IncludingAur,
        // pacman -Syu only: brings the sync DBs and all repo packages up to
        // date, e.g. before installing a single package.
        RepositoriesOnly,
    };

    static PackageManager& instance();

    ~PackageManager() override = default;

    PackageManager(const PackageManager&) = delete;
    PackageManager& operator=(const PackageManager&) = delete;
    PackageManager(PackageManager&&) = delete;
    PackageManager& operator=(PackageManager&&) = delete;

    void installPackage(const QString& packageName, const QString& repository = QString());
    // RemoveMode::Force skips dependency checks (pacman -Rdd); the GUI offers
    // it only as a separately confirmed action.
    void uninstallPackage(const QString& packageName,
                          const QString& repository = QString(),
                          PackageCommands::RemoveMode mode = PackageCommands::RemoveMode::Normal);
    // An AUR package: rebuilt by the AUR backend. A repository package: the
    // whole system is upgraded (pacman -Syu), never the package on its own.
    void updatePackage(const QString& packageName, const QString& repository = QString());
    void updateAllPackages(UpgradeScope scope = UpgradeScope::IncludingAur);
    // Updates archlinux-keyring, then the whole system (repositories only),
    // in one helper operation: the fix for signature errors. The GUI asks
    // the user first.
    void refreshKeyring();
    // Asks whoever offers the keyring setup (pacman-key --init/--populate)
    // to run it: emits keyringSetupRequested(). False if nothing is
    // connected to that signal, so the caller can explain the manual way.
    [[nodiscard]] bool requestKeyringSetup();
    // Installs a repository package while updates are pending: pacman -Syu
    // --needed -- packageName, one transaction, so it is not a partial
    // upgrade (see PartialUpgrade::planRepoInstall).
    void upgradeAndInstall(const QString& packageName);
    // Installs repository packages as the user confirmed them in the
    // transaction preview (InstallPreviewRequest with needed and
    // removeConflicts): pacman -S --needed -- names; with upgradeSystem
    // (updates are pending) pacman -Syu --needed -- names, one transaction;
    // with conflictRemovals, the helper's InstallRemovingConflicts, which
    // removes exactly those installed packages in the same transaction.
    void installRepoPackages(const QStringList& names, bool upgradeSystem, const QStringList& conflictRemovals);
    void cancelRunningOperation();
    [[nodiscard]] bool isOperationRunning() const;
    // True while the running operation is the AUR backend's (a build can
    // take long; the GUI offers Cancel for it). Already true when
    // operationStarted() is emitted.
    [[nodiscard]] bool isAurOperationRunning() const { return m_running == Running::Aur; }

    // The backend for AUR installs and upgrades, or nullptr if there is none.
    [[nodiscard]] AurBackend* aurBackend() const { return m_aurBackend; }
    // Replaces the AUR backend (PackageManager takes Qt ownership; nullptr
    // disables AUR operations). Not while an operation is running.
    void setAurBackend(AurBackend* backend);

signals:
    void operationStarted(const QString& message);
    void operationOutput(const QString& output);
    void operationProgress(const OperationProgress& progress);
    void operationStatus(const QString& text, int percent);
    void operationCompleted(bool success, const QString& message);
    void operationError(const QString& error);
    // From requestKeyringSetup(), e.g. the "Set up keys" button of a failed
    // operation's explanation; the launch checks' keyring setup handles it.
    void keyringSetupRequested();

private:
    enum class Running
    {
        Nothing,
        // Waiting for the helper to accept the request (polkit dialog).
        HelperRequest,
        HelperOperation,
        Aur,
    };

    PackageManager();

    [[nodiscard]] static bool isAurRepository(const QString& repository);
    // Emits operationError and returns false if packageName (unless empty) is
    // invalid or another operation is running.
    [[nodiscard]] bool checkCanStart(const QString& packageName);
    void startHelperOperation(HelperClient::RequestId request, const QString& description);
    // Emits operationStarted(startedMessage) once the operation counts as running.
    void startAurOperation(const QString& packageName, const QString& startedMessage);
    void finishOperation();

    void onHelperOperationStarted(HelperClient::RequestId request, const QString& operationId);
    void onHelperOutput(const QString& operationId, const QString& line);
    void onHelperProgress(const QString& operationId, const OperationProgress& progress);
    void onHelperFinished(const QString& operationId, bool success, const QString& message);
    void
    onHelperRequestFailed(HelperClient::RequestId request, HelperClient::RequestError error, const QString& message);
    void onAurOutput(const QString& text);
    void onAurFinished(bool success, const QString& message);
    void onAurFailedToStart(const QString& error);

    HelperClient* m_helper;
    AurBackend* m_aurBackend = nullptr;

    Running m_running = Running::Nothing;
    HelperClient::RequestId m_request = 0;
    HelperClient::RequestId m_cancelRequest = 0;
    QString m_operationId;
    // Set by cancelRunningOperation(); selects the "cancelled" message.
    bool m_cancelRequested = false;
    // Last output lines, for the logs.
    OutputTail m_outputTail;
};

#endif  // PACKAGE_MANAGER_H
