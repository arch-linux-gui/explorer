#include "../src/daemon/keyring_setup.h"

#include <catch2/catch_test_macros.hpp>

using SystemdUnit::State;

TEST_CASE("KeyringSetup runs pacman-key --init, then --populate", "[keyring_setup]")
{
    const QList<KeyringSetup::Step> steps = KeyringSetup::steps();
    REQUIRE(steps.size() == 2);
    REQUIRE(steps[0].arguments == QStringList { "--init" });
    REQUIRE(steps[1].arguments == QStringList { "--populate" });
    REQUIRE_FALSE(steps[0].failure.isEmpty());
    REQUIRE_FALSE(steps[1].failure.isEmpty());
}

TEST_CASE("KeyringSetup refuses next to pacman-init.service or a held lock", "[keyring_setup]")
{
    REQUIRE(KeyringSetup::refusal(false, State::NotFound).isEmpty());
    REQUIRE(KeyringSetup::refusal(false, State::Inactive).isEmpty());
    REQUIRE(KeyringSetup::refusal(false, State::Active).isEmpty());  // finished
    REQUIRE(KeyringSetup::refusal(false, State::Failed).isEmpty());

    REQUIRE(KeyringSetup::refusal(false, State::Busy).contains("pacman-init.service"));
    REQUIRE(KeyringSetup::refusal(true, State::Inactive).contains("locked"));
    REQUIRE_FALSE(KeyringSetup::refusal(true, State::Busy).isEmpty());
}
