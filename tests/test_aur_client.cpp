#include "../src/core/aur_helper.h"
#include "test_app.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

namespace
{

class CannedReply : public QNetworkReply
{
public:
    CannedReply(const QNetworkRequest& request, QByteArray body, bool fail, QObject* parent)
        : QNetworkReply(parent)
        , m_body(std::move(body))
    {
        setRequest(request);
        setUrl(request.url());
        setOperation(QNetworkAccessManager::GetOperation);
        open(QIODevice::ReadOnly);
        QTimer::singleShot(0,
                           this,
                           [this, fail]()
                           {
                               if (m_aborted)
                               {
                                   return;
                               }
                               if (fail)
                               {
                                   setError(QNetworkReply::HostNotFoundError, "Host not found");
                                   emit errorOccurred(QNetworkReply::HostNotFoundError);
                               }
                               setFinished(true);
                               emit finished();
                           });
    }

    void abort() override
    {
        if (isFinished())
        {
            return;
        }
        m_aborted = true;
        setError(QNetworkReply::OperationCanceledError, "Operation canceled");
        setFinished(true);
        emit finished();
    }

    qint64 bytesAvailable() const override { return m_body.size() - m_pos + QIODevice::bytesAvailable(); }

protected:
    qint64 readData(char* data, qint64 maxSize) override
    {
        const qint64 n = std::min<qint64>(maxSize, m_body.size() - m_pos);
        std::copy_n(m_body.constData() + m_pos, n, data);
        m_pos += n;
        return n;
    }

private:
    QByteArray m_body;
    qint64 m_pos = 0;
    bool m_aborted = false;
};

// Answers info requests from a name -> version table; records each URL.
class FakeAur : public QNetworkAccessManager
{
public:
    QHash<QString, QString> versions;
    QStringList requestedUrls;
    bool fail = false;
    QByteArray errorBody;  // non-empty: every reply is this body

protected:
    QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice*) override
    {
        requestedUrls.append(request.url().toString(QUrl::FullyEncoded));

        QByteArray body = errorBody;
        if (body.isEmpty())
        {
            QStringList results;
            QStringList items;
            const QStringList parts = request.url().query(QUrl::FullyEncoded).split('&');
            for (const auto& part : parts)
            {
                if (part.startsWith("arg%5B%5D="))
                {
                    items.append(QUrl::fromPercentEncoding(part.mid(10).toLatin1()));
                }
            }
            for (const auto& name : items)
            {
                if (versions.contains(name))
                {
                    results.append(QString(R"({"Name":"%1","Version":"%2"})").arg(name, versions.value(name)));
                }
            }
            body = QString(R"({"type":"multiinfo","resultcount":%1,"results":[%2]})")
                       .arg(results.size())
                       .arg(results.join(','))
                       .toUtf8();
        }
        return new CannedReply(request, body, fail, this);
    }
};

}  // namespace

TEST_CASE("AurHelper::requestInfo batches names and answers asynchronously", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    QStringList names;
    for (int i = 0; i < 400; ++i)
    {
        names.append(QString("pkg-%1").arg(i));
        nam.versions.insert(names.last(), "1.0-1");
    }
    names.append("not-in-aur");

    AurHelper aur(&nam, nullptr);
    QVector<PackageInfo> received;
    bool done = false;
    const quint64 id = aur.requestInfo(names);
    QObject::connect(&aur,
                     &AurHelper::infoReceived,
                     &aur,
                     [&](quint64 requestId, const QVector<PackageInfo>& packages)
                     {
                         REQUIRE(requestId == id);
                         received = packages;
                         done = true;
                     });

    REQUIRE(TestApp::waitFor([&] { return done; }));
    REQUIRE(nam.requestedUrls.size() > 1);  // 400 names don't fit one URL
    REQUIRE(nam.requestedUrls.size() < 10);
    REQUIRE(received.size() == 400);
}

TEST_CASE("AurHelper::requestInfo with no names still answers", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    AurHelper aur(&nam, nullptr);
    bool done = false;
    QObject::connect(&aur, &AurHelper::infoReceived, &aur, [&](quint64, const QVector<PackageInfo>&) { done = true; });
    aur.requestInfo({ });
    REQUIRE_FALSE(done);  // never synchronously
    REQUIRE(TestApp::waitFor([&] { return done; }));
    REQUIRE(nam.requestedUrls.isEmpty());
}

TEST_CASE("AurHelper reports RPC and network failures", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    AurHelper aur(&nam, nullptr);
    QString message;
    bool received = false;
    QObject::connect(&aur, &AurHelper::infoFailed, &aur, [&](quint64, const QString& m) { message = m; });
    QObject::connect(
        &aur, &AurHelper::infoReceived, &aur, [&](quint64, const QVector<PackageInfo>&) { received = true; });

    SECTION("type:error reply")
    {
        nam.errorBody = R"({"type":"error","error":"Too many package results.","results":[]})";
        aur.requestInfo({ "a" });
        REQUIRE(TestApp::waitFor([&] { return !message.isEmpty(); }));
        REQUIRE(message == "Too many package results.");
    }
    SECTION("network error")
    {
        nam.fail = true;
        aur.requestInfo({ "a" });
        REQUIRE(TestApp::waitFor([&] { return !message.isEmpty(); }));
        REQUIRE(message == "Host not found");
    }
    REQUIRE_FALSE(received);
}

