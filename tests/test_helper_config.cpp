#include "../src/daemon/helper_config.h"

#include <catch2/catch_test_macros.hpp>

namespace
{

QProcessEnvironment testEnvironment()
{
    QProcessEnvironment env;
    env.insert("EXPLORER_HELPER_PACMAN", "/tmp/x/fake-pacman");
    env.insert("EXPLORER_HELPER_PACMAN_KEY", "/tmp/x/fake-pacman-key");
    env.insert("EXPLORER_HELPER_PACMAN_CONF", "/tmp/x/pacman.conf");
    env.insert("EXPLORER_HELPER_DBPATH", "/tmp/x/db");
    env.insert("EXPLORER_HELPER_STAGING_DIR", "/tmp/x/staging");
    env.insert("EXPLORER_HELPER_PROC_ROOT", "/tmp/x/proc");
    env.insert("EXPLORER_HELPER_IDLE_TIMEOUT_MS", "1500");
    return env;
}

}  // namespace

TEST_CASE("resolveHelperConfig ignores test overrides without --session-bus", "[helper_config]")
{
    for (const uid_t uid : { uid_t(0), uid_t(1000) })
    {
        const HelperConfigResult result = resolveHelperConfig({ }, testEnvironment(), uid);
        REQUIRE(result.ok);
        const HelperConfig defaults;
        REQUIRE_FALSE(result.config.sessionBus);
        REQUIRE(result.config.pacman == "/usr/bin/pacman");
        REQUIRE(result.config.pacmanKey == "/usr/bin/pacman-key");
        REQUIRE(result.config.pacmanConf == "/etc/pacman.conf");
        REQUIRE(result.config.dbPath.isEmpty());
        REQUIRE(result.config.stagingDir == "/var/cache/explorer-helper");
        REQUIRE(result.config.procRoot == "/proc");
        REQUIRE(result.config.idleTimeoutMs == defaults.idleTimeoutMs);
    }
}

TEST_CASE("resolveHelperConfig honours overrides with --session-bus", "[helper_config]")
{
    const HelperConfigResult result = resolveHelperConfig({ "--session-bus" }, testEnvironment(), 1000);
    REQUIRE(result.ok);
    REQUIRE(result.config.sessionBus);
    REQUIRE(result.config.pacman == "/tmp/x/fake-pacman");
    REQUIRE(result.config.pacmanKey == "/tmp/x/fake-pacman-key");
    REQUIRE(result.config.pacmanConf == "/tmp/x/pacman.conf");
    REQUIRE(result.config.dbPath == "/tmp/x/db");
    REQUIRE(result.config.stagingDir == "/tmp/x/staging");
    REQUIRE(result.config.procRoot == "/tmp/x/proc");
    REQUIRE(result.config.idleTimeoutMs == 1500);
}

TEST_CASE("resolveHelperConfig refuses --session-bus as root", "[helper_config]")
{
    const HelperConfigResult result = resolveHelperConfig({ "--session-bus" }, testEnvironment(), 0);
    REQUIRE_FALSE(result.ok);
    REQUIRE_FALSE(result.error.isEmpty());
}

TEST_CASE("resolveHelperConfig rejects unknown arguments and bad overrides", "[helper_config]")
{
    REQUIRE_FALSE(resolveHelperConfig({ "--system" }, { }, 1000).ok);

    QProcessEnvironment relative;
    relative.insert("EXPLORER_HELPER_PACMAN", "fake-pacman");
    REQUIRE_FALSE(resolveHelperConfig({ "--session-bus" }, relative, 1000).ok);

    QProcessEnvironment badTimeout;
    badTimeout.insert("EXPLORER_HELPER_IDLE_TIMEOUT_MS", "soon");
    REQUIRE_FALSE(resolveHelperConfig({ "--session-bus" }, badTimeout, 1000).ok);
}
