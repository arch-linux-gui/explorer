#ifndef SETTINGS_WIDGET_H
#define SETTINGS_WIDGET_H

#include "../core/helper_client.h"

#include <QCheckBox>
#include <QGroupBox>
#include <QLabel>
#include <QList>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include <functional>

/**
 * @brief Widget for application and repository settings.
 * 
 * The optional repositories are multilib, ALG's own [alg-repo] and
 * [alg-settings] (the live ISO ships only core and extra, so installed
 * systems get them only from here) and chaotic-aur. Enabling chaotic-aur
 * (checkbox or setup button) makes explorer-helper follow Chaotic-AUR's own
 * setup: receive and locally sign its key, install chaotic-keyring and
 * chaotic-mirrorlist from Chaotic-AUR, then enable the section.
 *
 * Repository changes, removing the Chaotic-AUR packages and the stale-lock
 * removal go through explorer-helper (its own HelperClient), asynchronously;
 * the system upgrade goes through PackageManager. pacman.conf is only read
 * here, to show the current state. After a repository change the page asks
 * StateReloader to reopen the databases, so the other pages follow.
 *
 * Memory Management:
 * - All Qt widget members use Qt parent-child ownership (raw pointers are non-owning)
 */
class SettingsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsWidget(QWidget* parent = nullptr);
    ~SettingsWidget() override = default;

    bool isMultilibEnabled() const;
    bool isChaoticAurEnabled() const;
    // Shows the repositories as /etc/pacman.conf has them now (changed
    // outside explorer, say), unless the user has unapplied changes or one
    // is being applied; emits the *StatusChanged signals for what changed.
    void syncWithPacmanConf();

signals:
    void multilibStatusChanged(bool enabled);
    void chaoticAurStatusChanged(bool enabled);

private:
    void setupUi();
    void loadCurrentSettings();
    void createRepositorySettings();
    void createChaoticAurSettings();
    void createMaintenanceSettings();
    // An optional repository shown as a checkbox. `enabled` is its state in
    // pacman.conf when last read; the checkbox holds what the user wants.
    struct RepositoryOption
    {
        QString name;
        QString label;  // user-facing, for the confirmation
        QCheckBox* checkbox = nullptr;
        bool enabled = false;
    };
    QCheckBox* addRepositoryOption(QVBoxLayout* layout,
                                   const QString& name,
                                   const QString& label,
                                   const QString& text,
                                   const QString& toolTip);
    [[nodiscard]] const RepositoryOption* repositoryOption(const QString& name) const;
    [[nodiscard]] bool hasRepositoryChanges() const;
    [[nodiscard]] static bool isRepositoryEnabledInPacmanConf(const QString& name);
    void applySettings();
    void startSystemUpgrade();
    void offerSystemUpgrade();
    void setStatus(const QString& text, const char* cssClass);

    // One helper call that starts an operation.
    using HelperStep = std::function<HelperClient::RequestId()>;
    // Result of the last step run; message is user-facing.
    using HelperDone = std::function<void(bool success, const QString& message)>;
    // Runs the steps one after another through explorer-helper, stopping at
    // the first failure, then calls done. One sequence at a time.
    void runHelperSteps(const QList<HelperStep>& steps, HelperDone done);
    void runNextHelperStep();
    void finishHelperSteps(bool success, const QString& message);
    [[nodiscard]] bool isHelperBusy() const { return static_cast<bool>(m_helperDone) || m_lockRequest != 0; }
    void updateHelperButtons();
    // Re-reads pacman.conf after a change and notifies about what changed.
    void reloadRepositoryState();
    // After helper steps: reloadRepositoryState(), then a StateReloader
    // reload, so the other pages see the new repositories.
    void afterHelperChange();
    void onRepositoryChangeDone(bool success, const QString& message);

    void onHelperOperationStarted(HelperClient::RequestId request, const QString& operationId);
    void onHelperOperationOutput(const QString& operationId, const QString& line);
    void onHelperOperationFinished(const QString& operationId, bool success, const QString& message);
    void
    onHelperRequestFailed(HelperClient::RequestId request, HelperClient::RequestError error, const QString& message);
    void onStaleLockChecked(HelperClient::RequestId request, bool removed);

    // Repository settings (Qt parent-child managed, non-owning pointers)
    QGroupBox* m_repositoryGroup = nullptr;
    QCheckBox* m_coreRepoCheckbox = nullptr;
    QCheckBox* m_extraRepoCheckbox = nullptr;
    QCheckBox* m_multilibRepoCheckbox = nullptr;
    QCheckBox* m_algRepoCheckbox = nullptr;
    QCheckBox* m_algSettingsCheckbox = nullptr;
    QCheckBox* m_chaoticAurCheckbox = nullptr;
    // In display and apply order.
    QList<RepositoryOption> m_repositoryOptions;

    // Chaotic-AUR setup (Qt parent-child managed)
    QGroupBox* m_chaoticAurGroup = nullptr;
    QPushButton* m_setupChaoticButton = nullptr;
    QPushButton* m_removeChaoticButton = nullptr;

    // Maintenance settings (Qt parent-child managed)
    QGroupBox* m_maintenanceGroup = nullptr;
    QPushButton* m_removeLockButton = nullptr;
    QPushButton* m_syncReposButton = nullptr;
    QPushButton* m_cancelProcessButton = nullptr;

    // Control buttons (Qt parent-child managed)
    QPushButton* m_applyButton = nullptr;

    // Status (Qt parent-child managed)
    QLabel* m_statusLabel = nullptr;

    // True while a pacman -Syu started from this page is running.
    bool m_systemUpgradeRunning = false;

    // explorer-helper client for this page (Qt parent-child managed).
    HelperClient* m_helper = nullptr;
    QList<HelperStep> m_helperSteps;
    HelperDone m_helperDone;
    HelperClient::RequestId m_helperRequest = 0;
    QString m_helperOperationId;
    HelperClient::RequestId m_lockRequest = 0;

private slots:
    void onApplyClicked();
    void onSettingsChanged();
    void onSetupChaoticClicked();
    void onRemoveChaoticClicked();
    void onRemoveLockClicked();
    void onSyncReposClicked();
    void onCancelProcessClicked();
    void onSystemUpgradeCompleted(bool success, const QString& message);
    void onSystemUpgradeError(const QString& error);
};

#endif  // SETTINGS_WIDGET_H
