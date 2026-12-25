#ifndef RELOAD_SCHEDULER_H
#define RELOAD_SCHEDULER_H

/**
 * @brief Decides when explorer reloads its package state.
 *
 * One reload runs at a time. A request while one runs is remembered and
 * starts exactly one more reload when it finishes: pacman.conf or the
 * databases may have changed after the running reload read them, so waiting
 * for it is not enough, and further requests in the meantime coalesce into
 * that one. While a package operation runs, a request waits for it to end
 * (pacman may be writing the databases); the end of the operation requests
 * a reload anyway.
 *
 * Pure state; the caller starts a reload whenever a call returns true and
 * calls finish() once that reload is done.
 */
class ReloadScheduler
{
public:
    // A reload is wanted. True: start one now.
    [[nodiscard]] bool request(bool operationRunning);
    // The reload in progress is done. True: start another one now, for a
    // request that arrived meanwhile.
    [[nodiscard]] bool finish(bool operationRunning);

    [[nodiscard]] bool isRunning() const { return m_running; }
    // A request is waiting for the running reload or operation to end.
    [[nodiscard]] bool isPending() const { return m_pending; }

private:
    bool m_running = false;
    bool m_pending = false;
};

#endif  // RELOAD_SCHEDULER_H
