#include "../src/core/helper_client.h"
#include "../src/core/helper_dbus.h"

#include <catch2/catch_test_macros.hpp>

using Error = HelperClient::RequestError;

TEST_CASE("HelperClient maps the helper's D-Bus errors", "[helper_client]")
{
    CHECK(HelperClient::errorFromName(HelperDBus::errorNotAuthorized) == Error::NotAuthorized);
    CHECK(HelperClient::errorFromName(HelperDBus::errorBusy) == Error::Busy);
    CHECK(HelperClient::errorFromName(HelperDBus::errorInvalidArgument) == Error::InvalidArgument);
    CHECK(HelperClient::errorFromName(HelperDBus::errorFailed) == Error::Failed);
}

TEST_CASE("HelperClient maps bus errors to installed/unavailable states", "[helper_client]")
{
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.ServiceUnknown") == Error::NotInstalled);
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.Spawn.ServiceNotFound") == Error::NotInstalled);
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.Spawn.ExecFailed") == Error::Unavailable);
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.Spawn.ChildExited") == Error::Unavailable);
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.NoReply") == Error::Unavailable);
    CHECK(HelperClient::errorFromName("org.freedesktop.DBus.Error.AccessDenied") == Error::NotAuthorized);
    CHECK(HelperClient::errorFromName("org.example.Something") == Error::Failed);
    CHECK(HelperClient::errorFromName(QString()) == Error::Failed);
}

TEST_CASE("HelperClient error messages are user-facing", "[helper_client]")
{
    CHECK(HelperClient::errorMessage(Error::NotInstalled).contains("explorer-helper is not installed"));
    CHECK(HelperClient::errorMessage(Error::Busy).contains("Another package operation is already running"));
    CHECK(HelperClient::errorMessage(Error::NotAuthorized).contains("Authorization"));
    // Internal error texts are shown only where they help.
    CHECK_FALSE(HelperClient::errorMessage(Error::NotAuthorized, "polkit said no").contains("polkit said no"));
    CHECK(HelperClient::errorMessage(Error::InvalidArgument, "bad name").contains("bad name"));
    CHECK(HelperClient::errorMessage(Error::Failed, "staging failed").contains("staging failed"));
    for (const Error error : { Error::NotAuthorized,
                               Error::Busy,
                               Error::InvalidArgument,
                               Error::NotInstalled,
                               Error::Unavailable,
                               Error::Failed })
    {
        CHECK_FALSE(HelperClient::errorMessage(error).isEmpty());
        CHECK_FALSE(HelperClient::errorMessage(error).contains("pkexec"));
    }
}
