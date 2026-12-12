#include "../src/core/single_instance.h"
#include "test_app.h"

#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QThread>

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <memory>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace
{

// Runs `work` on its own thread while this thread's event loop serves the
// primary instance; returns once it has finished.
template <typename Work>
void runConcurrently(Work work)
{
    std::unique_ptr<QThread> thread(QThread::create(std::move(work)));
    thread->start();
    REQUIRE(TestApp::waitFor([&thread]() { return thread->isFinished(); }, 15000));
    thread->wait();
}

SingleInstance::StartResult forwardFrom(const QString& socketPath, const LaunchRequest& request)
{
    SingleInstance::StartResult result;
    runConcurrently(
        [&socketPath, &request, &result]()
        {
            SingleInstance second(socketPath);
            result = second.start(request, 5000);
        });
    return result;
}

// Sends raw bytes like a client would, returns the answer line.
QByteArray sendRaw(const QString& socketPath, const QByteArray& bytes)
{
    QByteArray reply;
    runConcurrently(
        [&socketPath, &bytes, &reply]()
        {
            QLocalSocket socket;
            socket.connectToServer(socketPath);
            if (!socket.waitForConnected(5000))
            {
                return;
            }
            socket.write(bytes);
            socket.waitForBytesWritten(5000);
            while (!reply.contains('\n') && socket.waitForReadyRead(5000))
            {
                reply += socket.readAll();
            }
        });
    return reply;
}

LaunchRequest installOf(const QStringList& packages)
{
    LaunchRequest request;
    request.action = LaunchRequest::Action::Install;
    request.packages = packages;
    return request;
}

}  // namespace

TEST_CASE("SingleInstance: the first explorer listens, the second forwards its request", "[single_instance]")
{
    TestApp::ensure();
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString socketPath = dir.filePath("explorer-test.socket");

    SingleInstance primary(socketPath);
    QList<LaunchRequest> received;
    QObject::connect(&primary,
                     &SingleInstance::requestReceived,
                     &primary,
                     [&received](const LaunchRequest& request) { received << request; });

    const SingleInstance::StartResult first = primary.start(LaunchRequest { }, 2000);
    REQUIRE(first.role == SingleInstance::Role::Primary);
    REQUIRE(first.error.isEmpty());
    // Only the user may connect.
    const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
        | QFile::WriteOther | QFile::ExeOther;
    REQUIRE((QFileInfo(socketPath).permissions() & others) == QFile::Permissions());

    SECTION("a valid request is accepted and delivered")
    {
        LaunchRequest request = installOf({ "nvidia-580xx-dkms", "nvidia-580xx-utils" });
        request.activationToken = "token-1";
        const SingleInstance::StartResult second = forwardFrom(socketPath, request);
        REQUIRE(second.role == SingleInstance::Role::Forwarded);
        REQUIRE(TestApp::waitFor([&received]() { return received.size() == 1; }));
        REQUIRE(received.first() == request);

        LaunchRequest settings;
        settings.action = LaunchRequest::Action::OpenSettings;
        REQUIRE(forwardFrom(socketPath, settings).role == SingleInstance::Role::Forwarded);
        REQUIRE(TestApp::waitFor([&received]() { return received.size() == 2; }));
        REQUIRE(received.last() == settings);
    }

    SECTION("an invalid request is refused with the reason and not delivered")
    {
        const SingleInstance::StartResult second = forwardFrom(socketPath, installOf({ "--noconfirm" }));
        REQUIRE(second.role == SingleInstance::Role::Failed);
        REQUIRE(second.error.contains("invalid package name"));

        REQUIRE(sendRaw(socketPath, "GET / HTTP/1.0\r\n\r\n\n\n").startsWith("error "));
        REQUIRE(sendRaw(socketPath, QByteArray(LaunchRequests::maxMessageSize + 10, 'x')).startsWith("error "));
        TestApp::waitFor([]() { return false; }, 100);
        REQUIRE(received.isEmpty());
    }
}

TEST_CASE("SingleInstance: a stale socket is replaced", "[single_instance]")
{
    TestApp::ensure();
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString socketPath = dir.filePath("explorer-test.socket");

    SECTION("a socket file nobody listens on (a crashed explorer's)")
    {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        REQUIRE(fd >= 0);
        sockaddr_un address { };
        address.sun_family = AF_UNIX;
        const QByteArray path = QFile::encodeName(socketPath);
        REQUIRE(size_t(path.size()) < sizeof(address.sun_path));
        std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
        REQUIRE(::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        ::close(fd);
    }
    SECTION("a plain file")
    {
        QFile stale(socketPath);
        REQUIRE(stale.open(QIODevice::WriteOnly));
    }
    REQUIRE(QFileInfo::exists(socketPath));

    SingleInstance next(socketPath);
    const SingleInstance::StartResult result = next.start(LaunchRequest { }, 2000);
    REQUIRE(result.role == SingleInstance::Role::Primary);
    REQUIRE(result.error.isEmpty());
    REQUIRE(forwardFrom(socketPath, LaunchRequest { }).role == SingleInstance::Role::Forwarded);
}

TEST_CASE("SingleInstance: without a socket path explorer runs alone", "[single_instance]")
{
    TestApp::ensure();
    SingleInstance alone { QString() };
    const SingleInstance::StartResult result = alone.start(LaunchRequest { }, 100);
    REQUIRE(result.role == SingleInstance::Role::Primary);
    REQUIRE_FALSE(result.error.isEmpty());
}
