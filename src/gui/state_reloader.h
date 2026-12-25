#ifndef STATE_RELOADER_H
#define STATE_RELOADER_H

#include "../core/reload_scheduler.h"

#include <QFutureWatcher>
#include <QObject>

/**
 * @brief The one way explorer brings its package state up to date.
 *
 * libalpm reads pacman.conf only when its handle is opened, and keeps the
 * sync and local databases it once read. So after a repository is enabled
 * or disabled (Chaotic-AUR, multilib, ...), after pacman -Syu wrote new sync
 * databases, after an install or removal, and when the user asks for a
 * refresh, requestReload() reopens AlpmWrapper's handle (AlpmWrapper::reload())
 * on the thread pool, then emits reloaded(); the views fetch their data again
 * from it (featured packages and their repositories, search results,
 * installed packages, updates). It never syncs the databases (no pacman -Sy).
 *
 * Every completed PackageManager operation requests a reload. Requests are
 * coalesced, and while an operation runs they wait for it (ReloadScheduler).
 *
 * Lives on the GUI thread, like PackageManager; call it from there only.
 * MainWindow creates it at startup.
 */
class StateReloader : public QObject
{
    Q_OBJECT

public:
    static StateReloader& instance();

    ~StateReloader() override = default;

    StateReloader(const StateReloader&) = delete;
    StateReloader& operator=(const StateReloader&) = delete;
    StateReloader(StateReloader&&) = delete;
    StateReloader& operator=(StateReloader&&) = delete;

    void requestReload();
    [[nodiscard]] bool isReloading() const { return m_scheduler.isRunning(); }

signals:
    // AlpmWrapper has a new handle (or, success false, could not open one;
    // the views then show what they find, usually nothing).
    void reloaded(bool success);

private:
    StateReloader();

    void startReload();
    void onReloadFinished();

    // Qt child, non-owning.
    QFutureWatcher<bool>* m_watcher;
    ReloadScheduler m_scheduler;
};

#endif  // STATE_RELOADER_H
