#include "../src/core/launch_request.h"
#include "test_app.h"

#include <catch2/catch_test_macros.hpp>

using LaunchRequests::ParseResult;
using Action = LaunchRequest::Action;

namespace
{

ParseResult parse(const QStringList& arguments)
{
    TestApp::ensure();
    return LaunchRequests::parseArguments(QStringList { "explorer" } + arguments);
}

LaunchRequest installOf(const QStringList& packages)
{
    LaunchRequest request;
    request.action = Action::Install;
    request.packages = packages;
    return request;
}

}  // namespace

TEST_CASE("parseArguments: no options open the window", "[launch_request]")
{
    const ParseResult result = parse({ });
    REQUIRE(result.status == ParseResult::Status::Run);
    REQUIRE(result.request == LaunchRequest { });
}

TEST_CASE("parseArguments: --settings and --install", "[launch_request]")
{
    REQUIRE(parse({ "--settings" }).request.action == Action::OpenSettings);

    const ParseResult install = parse({ "--install", "nvidia-580xx-dkms", "linux-headers", "nvidia-580xx-dkms" });
    REQUIRE(install.status == ParseResult::Status::Run);
    // Duplicates are dropped, the order is kept.
    REQUIRE(install.request == installOf({ "nvidia-580xx-dkms", "linux-headers" }));

    // Names may come before the option, and after "--".
    REQUIRE(parse({ "vim", "--install" }).request == installOf({ "vim" }));
    REQUIRE(parse({ "--install", "--", "vim" }).request == installOf({ "vim" }));
}

TEST_CASE("parseArguments: help and version", "[launch_request]")
{
    REQUIRE(parse({ "--help" }).status == ParseResult::Status::Help);
    REQUIRE(parse({ "-h" }).status == ParseResult::Status::Help);
    REQUIRE(parse({ "--version" }).status == ParseResult::Status::Version);
    const QString usage = LaunchRequests::usageText();
    REQUIRE(usage.contains("--install"));
    REQUIRE(usage.contains("--settings"));
}

TEST_CASE("parseArguments: what is refused", "[launch_request]")
{
    const auto refused = [](const QStringList& arguments)
    {
        const ParseResult result = parse(arguments);
        INFO(arguments.join(' ').toStdString());
        REQUIRE(result.status == ParseResult::Status::Error);
        REQUIRE_FALSE(result.error.isEmpty());
        REQUIRE(result.request == LaunchRequest { });
        return result.error;
    };

    REQUIRE(refused({ "--frobnicate" }).contains("frobnicate"));
    REQUIRE(refused({ "-x" }).contains("x"));
    REQUIRE(refused({ "--install" }).contains("at least one"));
    REQUIRE(refused({ "vim" }).contains("--install"));
    REQUIRE(refused({ "--install", "--settings", "vim" }).contains("combined"));
    // pacman's characters only; never an option, never a path.
    refused({ "--install", "--", "-Syu" });
    refused({ "--install", "Vim" });
    refused({ "--install", "a/b" });
    refused({ "--install", "../etc" });
    refused({ "--install", ".hidden" });
    refused({ "--install", "a b" });
    refused({ "--install", QString(LaunchRequests::maxNameLength + 1, 'a') });

    QStringList many { "--install" };
    for (int i = 0; i <= LaunchRequests::maxPackages; ++i)
    {
        many << QString("pkg%1").arg(i);
    }
    REQUIRE(refused(many).contains("too many"));
}

TEST_CASE("isValidPackageName follows pacman's characters", "[launch_request]")
{
    using LaunchRequests::isValidPackageName;
    for (const char* name : { "vim", "lib32-nvidia-utils", "gtk+", "python3.12", "foo@bar", "0ad", "_x" })
    {
        REQUIRE(isValidPackageName(name));
    }
    for (const char* name : { "", "-x", ".x", "X", "a\nb", "a;b", "é", "a*" })
    {
        REQUIRE_FALSE(isValidPackageName(QString::fromUtf8(name)));
    }
    REQUIRE(isValidPackageName(QString(LaunchRequests::maxNameLength, 'a')));
}

TEST_CASE("encode and decode round-trip", "[launch_request]")
{
    LaunchRequest request = installOf({ "nvidia-580xx-utils", "nvidia-580xx-dkms" });
    request.activationToken = "kwin-123_abc";
    const QByteArray message = LaunchRequests::encode(request);
    REQUIRE(message
            == "explorer-launch 1\naction install\ntoken kwin-123_abc\npackage nvidia-580xx-utils\n"
               "package nvidia-580xx-dkms\n\n");
    REQUIRE(LaunchRequests::isComplete(message));
    REQUIRE_FALSE(LaunchRequests::isComplete(message.chopped(1)));

    const auto decoded = LaunchRequests::decode(message);
    REQUIRE(decoded.ok);
    REQUIRE(decoded.request == request);

    LaunchRequest settings;
    settings.action = Action::OpenSettings;
    REQUIRE(LaunchRequests::decode(LaunchRequests::encode(settings)).request == settings);
    REQUIRE(LaunchRequests::decode(LaunchRequests::encode(LaunchRequest { })).ok);
}

TEST_CASE("decode checks everything again", "[launch_request]")
{
    const auto rejected = [](const QByteArray& message)
    {
        const auto decoded = LaunchRequests::decode(message);
        INFO(message.toStdString());
        REQUIRE_FALSE(decoded.ok);
        REQUIRE_FALSE(decoded.error.isEmpty());
        REQUIRE(decoded.request == LaunchRequest { });
    };

    rejected("");
    rejected("explorer-launch 1\naction show\n");  // no terminator
    rejected("explorer-launch 2\naction show\n\n");
    rejected("explorer-launch 1\n\n");  // no action
    rejected("explorer-launch 1\naction remove\n\n");
    rejected("explorer-launch 1\naction show\naction install\npackage vim\n\n");
    rejected("explorer-launch 1\naction install\n\n");  // no packages
    rejected("explorer-launch 1\naction show\npackage vim\n\n");  // packages without install
    rejected("explorer-launch 1\naction install\npackage --noconfirm\n\n");
    rejected("explorer-launch 1\naction install\npackage vim\npackage vim\n\n");
    rejected("explorer-launch 1\naction install\npackage \n\n");
    rejected("explorer-launch 1\naction install\nexec rm\npackage vim\n\n");
    rejected("explorer-launch 1\naction show\ntoken has space\n\n");
    rejected("explorer-launch 1\naction show\ntoken a\ntoken b\n\n");
    rejected("explorer-launch 1\naction show\nnospace\n\n");

    QByteArray many = "explorer-launch 1\naction install\n";
    for (int i = 0; i <= LaunchRequests::maxPackages; ++i)
    {
        many += "package pkg" + QByteArray::number(i) + "\n";
    }
    rejected(many + "\n");

    QByteArray huge = "explorer-launch 1\naction show\ntoken ";
    huge += QByteArray(LaunchRequests::maxMessageSize, 'a');
    rejected(huge + "\n\n");
}

TEST_CASE("replies are one line", "[launch_request]")
{
    REQUIRE(LaunchRequests::okReply() == "ok\n");
    REQUIRE(LaunchRequests::errorReply("bad\nthing") == "error bad thing\n");
}
