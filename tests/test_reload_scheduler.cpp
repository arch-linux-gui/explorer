#include "../src/core/reload_scheduler.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("ReloadScheduler starts a reload when idle", "[reload_scheduler]")
{
    ReloadScheduler scheduler;
    REQUIRE(scheduler.request(false));
    REQUIRE(scheduler.isRunning());
    REQUIRE_FALSE(scheduler.isPending());

    REQUIRE_FALSE(scheduler.finish(false));
    REQUIRE_FALSE(scheduler.isRunning());
    REQUIRE_FALSE(scheduler.isPending());
}

TEST_CASE("ReloadScheduler runs one more reload for requests made during one", "[reload_scheduler]")
{
    ReloadScheduler scheduler;
    REQUIRE(scheduler.request(false));

    // pacman.conf may have changed after the running reload read it.
    REQUIRE_FALSE(scheduler.request(false));
    REQUIRE_FALSE(scheduler.request(false));
    REQUIRE(scheduler.isPending());

    // The requests coalesce into exactly one more reload.
    REQUIRE(scheduler.finish(false));
    REQUIRE(scheduler.isRunning());
    REQUIRE_FALSE(scheduler.isPending());
    REQUIRE_FALSE(scheduler.finish(false));
    REQUIRE_FALSE(scheduler.isRunning());
}

TEST_CASE("ReloadScheduler waits while a package operation runs", "[reload_scheduler]")
{
    SECTION("a request during an operation starts nothing")
    {
        ReloadScheduler scheduler;
        REQUIRE_FALSE(scheduler.request(true));
        REQUIRE_FALSE(scheduler.isRunning());
        REQUIRE(scheduler.isPending());

        // Still running (e.g. a refused second operation reported an error).
        REQUIRE_FALSE(scheduler.request(true));
        REQUIRE(scheduler.isPending());

        // The operation's end requests again.
        REQUIRE(scheduler.request(false));
        REQUIRE(scheduler.isRunning());
        REQUIRE_FALSE(scheduler.isPending());
    }
    SECTION("a reload that finishes during an operation leaves the request waiting")
    {
        ReloadScheduler scheduler;
        REQUIRE(scheduler.request(false));
        REQUIRE_FALSE(scheduler.request(true));

        REQUIRE_FALSE(scheduler.finish(true));
        REQUIRE_FALSE(scheduler.isRunning());
        REQUIRE(scheduler.isPending());

        REQUIRE(scheduler.request(false));
    }
}
