#include "../src/core/systemd_unit.h"

#include <catch2/catch_test_macros.hpp>

using SystemdUnit::State;

TEST_CASE("SystemdUnit::stateFrom treats starting and queued units as busy", "[systemd_unit]")
{
    REQUIRE(SystemdUnit::stateFrom("activating", 0) == State::Busy);
    REQUIRE(SystemdUnit::stateFrom("activating", 17) == State::Busy);
    // Queued at boot, not started yet.
    REQUIRE(SystemdUnit::stateFrom("inactive", 17) == State::Busy);
}

TEST_CASE("SystemdUnit::stateFrom reports finished and absent units", "[systemd_unit]")
{
    // A oneshot unit with RemainAfterExit stays active once done.
    REQUIRE(SystemdUnit::stateFrom("active", 0) == State::Active);
    REQUIRE(SystemdUnit::stateFrom("active", 3) == State::Active);  // e.g. a queued stop/restart
    REQUIRE(SystemdUnit::stateFrom("inactive", 0) == State::Inactive);
    REQUIRE(SystemdUnit::stateFrom("failed", 0) == State::Failed);
    REQUIRE(SystemdUnit::stateFrom("", 0) == State::NotFound);
    REQUIRE(SystemdUnit::stateFrom("something-new", 0) == State::NotFound);
}
