#ifndef SYSTEMD_UNIT_H
#define SYSTEMD_UNIT_H

#include <QDBusConnection>
#include <QString>

#include <functional>

class QObject;

// What a systemd unit is doing, as far as Explorer cares: is it still running
// (or about to run), so that nothing may touch what it is setting up?
namespace SystemdUnit
{

// Builds the pacman keyring at boot on the live ISO (and, until the ISO is
// fixed, on some installed systems): pacman-key --init, then --populate.
inline constexpr char pacmanInit[] = "pacman-init.service";

enum class State
{
    // Not loaded, or systemd could not be asked: treat as absent.
    NotFound,
    Inactive,
    // Starting (ActiveState "activating"), or a job for it is queued (for
    // example during boot, before it starts).
    Busy,
    Active,
    Failed,
};

// From the unit's ActiveState and the id of its queued job (0: none).
[[nodiscard]] State stateFrom(const QString& activeState, uint jobId);

[[nodiscard]] QString stateName(State state);

// Asks systemd on `bus` (org.freedesktop.systemd1) for `unit`'s state,
// asynchronously, and calls `callback` exactly once from the event loop,
// unless `context` is destroyed first. Any error (no such unit, no systemd
// on that bus) gives State::NotFound.
void queryState(const QDBusConnection& bus,
                const QString& unit,
                QObject* context,
                std::function<void(State state)> callback);

}  // namespace SystemdUnit

#endif  // SYSTEMD_UNIT_H
