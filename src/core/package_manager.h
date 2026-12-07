#ifndef PACKAGE_MANAGER_H
#define PACKAGE_MANAGER_H

#include "output_tail.h"
#include "package_commands.h"
#include <QObject>
#include <QProcess>
#include <QString>
#include <memory>
#include <mutex>

/**
 * @brief Singleton class for managing package operations (install, uninstall, update).
 *
 * Memory Management:
 * - m_process: Owned by std::unique_ptr for RAII-style cleanup and clear ownership
 * - Thread-safe via m_mutex for operation serialization
 */
class PackageManager : public QObject
{
    Q_OBJECT

public:
    enum class Helper
    {
        Pacman,
        Yay,
        Paru
    };

    enum class UpgradeScope
    {
        // yay -Syu when yay is available, otherwise pacman -Syu.
        IncludingAur,
        // pacman -Syu only: brings the sync DBs and all repo packages up to
        // date, e.g. before installing a single package.
        RepositoriesOnly,
    };

    static PackageManager& instance();

    ~PackageManager() override;

    // Disable copy and move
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
    void updatePackage(const QString& packageName, const QString& repository = QString());
    void updateAllPackages(UpgradeScope scope = UpgradeScope::IncludingAur);
    void cancelRunningOperation();
    bool isOperationRunning() const;

    Helper getHelper() const { return m_helper; }
    QString getHelperName() const;

signals:
    void operationStarted(const QString& message);
    void operationOutput(const QString& output);
    void operationCompleted(bool success, const QString& message);
    void operationError(const QString& error);

private:
    PackageManager();

    void detectHelper();
    [[nodiscard]] bool isAurViaHelper(const QString& repository) const;
    void rejectInvalidName(const QString& packageName);
    void executeCommand(const QString& command, const QStringList& args);

    Helper m_helper = Helper::Pacman;
    std::unique_ptr<QProcess> m_process;
    mutable std::mutex m_mutex;
    // Last lines of merged stdout/stderr, shown when an operation fails.
    OutputTail m_outputTail;
    // Set by cancelRunningOperation(); selects the "cancelled" message when
    // the process finishes. operationCompleted is emitted only from
    // onProcessFinished().
    bool m_cancelRequested = false;
    // pkexec's own exit codes (126/127) mean authorization failed.
    bool m_runningUnderPkexec = false;

private slots:
    void onProcessFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onProcessError(QProcess::ProcessError error);
    void onProcessOutput();
};

#endif  // PACKAGE_MANAGER_H
