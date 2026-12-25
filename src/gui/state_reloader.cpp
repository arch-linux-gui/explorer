#include "state_reloader.h"

#include "../core/alpm_wrapper.h"
#include "../core/package_manager.h"
#include "../utils/logging.h"

#include <QtConcurrent>

StateReloader& StateReloader::instance()
{
    static StateReloader instance;
    return instance;
}

StateReloader::StateReloader()
    : QObject(nullptr)
    , m_watcher(new QFutureWatcher<bool>(this))
{
    connect(m_watcher, &QFutureWatcher<bool>::finished, this, &StateReloader::onReloadFinished);

    auto& manager = PackageManager::instance();
    // An operation that ran may have changed the local and sync databases.
    connect(&manager,
            &PackageManager::operationCompleted,
            this,
            [this](bool /*success*/, const QString& /*message*/) { requestReload(); });
    // A refused operation changed nothing, but a request may have waited
    // for the one that is now over.
    connect(&manager,
            &PackageManager::operationError,
            this,
            [this](const QString& /*error*/)
            {
                if (m_scheduler.isPending())
                {
                    requestReload();
                }
            });
}

void StateReloader::requestReload()
{
    if (m_scheduler.request(PackageManager::instance().isOperationRunning()))
    {
        startReload();
        return;
    }
    spdlog::debug("Package state reload queued");
}

void StateReloader::startReload()
{
    spdlog::info("Reloading the package state");
    // libalpm only on the worker, under AlpmWrapper's lock.
    m_watcher->setFuture(QtConcurrent::run([]() { return AlpmWrapper::instance().reload(); }));
}

void StateReloader::onReloadFinished()
{
    const bool success = m_watcher->result();
    if (!success)
    {
        spdlog::error("Reloading the package state failed");
    }
    // A request arrived while this reload ran: reload once more and let the
    // views query only after that one, so they don't fetch everything twice.
    if (m_scheduler.finish(PackageManager::instance().isOperationRunning()))
    {
        startReload();
        return;
    }
    emit reloaded(success);
}
