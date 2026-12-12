#include "single_instance.h"

#include "../utils/logging.h"

#include <QDir>
#include <QElapsedTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>

#include <memory>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace
{

// The longest answer read: "ok" or "error <text>".
constexpr qsizetype maxReplySize = 4096;

// True if the peer runs as the same user (UserAccessOption already keeps
// others out; this does not rely on the socket file's mode alone).
bool isSameUser(const QLocalSocket* socket)
{
    struct ucred credentials { };
    socklen_t length = sizeof(credentials);
    const auto fd = static_cast<int>(socket->socketDescriptor());
    return fd >= 0 && ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &length) == 0
        && credentials.uid == ::getuid();
}

}  // namespace

SingleInstance::SingleInstance(QString socketPath, QObject* parent)
    : QObject(parent)
    , m_socketPath(std::move(socketPath))
{
}

QString SingleInstance::defaultSocketPath()
{
    // Per user and private (0700): $XDG_RUNTIME_DIR, or the directory Qt
    // creates for the user when it is unset. The uid also keeps the name
    // apart if a runtime directory were ever shared.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
    {
        return { };
    }
    return QDir(runtime).filePath(QStringLiteral("explorer-%1.socket").arg(::getuid()));
}

SingleInstance::StartResult SingleInstance::start(const LaunchRequest& request, int timeoutMs)
{
    if (m_socketPath.isEmpty())
    {
        return { Role::Primary, tr("no runtime directory for the instance socket") };
    }

    // Held while checking for a running explorer and, if there is none,
    // until this one listens: two explorers started at once never both
    // listen (the second's removeServer() would delete the first's socket).
    QLockFile lock(m_socketPath + QStringLiteral(".lock"));
    if (!lock.tryLock(timeoutMs))
    {
        return { Role::Failed, tr("another Explorer is starting; try again") };
    }

    StartResult result = forward(request, timeoutMs);
    if (result.role == Role::Primary)
    {
        result.error = listen();
    }
    return result;
}

SingleInstance::StartResult SingleInstance::forward(const LaunchRequest& request, int timeoutMs)
{
    QLocalSocket socket;
    socket.connectToServer(m_socketPath);
    if (!socket.waitForConnected(timeoutMs))
    {
        // No socket, or one nobody listens on (a crashed explorer's).
        spdlog::debug("No running Explorer ({})", socket.errorString().toStdString());
        return { Role::Primary, { } };
    }

    QElapsedTimer elapsed;
    elapsed.start();
    socket.write(LaunchRequests::encode(request));
    QByteArray reply;
    while (!reply.contains('\n'))
    {
        const auto remaining = static_cast<int>(timeoutMs - elapsed.elapsed());
        if (remaining <= 0 || reply.size() > maxReplySize
            || (socket.bytesToWrite() > 0 && !socket.waitForBytesWritten(remaining)))
        {
            return { Role::Failed, tr("the running Explorer did not answer") };
        }
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(remaining))
        {
            return { Role::Failed, tr("the running Explorer did not answer") };
        }
        reply += socket.read(maxReplySize);
    }

    const QString line = QString::fromUtf8(reply.left(reply.indexOf('\n')));
    if (line == QLatin1String("ok"))
    {
        return { Role::Forwarded, { } };
    }
    if (line.startsWith(QLatin1String("error ")))
    {
        return { Role::Failed, tr("the running Explorer refused the request: %1").arg(line.mid(6)) };
    }
    return { Role::Failed, tr("unexpected answer from the running Explorer") };
}

QString SingleInstance::listen()
{
    // Only reached when nobody answered on the socket: what is there is stale.
    QLocalServer::removeServer(m_socketPath);
    auto* server = new QLocalServer(this);
    server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!server->listen(m_socketPath))
    {
        const QString error = tr("cannot listen on %1: %2").arg(m_socketPath, server->errorString());
        delete server;
        return error;
    }
    m_server = server;
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstance::onNewConnection);
    spdlog::info("Listening for requests on {}", m_socketPath.toStdString());
    return { };
}

void SingleInstance::onNewConnection()
{
    while (QLocalSocket* socket = m_server->nextPendingConnection())
    {
        serve(socket);
    }
}

void SingleInstance::serve(QLocalSocket* socket)
{
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    if (!isSameUser(socket))
    {
        spdlog::warn("Ignoring a connection from another user");
        socket->abort();
        socket->deleteLater();
        return;
    }

    struct State
    {
        QByteArray data;
        bool answered = false;
    };
    auto state = std::make_shared<State>();

    // A peer that never finishes its message is dropped.
    QTimer::singleShot(receiveTimeoutMs,
                       socket,
                       [socket, state]()
                       {
                           if (!state->answered)
                           {
                               state->answered = true;
                               socket->abort();
                           }
                       });

    connect(socket,
            &QLocalSocket::readyRead,
            this,
            [this, socket, state]()
            {
                if (state->answered)
                {
                    socket->readAll();
                    return;
                }
                // At most one byte past the limit, which decode() rejects.
                state->data += socket->read(LaunchRequests::maxMessageSize + 1 - state->data.size());
                if (!LaunchRequests::isComplete(state->data) && state->data.size() <= LaunchRequests::maxMessageSize)
                {
                    return;
                }
                state->answered = true;
                const LaunchRequests::DecodeResult decoded = LaunchRequests::decode(state->data);
                socket->write(decoded.ok ? LaunchRequests::okReply() : LaunchRequests::errorReply(decoded.error));
                socket->disconnectFromServer();
                if (!decoded.ok)
                {
                    spdlog::warn("Refused a request from another Explorer: {}", decoded.error.toStdString());
                    return;
                }
                // Not from inside the socket's signal: receivers may open dialogs.
                const LaunchRequest request = decoded.request;
                QTimer::singleShot(0, this, [this, request]() { emit requestReceived(request); });
            });
}