TEST_CASE("AurHelper::requestSearch answers with its request id", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    AurHelper aur(&nam, nullptr);
    QVector<PackageInfo> results;
    QString failure;
    quint64 answeredId = 0;
    QObject::connect(&aur,
                     &AurHelper::searchReceived,
                     &aur,
                     [&](quint64 id, const QVector<PackageInfo>& r)
                     {
                         answeredId = id;
                         results = r;
                     });
    QObject::connect(&aur,
                     &AurHelper::searchFailed,
                     &aur,
                     [&](quint64 id, const QString& m)
                     {
                         answeredId = id;
                         failure = m;
                     });

    SECTION("results")
    {
        nam.errorBody = R"({"type":"search","resultcount":2,"results":[)"
                        R"({"Name":"yay","Version":"12.0-1"},{"Name":"yay-bin","Version":"12.0-1"}]})";
        const quint64 id = aur.requestSearch("yay");
        REQUIRE(TestApp::waitFor([&] { return answeredId != 0; }));
        REQUIRE(answeredId == id);
        REQUIRE(failure.isEmpty());
        REQUIRE(results.size() == 2);
        REQUIRE(results[0].name == "yay");
        REQUIRE(nam.requestedUrls.size() == 1);
        REQUIRE(nam.requestedUrls[0].contains("type=search"));
    }
    SECTION("network failure")
    {
        nam.fail = true;
        const quint64 id = aur.requestSearch("yay");
        REQUIRE(TestApp::waitFor([&] { return answeredId != 0; }));
        REQUIRE(answeredId == id);
        REQUIRE(failure == "Host not found");
    }
    SECTION("cancelled search is never answered")
    {
        const quint64 cancelled = aur.requestSearch("first");
        aur.cancel(cancelled);
        const quint64 id = aur.requestSearch("second");
        REQUIRE(TestApp::waitFor([&] { return answeredId != 0; }));
        REQUIRE(answeredId == id);
    }
}

TEST_CASE("AurHelper::checkUpdates uses vercmp against installed versions", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    nam.versions = { { "newer", "2.0-1" }, { "older", "0.9-1" }, { "epoch", "1:0.1-1" } };
    AurHelper aur(&nam, nullptr);

    QVector<UpdateInfo> updates;
    bool done = false;
    QObject::connect(&aur,
                     &AurHelper::updatesChecked,
                     &aur,
                     [&](quint64, const QVector<UpdateInfo>& u)
                     {
                         updates = u;
                         done = true;
                     });
    aur.checkUpdates(QVector<PackageInfo> { { "newer", "1.0-1", "", "local" },
                                            { "older", "1.0-1", "", "local" },
                                            { "epoch", "5.0-1", "", "local" },
                                            { "local-only", "1.0-1", "", "local" } });

    REQUIRE(TestApp::waitFor([&] { return done; }));
    REQUIRE(nam.requestedUrls.size() == 1);
    REQUIRE(updates.size() == 2);
    REQUIRE(updates[0].name == "newer");
    REQUIRE(updates[1].name == "epoch");
}

TEST_CASE("AurHelper::cancel suppresses the result", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    nam.versions = { { "a", "1-1" } };
    AurHelper aur(&nam, nullptr);
    int answered = 0;
    QObject::connect(&aur, &AurHelper::infoReceived, &aur, [&](quint64, const QVector<PackageInfo>&) { ++answered; });
    QObject::connect(&aur, &AurHelper::infoFailed, &aur, [&](quint64, const QString&) { ++answered; });

    const quint64 cancelled = aur.requestInfo({ "a" });
    aur.cancel(cancelled);
    bool second = false;
    QObject::connect(&aur,
                     &AurHelper::infoReceived,
                     &aur,
                     [&](quint64 id, const QVector<PackageInfo>&) { second = id != cancelled; });
    aur.requestInfo({ "a" });

    REQUIRE(TestApp::waitFor([&] { return second; }));
    REQUIRE(answered == 1);  // only the second request answered
}

TEST_CASE("AurHelper::checkAurUpdates (blocking) stops on request", "[aur_client]")
{
    TestApp::ensure();
    FakeAur nam;
    AurHelper aur(&nam, nullptr);
    std::stop_source stop;
    stop.request_stop();
    // Already stopped: returns promptly with nothing, without waiting for an answer.
    REQUIRE(aur.checkAurUpdates(stop.get_token()).isEmpty());
}
