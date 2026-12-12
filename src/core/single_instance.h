#ifndef SINGLE_INSTANCE_H
#define SINGLE_INSTANCE_H

#include "launch_request.h"

#include <QObject>
#include <QString>

class QLocalServer;
class QLocalSocket;

/**
 * @brief One explorer per user: a second `explorer [--install ...|--settings]`
 * hands its request to the running one and exits.
 *
 * The running instance listens on a local socket, by default
 * <XDG_RUNTIME_DIR>/explorer-<uid>.socket (defaultSocketPath()), created with
 * QLocalServer::UserAccessOption, and serves only peers of its own uid
 * (SO_PEERCRED). Messages are LaunchRequests::encode()d and checked again
 * with LaunchRequests::decode() on this side; the answer is "ok" or
 * "error <text>". A lock file next to the socket makes "is one running? if
 * not, listen" atomic between two explorers started at once, and a socket
 * nobody answers on (left by a crashed explorer) is removed before listening.
 *
 * Memory: the server and its connections are Qt children of this object.
 */
class SingleInstance : public QObject
{
    Q_OBJECT

public:
    enum class Role
    {
        // No explorer was running: this one is, and receives requests.
        Primary,
        // The running explorer accepted the request: exit with 0.
        Forwarded,
        // The running explorer refused the request or did not answer: report
        // `error` and exit non-zero.
        Failed,
    };

    struct StartResult
    {
        Role role = Role::Primary;
        // Failed: why. Primary: set if requests cannot be received (explorer
        // still runs, as a lone instance).
        QString error;
    };

    explicit SingleInstance(QString socketPath = defaultSocketPath(), QObject* parent = nullptr);
    ~SingleInstance() override = default;

    // <runtime dir>/explorer-<uid>.socket.
    [[nodiscard]] static QString defaultSocketPath();

    // Hands `request` to a running explorer, or becomes the one that runs.
    // Blocks for at most about timeoutMs: called once at startup, before any
    // window exists, by a process that exits if the request was forwarded.
    [[nodiscard]] StartResult start(const LaunchRequest& request, int timeoutMs = 5000);

    // How long a connection may take to send its request.
    static constexpr int receiveTimeoutMs = 5000;

signals:
    // A valid request from another explorer process (Primary only).
    void requestReceived(const LaunchRequest& request);

private:
    // Forwarded or Failed, or Primary if nobody is listening.
    [[nodiscard]] StartResult forward(const LaunchRequest& request, int timeoutMs);
    [[nodiscard]] QString listen();
    void onNewConnection();
    void serve(QLocalSocket* socket);

    QString m_socketPath;
    QLocalServer* m_server = nullptr;
};

#endif  // SINGLE_INSTANCE_H
