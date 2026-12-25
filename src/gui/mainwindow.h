#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QPointer>
#include <QStackedWidget>
#include <QTabWidget>
#include <memory>

#include "../core/launch_request.h"

class HomeWidget;
class InstallRequestDialog;
class SearchWidget;
class InstalledWidget;
class UpdatesWidget;
class SettingsWidget;
class SystemCheckStrip;
class AurPipelineBackend;
class PkgbuildReviewDialog;
class QMessageBox;
struct AurReview;
struct AurUpgradeConfirmation;

/**
 * @brief Main application window for Explorer.
 * 
 * Memory Management:
 * - m_tabWidget: Owned by std::unique_ptr (central widget)
 * - Child widgets (m_homeWidget, etc.): Owned by Qt parent-child hierarchy
 *   through m_tabWidget. Raw pointers are used as non-owning references.
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // A request from the command line (explorer --settings, --install ...),
    // this process's own or forwarded by a second explorer: raises the
    // window, then selects Settings or opens the install request.
    void handleLaunchRequest(const LaunchRequest& request);

private:
    void setupUi();
    void createMenuBar();
    // StateReloader reopened the databases: every page fetches its data again.
    void onStateReloaded();
    void loadStyleSheet();
    // Builds AUR packages in-app; PackageManager owns it.
    void setupAurBackend();
    void showPkgbuildReview(const AurReview& review);
    void showUpgradeConfirmation(const AurUpgradeConfirmation& confirmation);
    // activationToken: the launching app's XDG activation token, if any.
    void raiseWindow(const QString& activationToken);
    void openInstallRequest(const QStringList& packages);
    // A non-blocking information box on top of the window.
    void showInformation(const QString& title, const QString& text);

    std::unique_ptr<QTabWidget> m_tabWidget;

    // Non-owning pointers - owned by m_tabWidget via Qt parent-child hierarchy
    HomeWidget* m_homeWidget = nullptr;
    SearchWidget* m_searchWidget = nullptr;
    InstalledWidget* m_installedWidget = nullptr;
    UpdatesWidget* m_updatesWidget = nullptr;
    SettingsWidget* m_settingsWidget = nullptr;
    // Owned by the central widget.
    SystemCheckStrip* m_checkStrip = nullptr;

    QPointer<AurPipelineBackend> m_aurBackend;
    QPointer<PkgbuildReviewDialog> m_reviewDialog;
    QPointer<QMessageBox> m_upgradeConfirmation;
    QPointer<InstallRequestDialog> m_installRequest;
};

#endif  // MAINWINDOW_H
