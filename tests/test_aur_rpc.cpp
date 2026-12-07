#include "../src/core/aur_rpc.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("AurRpc::isNewerVersion follows pacman's vercmp", "[aur_rpc]")
{
    SECTION("plain upgrades and downgrades")
    {
        REQUIRE(AurRpc::isNewerVersion("1.1-1", "1.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.1-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.0-1"));
        REQUIRE(AurRpc::isNewerVersion("1.10-1", "1.9-1"));
    }
    SECTION("pkgrel")
    {
        REQUIRE(AurRpc::isNewerVersion("1.0-2", "1.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.0-1", "1.0-2"));
    }
    SECTION("epochs beat version numbers")
    {
        REQUIRE(AurRpc::isNewerVersion("1:1.0-1", "2.0-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("2.0-1", "1:1.0-1"));
        REQUIRE(AurRpc::isNewerVersion("2:0.1-1", "1:9.9-1"));
    }
    SECTION("VCS (-git) style versions")
    {
        REQUIRE(AurRpc::isNewerVersion("r1234.abcdef0-1", "r1200.1234567-1"));
        REQUIRE_FALSE(AurRpc::isNewerVersion("r1200.1234567-1", "r1234.abcdef0-1"));
        REQUIRE(AurRpc::isNewerVersion("1.2.3.r10.gabc1234-1", "1.2.3.r9.gfff0000-1"));
        // The AUR often lags behind a locally rebuilt VCS package: not an update.
        REQUIRE_FALSE(AurRpc::isNewerVersion("1.2.3.r5.g0000000-1", "1.2.3.r9.gfff0000-1"));
    }
    SECTION("alpha/pre-release segments")
    {
        REQUIRE(AurRpc::isNewerVersion("1.0-1", "1.0rc1-1"));
        REQUIRE(AurRpc::isNewerVersion("1.0rc2-1", "1.0rc1-1"));
    }
    SECTION("empty candidate is never newer")
    {
        REQUIRE_FALSE(AurRpc::isNewerVersion("", "1.0-1"));
    }
}

TEST_CASE("AurRpc::findUpdates reports only real upgrades", "[aur_rpc]")
{
    const QVector<PackageInfo> installed = {
        { "up", "1.0-1", "", "local" },    { "same", "2.0-1", "", "local" }, { "down", "3.0-1", "", "local" },
        { "epoch", "5.0-1", "", "local" }, { "gone", "1.0-1", "", "local" },
    };
    const QVector<PackageInfo> aur = {
        { "up", "1.0-2", "", "AUR" },
        { "same", "2.0-1", "", "AUR" },
        { "down", "2.9-1", "", "AUR" },
        { "epoch", "1:1.0-1", "", "AUR" },
    };

    const QVector<UpdateInfo> updates = AurRpc::findUpdates(installed, aur);

    REQUIRE(updates.size() == 2);
    REQUIRE(updates[0].name == "up");
    REQUIRE(updates[0].oldVersion == "1.0-1");
    REQUIRE(updates[0].newVersion == "1.0-2");
    REQUIRE(updates[0].repository == "AUR");
    REQUIRE(updates[1].name == "epoch");
    REQUIRE(updates[1].newVersion == "1:1.0-1");
}

TEST_CASE("AurRpc::parseReply handles RPC error replies", "[aur_rpc]")
{
    const AurRpc::Reply reply = AurRpc::parseReply(
        R"({"error":"Too many package results.","resultcount":0,"results":[],"type":"error","version":5})");

    REQUIRE_FALSE(reply.ok);
    REQUIRE(reply.error == "Too many package results.");
    REQUIRE(reply.packages.isEmpty());
}

TEST_CASE("AurRpc::parseReply rejects malformed replies", "[aur_rpc]")
{
    SECTION("not JSON")
    {
        const AurRpc::Reply reply = AurRpc::parseReply("<html>502 Bad Gateway</html>");
        REQUIRE_FALSE(reply.ok);
        REQUIRE_FALSE(reply.error.isEmpty());
    }
    SECTION("JSON array instead of object")
    {
        REQUIRE_FALSE(AurRpc::parseReply("[]").ok);
    }
    SECTION("no results array")
    {
        REQUIRE_FALSE(AurRpc::parseReply(R"({"type":"multiinfo","resultcount":0})").ok);
    }
    SECTION("error type without a message")
    {
        const AurRpc::Reply reply = AurRpc::parseReply(R"({"type":"error"})");
        REQUIRE_FALSE(reply.ok);
        REQUIRE_FALSE(reply.error.isEmpty());
    }
}

TEST_CASE("AurRpc::parseReply parses a multiinfo reply", "[aur_rpc]")
{
    const AurRpc::Reply reply = AurRpc::parseReply(R"({
        "resultcount": 3, "type": "multiinfo", "version": 5,
        "results": [
            {"Name": "yay", "PackageBase": "yay", "Version": "12.4.2-1", "Description": "Yet another yogurt",
             "Maintainer": "jguer", "URL": "https://github.com/Jguer/yay", "LastModified": 1730000000,
             "Depends": ["pacman>6.1", "git"], "MakeDepends": ["go"]},
            {"Name": "orphan", "Version": "0.1-1", "Maintainer": null, "Description": null, "URL": null},
            {"Version": "9-9"}
        ]})");

    REQUIRE(reply.ok);
    REQUIRE(reply.packages.size() == 2);  // the entry without a Name is skipped

    const PackageInfo& yay = reply.packages[0];
    REQUIRE(yay.name == "yay");
    REQUIRE(yay.version == "12.4.2-1");
    REQUIRE(yay.packageBase == "yay");
    REQUIRE(yay.lastUpdated.toSecsSinceEpoch() == 1730000000);
    REQUIRE(yay.dependList == QStringList { "pacman>6.1", "git", "go (make)" });

    const PackageInfo& orphan = reply.packages[1];
    REQUIRE(orphan.maintainer.isEmpty());
    REQUIRE(orphan.packageBase.isEmpty());
    REQUIRE(orphan.description.isEmpty());
    REQUIRE_FALSE(orphan.lastUpdated.isValid());
}

TEST_CASE("AurRpc::searchUrl percent-encodes the query", "[aur_rpc]")
{
    const QString url = AurRpc::searchUrl("c++ lib&x").toString(QUrl::FullyEncoded);
    REQUIRE(url == "https://aur.archlinux.org/rpc/?v=5&type=search&arg=c%2B%2B%20lib%26x");
}

TEST_CASE("AurRpc::makeRequest sets a transfer timeout and User-Agent", "[aur_rpc]")
{
    const QNetworkRequest request = AurRpc::makeRequest(QUrl("https://aur.archlinux.org/rpc/"));
    REQUIRE(request.transferTimeout() == AurRpc::TransferTimeoutMs);
    REQUIRE(AurRpc::TransferTimeoutMs == 15000);
    REQUIRE(request.header(QNetworkRequest::UserAgentHeader).toString().startsWith("explorer/"));
}

TEST_CASE("AurRpc::infoUrls batches names into bounded URLs", "[aur_rpc]")
{
    SECTION("no names, no URLs")
    {
        REQUIRE(AurRpc::infoUrls({ }).isEmpty());
        REQUIRE(AurRpc::infoUrls({ "" }).isEmpty());
    }
    SECTION("one URL with every name, encoded, duplicates dropped")
    {
        const QList<QUrl> urls = AurRpc::infoUrls({ "yay", "libc++", "yay", "foo@bar" });
        REQUIRE(urls.size() == 1);
        REQUIRE(
            urls[0].toString(QUrl::FullyEncoded)
            == "https://aur.archlinux.org/rpc/?v=5&type=info&arg%5B%5D=yay&arg%5B%5D=libc%2B%2B&arg%5B%5D=foo%40bar");
    }
    SECTION("split under the length budget, all names kept in order")
    {
        QStringList names;
        for (int i = 0; i < 500; ++i)
        {
            names.append(QString("package-number-%1").arg(i));
        }

        const QList<QUrl> urls = AurRpc::infoUrls(names, 1000);
        REQUIRE(urls.size() > 1);

        QStringList roundTrip;
        for (const auto& url : urls)
        {
            const QString encoded = url.toString(QUrl::FullyEncoded);
            REQUIRE(encoded.size() <= 1000);
            const QStringList parts = QUrl(encoded).query(QUrl::FullyEncoded).split('&');
            for (const auto& part : parts)
            {
                if (part.startsWith("arg%5B%5D="))
                {
                    roundTrip.append(QUrl::fromPercentEncoding(part.mid(10).toLatin1()));
                }
            }
        }
        REQUIRE(roundTrip == names);
    }
    SECTION("a name longer than the budget still gets a URL")
    {
        const QList<QUrl> urls = AurRpc::infoUrls({ "a", QString(200, 'x'), "b" }, 100);
        REQUIRE(urls.size() == 3);
    }
}
