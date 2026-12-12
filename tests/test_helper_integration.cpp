// End-to-end test of explorer-helper, and of its clients HelperClient and
// PackageManager, on a private session bus.
//
// Run by CTest under dbus-run-session. This process plays three roles on
// that bus: a stub polkit authority (allow/deny/hold configurable; it checks
// the exact CheckAuthorization signature), the client that calls the helper,
// and a second client that must not see the first one's signals. The helper
// runs with --session-bus and fake pacman and pacman-key scripts that log
// their argv, so nothing here touches the host's pacman, its keyring, /etc or
// the system bus.
#include "../src/core/aur_backend.h"
#include "../src/core/aur_pipeline_backend.h"
#include "../src/core/helper_client.h"
#include "../src/core/helper_dbus.h"
#include "../src/core/helper_operations.h"
#include "../src/core/package_manager.h"
#include "../src/core/pacman_conf.h"
#include "fake_alpm_root.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusUnixFileDescriptor>
#include <QDBusVirtualObject>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <fcntl.h>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace
{

constexpr int waitTimeoutMs = 15000;

const QString stockPacmanConf = R"([options]
HoldPkg     = pacman glibc
Architecture = auto

[core]
Include = /etc/pacman.d/mirrorlist

[extra]
Include = /etc/pacman.d/mirrorlist

#[multilib]
#Include = /etc/pacman.d/mirrorlist
)";

// Logs each invocation's argv (one argument per line, between CALL and END)
// to $dir/calls, prints two lines, and behaves according to files in $dir:
// "hold" keeps it running until SIGINT or until the file is removed,
// "exitcode" sets the exit status, "progress" is printed first (pacman's
// progress bars). If stdout and stderr are a terminal, "terminal" records
// that and the locale. For -U it also records the staged files'
// checksums and their directory's mode.
const char fakePacmanTemplate[] = R"SH(#!/bin/bash
dir='@DIR@'
touch "$dir/running"
trap 'rm -f "$dir/running"' EXIT
{
    echo CALL
    printf '%s\n' "$@"
    echo END
} >> "$dir/calls"
if [ "$1" = "-U" ]; then
    seen=0
    for arg in "$@"; do
        if [ "$seen" = 1 ]; then
            echo "staged $(sha256sum < "$arg" | cut -d' ' -f1) $(stat -c %a "$(dirname "$arg")")" >> "$dir/staged"
        fi
        [ "$arg" = "--" ] && seen=1
    done
fi
trap 'echo interrupted; echo SIGINT >> "$dir/signals"; exit 130' INT
if [ -t 1 ] && [ -t 2 ]; then
    echo "terminal LC_ALL=$LC_ALL" > "$dir/terminal"
fi
[ -e "$dir/progress" ] && cat "$dir/progress"
echo "fake pacman: line 1"
echo "fake pacman: line 2"
for _ in $(seq 1 400); do
    [ -e "$dir/hold" ] || break
    sleep 0.05
done
if [ -e "$dir/exitcode" ]; then
    exit "$(cat "$dir/exitcode")"
fi
exit 0
)SH";

// Logs each invocation's argv like the fake pacman, to $dir/keycalls. For
// --finger it prints $dir/finger, or else gpg's listing of Chaotic-AUR's
// key; "keyexitcode" sets the exit status.
const char fakePacmanKeyTemplate[] = R"SH(#!/bin/bash
dir='@DIR@'
{
    echo CALL
    printf '%s\n' "$@"
    echo END
} >> "$dir/keycalls"
if [ "$1" = "--finger" ]; then
    if [ -e "$dir/finger" ]; then
        cat "$dir/finger"
    else
        echo 'pub   rsa2048 2018-10-20 [SC]'
        echo '      EF92 5EA6 0F33 D0CB 85C4  4AD1 3056 5138 87B7 8AEB'
        echo 'uid           [  full  ] Pedro Henrique Lara Campos <root@pedrohlc.com>'
    fi
fi
if [ -e "$dir/keyexitcode" ]; then
    exit "$(cat "$dir/keyexitcode")"
fi
exit 0
)SH";

// Spins the event loop until `done` or the timeout.
bool waitUntil(const std::function<bool()>& done, int timeoutMs = waitTimeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done())
    {
        if (timer.elapsed() > timeoutMs)
        {
            return false;
        }
        QEventLoop loop;
        QTimer::singleShot(10, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return true;
}

void writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    REQUIRE(file.write(data) == data.size());
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// ---------------------------------------------------------------------------
// Stub polkit authority
// ---------------------------------------------------------------------------

struct AuthorizationRequest
{
    QString signature;
    QString subjectKind;
    QString subjectName;
    QString actionId;
    uint flags = 0;
};

class PolkitStub : public QDBusVirtualObject
{
public:
    enum class Mode
    {
        Allow,
        Deny,
        Hold,  // keep the request until release()
    };

    Mode mode = Mode::Allow;
    QList<AuthorizationRequest> requests;

    QString introspect(const QString&) const override
    {
        return "<interface name=\"org.freedesktop.PolicyKit1.Authority\">"
               "<method name=\"CheckAuthorization\">"
               "<arg type=\"(sa{sv})\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>"
               "<arg type=\"a{ss}\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/>"
               "<arg type=\"s\" direction=\"in\"/><arg type=\"(bba{ss})\" direction=\"out\"/>"
               "</method></interface>";
    }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.interface() != "org.freedesktop.PolicyKit1.Authority" || message.member() != "CheckAuthorization")
        {
            return false;
        }

        AuthorizationRequest request;
        request.signature = message.signature();
        if (request.signature != "(sa{sv})sa{ss}us")
        {
            requests << request;
            connection.send(message.createErrorReply("org.freedesktop.DBus.Error.InvalidArgs",
                                                     "wrong signature " + request.signature));
            return true;
        }
        const QList<QVariant> args = message.arguments();
        const QDBusArgument subject = args[0].value<QDBusArgument>();
        QVariantMap details;
        subject.beginStructure();
        subject >> request.subjectKind >> details;
        subject.endStructure();
        request.subjectName = details.value("name").toString();
        request.actionId = args[1].toString();
        request.flags = args[3].toUInt();
        requests << request;

        if (mode == Mode::Hold)
        {
            m_held << message;
            return true;
        }
        answer(message, connection, mode == Mode::Allow);
        return true;
    }

    void release(const QDBusConnection& connection, bool allow)
    {
        for (const QDBusMessage& message : std::as_const(m_held))
        {
            answer(message, connection, allow);
        }
        m_held.clear();
    }

    qsizetype heldCount() const { return m_held.size(); }

private:
    static void answer(const QDBusMessage& message, const QDBusConnection& connection, bool allow)
    {
        QDBusArgument result;
        result.beginStructure();
        result << allow << false << QMap<QString, QString>();
        result.endStructure();
        QDBusMessage reply = message.createReply();
        reply << QVariant::fromValue(result);
        connection.send(reply);
    }

    QList<QDBusMessage> m_held;
};

// Stands in for systemd's Manager.GetUnit and the unit's Properties.GetAll,
// for one unit, on its own connection named org.freedesktop.systemd1.
class SystemdStub : public QDBusVirtualObject
{
public:
    SystemdStub(const QString& unit, const QString& activeState)
        : m_unit(unit)
        , m_activeState(activeState)
        , m_connection(QDBusConnection::connectToBus(QDBusConnection::SessionBus, "systemd-stub"))
    {
        REQUIRE(m_connection.isConnected());
        REQUIRE(m_connection.registerVirtualObject(managerPath, this, QDBusConnection::SubPath));
        REQUIRE(m_connection.registerService("org.freedesktop.systemd1"));
    }

    SystemdStub(const SystemdStub&) = delete;
    SystemdStub& operator=(const SystemdStub&) = delete;

    ~SystemdStub() override
    {
        m_connection.unregisterService("org.freedesktop.systemd1");
        m_connection.unregisterObject(managerPath, QDBusConnection::UnregisterTree);
        QDBusConnection::disconnectFromBus("systemd-stub");
    }

    QString introspect(const QString&) const override { return { }; }

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        if (message.path() == managerPath && message.member() == "GetUnit")
        {
            ++getUnitCalls;
            if (message.arguments().value(0).toString() != m_unit)
            {
                connection.send(message.createErrorReply("org.freedesktop.systemd1.NoSuchUnit", "not loaded"));
                return true;
            }
            connection.send(message.createReply(QVariant::fromValue(QDBusObjectPath(unitPath))));
            return true;
        }
        if (message.path() == unitPath && message.member() == "GetAll"
            && message.arguments().value(0).toString() == "org.freedesktop.systemd1.Unit")
        {
            const QVariantMap properties { { "ActiveState", m_activeState }, { "Id", m_unit } };
            connection.send(message.createReply(QVariant::fromValue(properties)));
            return true;
        }
        return false;
    }

    int getUnitCalls = 0;

private:
    static constexpr char managerPath[] = "/org/freedesktop/systemd1";
    static constexpr char unitPath[] = "/org/freedesktop/systemd1/unit/stub_2eservice";

    QString m_unit;
    QString m_activeState;
    QDBusConnection m_connection;
};

// ---------------------------------------------------------------------------
// Client side
// ---------------------------------------------------------------------------

struct OutputSignal
{
    QString operationId;
    QString line;
};

struct FinishedSignal
{
    QString operationId;
    bool success = false;
    QString message;
};

class SignalRecorder : public QObject
{
    Q_OBJECT

public:
    QList<OutputSignal> outputs;
    QList<FinishedSignal> finished;

public slots:
    void onOutput(const QString& operationId, const QString& line) { outputs << OutputSignal { operationId, line }; }
    void onFinished(const QString& operationId, bool success, const QString& message)
    {
        finished << FinishedSignal { operationId, success, message };
    }
};

class Client
{
public:
    explicit Client(const QString& name)
        : m_name(name)
        , m_connection(QDBusConnection::connectToBus(QDBusConnection::SessionBus, name))
    {
        REQUIRE(m_connection.isConnected());
        const QString service = HelperDBus::serviceName;
        const QString path = HelperDBus::objectPath;
        const QString iface = HelperDBus::interfaceName;
        REQUIRE(
            m_connection.connect(service, path, iface, "OperationOutput", &recorder, SLOT(onOutput(QString, QString))));
        REQUIRE(m_connection.connect(
            service, path, iface, "OperationFinished", &recorder, SLOT(onFinished(QString, bool, QString))));
    }

    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    ~Client() { QDBusConnection::disconnectFromBus(m_name); }

    QDBusConnection& connection() { return m_connection; }
    QString uniqueName() const { return m_connection.baseService(); }

    // Starts a call; the reply arrives while the caller spins the event loop.
    QDBusPendingCall callAsync(const QString& method, const QVariantList& args = { })
    {
        QDBusMessage message = QDBusMessage::createMethodCall(
            HelperDBus::serviceName, HelperDBus::objectPath, HelperDBus::interfaceName, method);
        message.setArguments(args);
        return m_connection.asyncCall(message, waitTimeoutMs);
    }

    QDBusMessage call(const QString& method, const QVariantList& args = { })
    {
        QDBusPendingCall pending = callAsync(method, args);
        REQUIRE(waitUntil([&pending]() { return pending.isFinished(); }));
        return pending.reply();
    }

    // Calls a method that starts an operation and returns its id.
    QString start(const QString& method, const QVariantList& args = { })
    {
        const QDBusMessage reply = call(method, args);
        INFO(reply.errorName().toStdString() << ": " << reply.errorMessage().toStdString());
        REQUIRE(reply.type() == QDBusMessage::ReplyMessage);
        REQUIRE(reply.arguments().size() == 1);
        const QString id = reply.arguments().first().toString();
        REQUIRE_FALSE(id.isEmpty());
        return id;
    }

    FinishedSignal waitFinished(const QString& operationId)
    {
        const auto find = [this, &operationId]() -> const FinishedSignal*
        {
            for (const FinishedSignal& signal : recorder.finished)
            {
                if (signal.operationId == operationId)
                {
                    return &signal;
                }
            }
            return nullptr;
        };
        REQUIRE(waitUntil([&find]() { return find() != nullptr; }));
        return *find();
    }

    QStringList outputLines(const QString& operationId) const
    {
        QStringList lines;
        for (const OutputSignal& signal : recorder.outputs)
        {
            if (signal.operationId == operationId)
            {
                lines << signal.line;
            }
        }
        return lines;
    }

    SignalRecorder recorder;

private:
    QString m_name;
    QDBusConnection m_connection;
};

QString errorName(const QDBusMessage& reply)
{
    return reply.type() == QDBusMessage::ErrorMessage ? reply.errorName() : QString("<no error>");
}

// ---------------------------------------------------------------------------
// Fixture: stub polkit + helper + two clients
// ---------------------------------------------------------------------------

class HelperFixture
{
public:
    HelperFixture()
    {
        REQUIRE(m_dir.isValid());
        REQUIRE(QDir().mkpath(path("db")));
        REQUIRE(QDir().mkpath(path("proc")));
        writeFile(path("pacman.conf"), stockPacmanConf.toUtf8());
        REQUIRE(::chmod(QFile::encodeName(path("pacman.conf")).constData(), 0600) == 0);

        QByteArray script = fakePacmanTemplate;
        script.replace("@DIR@", QFile::encodeName(m_dir.path()));
        writeFile(path("fake-pacman"), script);
        REQUIRE(QFile::setPermissions(path("fake-pacman"), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        QByteArray keyScript = fakePacmanKeyTemplate;
        keyScript.replace("@DIR@", QFile::encodeName(m_dir.path()));
        writeFile(path("fake-pacman-key"), keyScript);
        REQUIRE(QFile::setPermissions(path("fake-pacman-key"), QFileDevice::ReadOwner | QFileDevice::ExeOwner));

        static int counter = 0;
        m_polkitName = QString("polkit-stub-%1").arg(++counter);
        m_polkitConnection = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_polkitName);
        REQUIRE(m_polkitConnection.isConnected());
        REQUIRE(m_polkitConnection.registerVirtualObject("/org/freedesktop/PolicyKit1/Authority", &polkit));
        REQUIRE(m_polkitConnection.registerService("org.freedesktop.PolicyKit1"));

        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("EXPLORER_HELPER_PACMAN", path("fake-pacman"));
        env.insert("EXPLORER_HELPER_PACMAN_KEY", path("fake-pacman-key"));
        env.insert("EXPLORER_HELPER_PACMAN_CONF", path("pacman.conf"));
        env.insert("EXPLORER_HELPER_DBPATH", path("db"));
        env.insert("EXPLORER_HELPER_STAGING_DIR", path("staging"));
        env.insert("EXPLORER_HELPER_PROC_ROOT", path("proc"));
        m_helper.setProcessEnvironment(env);
        m_helper.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        m_helper.start(EXPLORER_HELPER_BINARY, { "--session-bus" });
        REQUIRE(m_helper.waitForStarted());
        REQUIRE(waitUntil(
            [this]()
            {
                return m_polkitConnection.interface()->isServiceRegistered(HelperDBus::serviceName).value()
                    || m_helper.state() == QProcess::NotRunning;
            }));
        REQUIRE(m_helper.state() == QProcess::Running);

        client = std::make_unique<Client>(QString("client-a-%1").arg(counter));
        other = std::make_unique<Client>(QString("client-b-%1").arg(counter));
    }

    HelperFixture(const HelperFixture&) = delete;
    HelperFixture& operator=(const HelperFixture&) = delete;

    ~HelperFixture()
    {
        QFile::remove(path("hold"));  // lets a held fake pacman exit
        polkit.release(m_polkitConnection, false);
        client.reset();
        other.reset();
        if (m_helper.state() != QProcess::NotRunning)
        {
            m_helper.terminate();
            if (!m_helper.waitForFinished(5000))
            {
                m_helper.kill();
                m_helper.waitForFinished(5000);
            }
        }
        m_polkitConnection.unregisterService("org.freedesktop.PolicyKit1");
        m_polkitConnection.unregisterObject("/org/freedesktop/PolicyKit1/Authority");
        QDBusConnection::disconnectFromBus(m_polkitName);
        // Wait for a fake pacman still sleeping (it exits once "hold" is gone).
        waitUntil([this]() { return !QFile::exists(path("running")); }, 5000);
    }

    QString path(const QString& name) const { return m_dir.filePath(name); }

    // Each fake pacman invocation's argv.
    QList<QStringList> pacmanCalls() const { return calls("calls"); }
    // Each fake pacman-key invocation's argv.
    QList<QStringList> pacmanKeyCalls() const { return calls("keycalls"); }

    QList<QStringList> calls(const QString& log) const
    {
        QList<QStringList> calls;
        const QStringList lines = QString::fromUtf8(readFile(path(log))).split('\n');
        QStringList current;
        bool inCall = false;
        for (const QString& line : lines)
        {
            if (line == "CALL")
            {
                current.clear();
                inCall = true;
            }
            else if (line == "END" && inCall)
            {
                calls << current;
                inCall = false;
            }
            else if (inCall)
            {
                current << line;
            }
        }
        return calls;
    }

    QDBusConnection& polkitConnection() { return m_polkitConnection; }
    QProcess& helper() { return m_helper; }

    PolkitStub polkit;
    std::unique_ptr<Client> client;
    std::unique_ptr<Client> other;

private:
    QTemporaryDir m_dir;
    QString m_polkitName;
    QDBusConnection m_polkitConnection { QString() };
    QProcess m_helper;
};

QVariant names(const QStringList& list)
{
    return QVariant(list);
}

// Builds a real package as the current user (makepkg without -s, nothing is
// installed), or a minimal one with bsdtar if makepkg is unavailable.
QString buildPackage(const QString& dir)
{
    REQUIRE(QDir().mkpath(dir + "/out"));
    writeFile(dir + "/PKGBUILD",
              "pkgname=explorer-itest-pkg\npkgver=1.0\npkgrel=1\npkgdesc='explorer-helper test package'\n"
              "arch=(any)\nlicense=(MIT)\n"
              "package() {\n    install -Dm644 /dev/null \"$pkgdir/usr/share/explorer-itest-pkg/empty\"\n}\n");
    QProcess makepkg;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PKGDEST", dir + "/out");
    env.insert("BUILDDIR", dir + "/build");
    env.insert("SRCDEST", dir + "/src");
    env.insert("LOGDEST", dir + "/log");
    makepkg.setProcessEnvironment(env);
    makepkg.setWorkingDirectory(dir);
    makepkg.setProcessChannelMode(QProcess::MergedChannels);
    makepkg.start("makepkg", { "--nodeps", "--noconfirm", "--noprogressbar" });
    if (makepkg.waitForStarted() && makepkg.waitForFinished(60000) && makepkg.exitStatus() == QProcess::NormalExit
        && makepkg.exitCode() == 0)
    {
        const QStringList built = QDir(dir + "/out").entryList({ "explorer-itest-pkg-1.0-1-any.pkg.tar*" });
        if (!built.isEmpty())
        {
            return dir + "/out/" + built.first();
        }
    }
    WARN("makepkg failed, using a bsdtar-made package: " << makepkg.readAll().toStdString());

    const QString root = dir + "/root";
    REQUIRE(QDir().mkpath(root + "/usr/share/explorer-itest-pkg"));
    writeFile(root + "/usr/share/explorer-itest-pkg/empty", "");
    writeFile(root + "/.PKGINFO",
              "pkgname = explorer-itest-pkg\npkgbase = explorer-itest-pkg\npkgver = 1.0-1\npkgdesc = test\n"
              "arch = any\nbuilddate = 1\npackager = Unknown\nsize = 0\n");
    QProcess tar;
    tar.setWorkingDirectory(root);
    tar.start("bsdtar", { "-cf", dir + "/out/explorer-itest-pkg-1.0-1-any.pkg.tar", ".PKGINFO", "usr" });
    REQUIRE(tar.waitForFinished());
    REQUIRE(tar.exitCode() == 0);
    return dir + "/out/explorer-itest-pkg-1.0-1-any.pkg.tar";
}

QVariant fdList(const QList<int>& fds)
{
    QList<QDBusUnixFileDescriptor> list;
    for (const int fd : fds)
    {
        list << QDBusUnixFileDescriptor(fd);  // dups the fd
    }
    return QVariant::fromValue(list);
}

QString sha256(const QString& path)
{
    return QString::fromLatin1(QCryptographicHash::hash(readFile(path), QCryptographicHash::Sha256).toHex());
}

}  // namespace

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

TEST_CASE("Authorized Install runs pacman -S -- name and signals only its caller", "[integration]")
{
    HelperFixture f;
    const QString id = f.client->start("Install", { names({ "vim" }), false });

    const FinishedSignal finished = f.client->waitFinished(id);
    REQUIRE(finished.success);
    REQUIRE(finished.message.isEmpty());
    REQUIRE(f.client->outputLines(id) == QStringList { "fake pacman: line 1", "fake pacman: line 2" });
    REQUIRE(f.pacmanCalls() == QList<QStringList> { { "-S", "--noconfirm", "--needed", "--", "vim" } });

    REQUIRE(f.polkit.requests.size() == 1);
    const AuthorizationRequest& auth = f.polkit.requests.first();
    REQUIRE(auth.signature == "(sa{sv})sa{ss}us");
    REQUIRE(auth.subjectKind == "system-bus-name");
    REQUIRE(auth.subjectName == f.client->uniqueName());
    REQUIRE(auth.actionId == HelperDBus::actionManagePackages);
    REQUIRE(auth.flags == 1);

    // Give stray broadcasts time to arrive, then check the other client got none.
    waitUntil([]() { return false; }, 300);
    REQUIRE(f.other->recorder.outputs.isEmpty());
    REQUIRE(f.other->recorder.finished.isEmpty());

    const QString deps = f.client->start("Install", { names({ "a", "b" }), true });
    REQUIRE(f.client->waitFinished(deps).success);
    REQUIRE(f.pacmanCalls().last() == QStringList { "-S", "--noconfirm", "--needed", "--asdeps", "--", "a", "b" });
}

TEST_CASE("Unauthorized calls get NotAuthorized and run nothing", "[integration]")
{
    HelperFixture f;
    f.polkit.mode = PolkitStub::Mode::Deny;

    REQUIRE(errorName(f.client->call("Install", { names({ "vim" }), false })) == HelperDBus::errorNotAuthorized);
    REQUIRE(errorName(f.client->call("Upgrade")) == HelperDBus::errorNotAuthorized);
    REQUIRE(errorName(f.client->call("SetRepositoryEnabled", { "multilib", true })) == HelperDBus::errorNotAuthorized);
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionConfigureRepositories);
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(readFile(f.path("pacman.conf")) == stockPacmanConf.toUtf8());
}

TEST_CASE("Invalid arguments are rejected before polkit is asked", "[integration]")
{
    HelperFixture f;
    REQUIRE(errorName(f.client->call("Install", { names({ "--config=x" }), false }))
            == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("Install", { names({ }), false })) == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("Remove", { names({ "ok", "-Rdd" }), false }))
            == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("SetRepositoryEnabled", { "core", false })) == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("Cancel", { "no-such-id" })) == HelperDBus::errorInvalidArgument);

    int pipeFds[2];
    REQUIRE(::pipe(pipeFds) == 0);
    const QDBusMessage pipeReply = f.client->call("InstallBuilt", { fdList({ pipeFds[0] }), false });
    ::close(pipeFds[0]);
    ::close(pipeFds[1]);
    REQUIRE(errorName(pipeReply) == HelperDBus::errorInvalidArgument);

    REQUIRE(f.polkit.requests.isEmpty());
    REQUIRE(f.pacmanCalls().isEmpty());
}

TEST_CASE("Remove uses -Rs by default and -Rdd only when forced", "[integration]")
{
    HelperFixture f;
    REQUIRE(f.client->waitFinished(f.client->start("Remove", { names({ "vlc" }), false })).success);
    REQUIRE(f.client->waitFinished(f.client->start("Remove", { names({ "vlc" }), true })).success);
    REQUIRE(f.client->waitFinished(f.client->start("Upgrade")).success);
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> { { "-Rs", "--noconfirm", "--", "vlc" },
                                    { "-Rdd", "--noconfirm", "--", "vlc" },
                                    { "-Syu", "--noconfirm" } });
}

TEST_CASE("A failing pacman reports the output tail", "[integration]")
{
    HelperFixture f;
    writeFile(f.path("exitcode"), "1\n");
    const FinishedSignal finished = f.client->waitFinished(f.client->start("Install", { names({ "vim" }), false }));
    REQUIRE_FALSE(finished.success);
    REQUIRE(finished.message.contains("fake pacman: line 2"));
    REQUIRE(finished.message.contains("exited with code 1"));
}

TEST_CASE("RefreshKeyring updates archlinux-keyring, then the whole system", "[integration]")
{
    HelperFixture f;
    const QString id = f.client->start("RefreshKeyring");
    const FinishedSignal finished = f.client->waitFinished(id);
    REQUIRE(finished.success);
    REQUIRE(
        f.pacmanCalls()
        == QList<QStringList> { { "-Sy", "--needed", "--noconfirm", "archlinux-keyring" }, { "-Su", "--noconfirm" } });
    // Both runs' output belongs to the one operation.
    REQUIRE(f.client->outputLines(id).size() == 4);
    REQUIRE(f.polkit.requests.size() == 1);
    REQUIRE(f.polkit.requests.first().actionId == HelperDBus::actionManagePackages);

    SECTION("the system upgrade never runs when the keyring update fails")
    {
        writeFile(f.path("exitcode"), "1\n");
        const FinishedSignal failed = f.client->waitFinished(f.client->start("RefreshKeyring"));
        REQUIRE_FALSE(failed.success);
        REQUIRE(failed.message.contains("pacman exited with code 1"));
        REQUIRE(f.pacmanCalls().size() == 3);
        REQUIRE(f.pacmanCalls().last() == QStringList { "-Sy", "--needed", "--noconfirm", "archlinux-keyring" });
    }
    SECTION("refused without authorization, and busy while another operation runs")
    {
        writeFile(f.path("hold"), "");
        const QString held = f.client->start("Install", { names({ "vim" }), false });
        REQUIRE(errorName(f.client->call("RefreshKeyring")) == HelperDBus::errorBusy);
        QFile::remove(f.path("hold"));
        REQUIRE(f.client->waitFinished(held).success);

        f.polkit.mode = PolkitStub::Mode::Deny;
        REQUIRE(errorName(f.client->call("RefreshKeyring")) == HelperDBus::errorNotAuthorized);
        REQUIRE(f.pacmanCalls().size() == 3);
    }
}

TEST_CASE("One operation at a time; Cancel sends SIGINT for the owner only", "[integration]")
{
    HelperFixture f;
    writeFile(f.path("hold"), "");
    const QString id = f.client->start("Install", { names({ "vim" }), false });
    REQUIRE(waitUntil([&f, &id]() { return f.client->outputLines(id).size() == 2; }));

    REQUIRE(errorName(f.client->call("Install", { names({ "emacs" }), false })) == HelperDBus::errorBusy);
    REQUIRE(errorName(f.other->call("Upgrade")) == HelperDBus::errorBusy);
    REQUIRE(errorName(f.client->call("RemoveStaleLock")) == HelperDBus::errorBusy);
    REQUIRE(errorName(f.other->call("Cancel", { id })) == HelperDBus::errorNotAuthorized);
    REQUIRE(f.pacmanCalls().size() == 1);

    const QDBusMessage cancel = f.client->call("Cancel", { id });
    REQUIRE(cancel.type() == QDBusMessage::ReplyMessage);
    const FinishedSignal finished = f.client->waitFinished(id);
    REQUIRE_FALSE(finished.success);
    REQUIRE(finished.message.contains("interrupted"));
    REQUIRE(finished.message.contains("cancelled"));
    REQUIRE(readFile(f.path("signals")) == "SIGINT\n");

    // Free again afterwards.
    QFile::remove(f.path("hold"));
    REQUIRE(f.client->waitFinished(f.client->start("Install", { names({ "emacs" }), false })).success);
}

TEST_CASE("The helper keeps serving while polkit is waiting for the user", "[integration]")
{
    HelperFixture f;
    f.polkit.mode = PolkitStub::Mode::Hold;
    QDBusPendingCall install = f.client->callAsync("Install", { names({ "vim" }), false });
    REQUIRE(waitUntil([&f]() { return f.polkit.heldCount() == 1; }));

    // Answered at once although the first call is still waiting for polkit.
    REQUIRE(errorName(f.other->call("Install", { names({ "--bad" }), false })) == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.other->call("Cancel", { "no-such-id" })) == HelperDBus::errorInvalidArgument);
    REQUIRE_FALSE(install.isFinished());

    f.polkit.release(f.polkitConnection(), true);
    REQUIRE(waitUntil([&install]() { return install.isFinished(); }));
    REQUIRE(install.reply().type() == QDBusMessage::ReplyMessage);
    REQUIRE(f.client->waitFinished(install.reply().arguments().first().toString()).success);
}

TEST_CASE("SetRepositoryEnabled rewrites pacman.conf atomically with a backup", "[integration]")
{
    HelperFixture f;
    const QString conf = f.path("pacman.conf");

    const QString id = f.client->start("SetRepositoryEnabled", { "multilib", true });
    REQUIRE(f.client->waitFinished(id).success);
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionConfigureRepositories);
    REQUIRE(PacmanConf::isMultilibEnabled(QString::fromUtf8(readFile(conf))));
    REQUIRE(readFile(conf + ".bak") == stockPacmanConf.toUtf8());
    REQUIRE(QFileInfo(conf).permissions().testFlag(QFileDevice::ReadOther));
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(QDir(f.path("")).entryList({ ".pacman.conf.*" }, QDir::Files | QDir::Hidden).isEmpty());

    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "multilib", false })).success);
    REQUIRE(readFile(conf) == stockPacmanConf.toUtf8());

    // ALG's repositories get fixed sections appended, without running pacman.
    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "alg-repo", true })).success);
    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "alg-settings", true })).success);
    const QString algSections = "\n[alg-repo]\nSigLevel = Optional TrustedOnly\n"
                                "Server = https://arch-linux-gui.github.io/$repo/$arch\n"
                                "\n[alg-settings]\nSigLevel = Optional TrustedOnly\n"
                                "Server = https://arch-linux-gui.github.io/$repo/$arch\n";
    REQUIRE(readFile(conf) == (stockPacmanConf + algSections).toUtf8());
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "alg-settings", false })).success);
    REQUIRE_FALSE(PacmanConf::isRepositoryEnabled(QString::fromUtf8(readFile(conf)), "alg-settings"));
    REQUIRE(PacmanConf::isRepositoryEnabled(QString::fromUtf8(readFile(conf)), "alg-repo"));

    REQUIRE(f.pacmanKeyCalls().isEmpty());
}

TEST_CASE("Enabling chaotic-aur follows Chaotic-AUR's setup, on every run", "[integration]")
{
    HelperFixture f;
    const QString conf = f.path("pacman.conf");
    const QString key = "EF925EA60F33D0CB85C44AD13056513887B78AEB";
    const QList<QStringList> keySteps { { "--recv-keys", key, "--keyserver", "keyserver.ubuntu.com" },
                                        { "--finger", key },
                                        { "--lsign-key", key } };
    const QStringList install { "-U",
                                "--needed",
                                "--noconfirm",
                                "--",
                                "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-keyring.pkg.tar.zst",
                                "https://cdn-mirror.chaotic.cx/chaotic-aur/chaotic-mirrorlist.pkg.tar.zst" };

    // Needs no other repository: key, keyring and mirrorlist come from
    // Chaotic-AUR itself, then the section is appended.
    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", true })).success);
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionConfigureRepositories);
    REQUIRE(f.pacmanKeyCalls() == keySteps);
    REQUIRE(f.pacmanCalls() == QList<QStringList> { install });
    REQUIRE(readFile(conf)
            == (stockPacmanConf + "\n[chaotic-aur]\nInclude = /etc/pacman.d/chaotic-mirrorlist\n").toUtf8());

    // Already enabled: the key is set up again (the keyring may be new).
    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", true })).success);
    REQUIRE(f.pacmanKeyCalls() == keySteps + keySteps);
    REQUIRE(f.pacmanCalls() == QList<QStringList> { install, install });

    REQUIRE(f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", false })).success);
    REQUIRE(f.pacmanKeyCalls().size() == 6);
    const QByteArray disabled = readFile(conf);
    REQUIRE_FALSE(PacmanConf::isChaoticAurEnabled(QString::fromUtf8(disabled)));

    SECTION("an unreachable keyserver stops the setup before anything is signed or installed")
    {
        writeFile(f.path("keyexitcode"), "2\n");
        const FinishedSignal finished
            = f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", true }));
        REQUIRE_FALSE(finished.success);
        REQUIRE(finished.message.contains("pacman-key exited with code 2"));
        REQUIRE(finished.message.contains("Could not receive the Chaotic-AUR key"));
        REQUIRE(f.pacmanKeyCalls().size() == 7);
        REQUIRE(f.pacmanKeyCalls().last().first() == "--recv-keys");
        REQUIRE(f.pacmanCalls().size() == 2);
        REQUIRE(readFile(conf) == disabled);
    }

    SECTION("a key with another fingerprint is never signed")
    {
        writeFile(f.path("finger"),
                  "pub   rsa2048 2024-01-01 [SC]\n"
                  "      0000 0000 0000 0000 0000  0000 3056 5138 87B7 8AEB\n");
        const FinishedSignal finished
            = f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", true }));
        REQUIRE_FALSE(finished.success);
        REQUIRE(finished.message.contains("does not have the Chaotic-AUR fingerprint"));
        REQUIRE(f.pacmanKeyCalls().size() == 8);
        REQUIRE(f.pacmanKeyCalls().last().first() == "--finger");
        REQUIRE(f.pacmanCalls().size() == 2);
        REQUIRE(readFile(conf) == disabled);
    }

    SECTION("a failed keyring install leaves pacman.conf alone")
    {
        writeFile(f.path("exitcode"), "1\n");
        const FinishedSignal finished
            = f.client->waitFinished(f.client->start("SetRepositoryEnabled", { "chaotic-aur", true }));
        REQUIRE_FALSE(finished.success);
        REQUIRE(finished.message.contains("pacman exited with code 1"));
        REQUIRE(finished.message.contains("Could not install chaotic-keyring and chaotic-mirrorlist"));
        REQUIRE(f.pacmanKeyCalls().size() == 9);
        REQUIRE(f.pacmanCalls().size() == 3);
        REQUIRE(readFile(conf) == disabled);
    }
}

TEST_CASE("InstallBuilt stages a real package privately and installs it with -U", "[integration]")
{
    HelperFixture f;
    const QString package = buildPackage(f.path("build"));
    const int fd = ::open(QFile::encodeName(package).constData(), O_RDONLY | O_CLOEXEC);
    REQUIRE(fd >= 0);
    const QString id = f.client->start("InstallBuilt", { fdList({ fd }), true });
    ::close(fd);

    const FinishedSignal finished = f.client->waitFinished(id);
    INFO(finished.message.toStdString());
    REQUIRE(finished.success);

    const QList<QStringList> calls = f.pacmanCalls();
    REQUIRE(calls.size() == 1);
    const QStringList& argv = calls.first();
    REQUIRE(argv.size() == 5);
    REQUIRE(argv.mid(0, 4) == QStringList { "-U", "--noconfirm", "--asdeps", "--" });
    REQUIRE(argv[4].startsWith(f.path("staging") + "/"));
    REQUIRE_FALSE(argv[4].startsWith(QFileInfo(package).path()));
    // pacman saw a byte-identical copy in a 0700 directory, removed afterwards.
    REQUIRE(readFile(f.path("staged")) == QString("staged %1 700\n").arg(sha256(package)).toUtf8());
    REQUIRE_FALSE(QFileInfo::exists(QFileInfo(argv[4]).path()));
    REQUIRE(QDir(f.path("staging")).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
}

TEST_CASE("InstallBuilt rejects files that are not packages", "[integration]")
{
    HelperFixture f;
    writeFile(f.path("garbage.pkg.tar.zst"), "this is not a package\n");
    const int fd = ::open(QFile::encodeName(f.path("garbage.pkg.tar.zst")).constData(), O_RDONLY | O_CLOEXEC);
    REQUIRE(fd >= 0);
    const QString id = f.client->start("InstallBuilt", { fdList({ fd }), false });
    ::close(fd);

    const FinishedSignal finished = f.client->waitFinished(id);
    REQUIRE_FALSE(finished.success);
    REQUIRE(finished.message.contains("not a valid package"));
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(QDir(f.path("staging")).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
}

TEST_CASE("RemoveStaleLock only removes the lock when no pacman runs", "[integration]")
{
    HelperFixture f;
    const QString lock = f.path("db/db.lck");

    REQUIRE(f.client->call("RemoveStaleLock").arguments() == QVariantList { false });  // no lock

    writeFile(lock, "");
    REQUIRE(QDir().mkpath(f.path("proc/4242")));
    writeFile(f.path("proc/4242/comm"), "pacman\n");
    REQUIRE(f.client->call("RemoveStaleLock").arguments() == QVariantList { false });
    REQUIRE(QFile::exists(lock));

    QDir(f.path("proc/4242")).removeRecursively();
    REQUIRE(f.client->call("RemoveStaleLock").arguments() == QVariantList { true });
    REQUIRE_FALSE(QFile::exists(lock));
}

TEST_CASE("InitializeKeyring runs pacman-key --init, then --populate", "[integration]")
{
    HelperFixture f;
    const QString id = f.client->start("InitializeKeyring");
    const FinishedSignal finished = f.client->waitFinished(id);
    INFO(finished.message.toStdString());
    REQUIRE(finished.success);
    REQUIRE(f.pacmanKeyCalls() == QList<QStringList> { { "--init" }, { "--populate" } });
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(f.polkit.requests.size() == 1);
    REQUIRE(f.polkit.requests.first().actionId == HelperDBus::actionManagePackages);

    SECTION("a failed --init stops before --populate")
    {
        writeFile(f.path("keyexitcode"), "1");
        const QString failedId = f.client->start("InitializeKeyring");
        const FinishedSignal failed = f.client->waitFinished(failedId);
        REQUIRE_FALSE(failed.success);
        REQUIRE(failed.message.contains("pacman-key --init failed"));
        REQUIRE(f.pacmanKeyCalls().size() == 3);
        REQUIRE(f.pacmanKeyCalls().last() == QStringList { "--init" });
    }
}

TEST_CASE("InitializeKeyring is refused while db.lck exists or pacman-init.service runs", "[integration]")
{
    HelperFixture f;

    SECTION("lock")
    {
        writeFile(f.path("db/db.lck"), "");
        const QDBusMessage reply = f.client->call("InitializeKeyring");
        REQUIRE(errorName(reply) == HelperDBus::errorFailed);
        REQUIRE(reply.errorMessage().contains("locked"));
        REQUIRE(f.pacmanKeyCalls().isEmpty());
    }

    SECTION("pacman-init.service starting")
    {
        SystemdStub systemd("pacman-init.service", "activating");
        const QDBusMessage reply = f.client->call("InitializeKeyring");
        REQUIRE(errorName(reply) == HelperDBus::errorFailed);
        REQUIRE(reply.errorMessage().contains("pacman-init.service"));
        REQUIRE(systemd.getUnitCalls == 1);
        REQUIRE(f.pacmanKeyCalls().isEmpty());
    }

    SECTION("pacman-init.service finished")
    {
        SystemdStub systemd("pacman-init.service", "active");
        const QString id = f.client->start("InitializeKeyring");
        REQUIRE(f.client->waitFinished(id).success);
        REQUIRE(systemd.getUnitCalls == 1);
        REQUIRE(f.pacmanKeyCalls().size() == 2);
    }
}

TEST_CASE("The helper exits when idle", "[integration]")
{
    // A separate instance with a short idle timeout: nothing else may own the
    // name, so this test starts its own helper without the fixture.
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QProcess helper;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("EXPLORER_HELPER_IDLE_TIMEOUT_MS", "300");
    env.insert("EXPLORER_HELPER_PACMAN", dir.filePath("none"));
    env.insert("EXPLORER_HELPER_PACMAN_CONF", dir.filePath("pacman.conf"));
    helper.setProcessEnvironment(env);
    helper.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    helper.start(EXPLORER_HELPER_BINARY, { "--session-bus" });
    REQUIRE(helper.waitForStarted());
    const bool exited = waitUntil([&helper]() { return helper.state() == QProcess::NotRunning; }, 10000);
    if (!exited)
    {
        helper.kill();
        helper.waitForFinished();
    }
    REQUIRE(exited);
    REQUIRE(helper.exitStatus() == QProcess::NormalExit);
    REQUIRE(helper.exitCode() == 0);
}

// ---------------------------------------------------------------------------
// HelperClient (core/helper_client.h) against the real helper
// ---------------------------------------------------------------------------

namespace
{

// Records everything a HelperClient emits.
struct ClientEvents
{
    explicit ClientEvents(HelperClient& client)
    {
        QObject::connect(&client,
                         &HelperClient::operationStarted,
                         &context,
                         [this](HelperClient::RequestId request, const QString& id) { started[request] = id; });
        QObject::connect(&client,
                         &HelperClient::operationOutput,
                         &context,
                         [this](const QString& id, const QString& line) { outputs << OutputSignal { id, line }; });
        QObject::connect(&client,
                         &HelperClient::operationFinished,
                         &context,
                         [this](const QString& id, bool success, const QString& message)
                         { finished << FinishedSignal { id, success, message }; });
        QObject::connect(&client,
                         &HelperClient::requestFailed,
                         &context,
                         [this](HelperClient::RequestId request, HelperClient::RequestError error, const QString& text)
                         {
                             failed[request] = error;
                             failureText[request] = text;
                         });
        QObject::connect(&client,
                         &HelperClient::cancelAccepted,
                         &context,
                         [this](HelperClient::RequestId request) { cancelled << request; });
        QObject::connect(&client,
                         &HelperClient::staleLockChecked,
                         &context,
                         [this](HelperClient::RequestId request, bool removed) { lockResults[request] = removed; });
    }

    QString waitStarted(HelperClient::RequestId request)
    {
        REQUIRE(waitUntil([this, request]() { return started.contains(request) || failed.contains(request); }));
        INFO(failureText.value(request).toStdString());
        REQUIRE(started.contains(request));
        return started.value(request);
    }

    HelperClient::RequestError waitFailed(HelperClient::RequestId request)
    {
        REQUIRE(waitUntil([this, request]() { return started.contains(request) || failed.contains(request); }));
        REQUIRE(failed.contains(request));
        return failed.value(request);
    }

    FinishedSignal waitFinished(const QString& id)
    {
        const auto find = [this, &id]() -> const FinishedSignal*
        {
            for (const FinishedSignal& signal : finished)
            {
                if (signal.operationId == id)
                {
                    return &signal;
                }
            }
            return nullptr;
        };
        REQUIRE(waitUntil([&find]() { return find() != nullptr; }));
        return *find();
    }

    QStringList lines(const QString& id) const
    {
        QStringList result;
        for (const OutputSignal& signal : outputs)
        {
            if (signal.operationId == id)
            {
                result << signal.line;
            }
        }
        return result;
    }

    QObject context;
    QHash<HelperClient::RequestId, QString> started;
    QList<OutputSignal> outputs;
    QList<FinishedSignal> finished;
    QHash<HelperClient::RequestId, HelperClient::RequestError> failed;
    QHash<HelperClient::RequestId, QString> failureText;
    QList<HelperClient::RequestId> cancelled;
    QHash<HelperClient::RequestId, bool> lockResults;
};

}  // namespace

TEST_CASE("HelperClient: no helper on the bus means not installed", "[integration][helper_client]")
{
    // No activation file on this private bus, as on a system without the
    // helper installed: the bus answers ServiceUnknown.
    QDBusConnection bus = QDBusConnection::sessionBus();
    REQUIRE(waitUntil([&bus]() { return !bus.interface()->isServiceRegistered(HelperDBus::serviceName).value(); }));

    HelperClient client(bus);
    ClientEvents events(client);
    const auto request = client.install({ "vim" });
    REQUIRE(events.waitFailed(request) == HelperClient::RequestError::NotInstalled);
    REQUIRE(events.failureText.value(request).contains("explorer-helper is not installed"));
}

TEST_CASE("HelperClient: EXPLORER_HELPER_BUS selects the session bus", "[integration][helper_client]")
{
    CHECK(HelperClient::defaultConnection().name() == QDBusConnection::sessionBus().name());
    qunsetenv("EXPLORER_HELPER_BUS");
    CHECK(HelperClient::defaultConnection().name() == QDBusConnection::systemBus().name());
    qputenv("EXPLORER_HELPER_BUS", "session");
}

TEST_CASE("UpgradeAndInstall runs one pacman -Syu --needed -- names transaction", "[integration]")
{
    HelperFixture f;
    REQUIRE(errorName(f.client->call("UpgradeAndInstall", { names({ "--config=x" }) }))
            == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("UpgradeAndInstall", { names({ }) })) == HelperDBus::errorInvalidArgument);

    HelperClient client(f.client->connection());
    ClientEvents events(client);
    REQUIRE(events.waitFinished(events.waitStarted(client.upgradeAndInstall({ "vim" }))).success);
    REQUIRE(f.pacmanCalls() == QList<QStringList> { { "-Syu", "--noconfirm", "--needed", "--", "vim" } });
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionManagePackages);
}

TEST_CASE("UpgradeAndInstallDeps upgrades with the dependencies, then marks only them as dependencies", "[integration]")
{
    HelperFixture f;
    REQUIRE(errorName(f.client->call("UpgradeAndInstallDeps", { names({ "--asexplicit" }) }))
            == HelperDBus::errorInvalidArgument);
    REQUIRE(errorName(f.client->call("UpgradeAndInstallDeps", { names({ }) })) == HelperDBus::errorInvalidArgument);
    REQUIRE(f.pacmanCalls().isEmpty());

    HelperClient client(f.client->connection());
    ClientEvents events(client);
    const QString id = events.waitStarted(client.upgradeAndInstallDeps({ "cmake", "vim" }));
    REQUIRE(events.waitFinished(id).success);
    // No --asdeps on the -Syu: pacman would apply it to every upgraded package.
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> { { "-Syu", "--noconfirm", "--needed", "--", "cmake", "vim" },
                                    { "-D", "--asdeps", "--", "cmake", "vim" } });
    // Both runs' output belongs to the one operation.
    REQUIRE(events.lines(id).size() == 4);
    REQUIRE(f.polkit.requests.size() == 1);
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionManagePackages);

    SECTION("nothing is marked when the upgrade fails")
    {
        writeFile(f.path("exitcode"), "1\n");
        const FinishedSignal failed = events.waitFinished(events.waitStarted(client.upgradeAndInstallDeps({ "vim" })));
        REQUIRE_FALSE(failed.success);
        REQUIRE(failed.message.contains("exited with code 1"));
        REQUIRE(f.pacmanCalls().size() == 3);
        REQUIRE(f.pacmanCalls().last() == QStringList { "-Syu", "--noconfirm", "--needed", "--", "vim" });
    }
    SECTION("refused without authorization, and busy while another operation runs")
    {
        writeFile(f.path("hold"), "");
        const QString held = f.client->start("Install", { names({ "vim" }), false });
        REQUIRE(errorName(f.client->call("UpgradeAndInstallDeps", { names({ "vim" }) })) == HelperDBus::errorBusy);
        QFile::remove(f.path("hold"));
        REQUIRE(f.client->waitFinished(held).success);

        f.polkit.mode = PolkitStub::Mode::Deny;
        REQUIRE(errorName(f.client->call("UpgradeAndInstallDeps", { names({ "vim" }) }))
                == HelperDBus::errorNotAuthorized);
        REQUIRE(f.pacmanCalls().size() == 3);
    }
}

namespace
{

// The NVIDIA case on a fake root: drv-utils and drv-open installed, the
// legacy drv-580-* packages conflict with them. The helper's database
// directory becomes the fake root's, and pacman.conf lists its repositories.
void useConflictingDatabases(HelperFixture& f, FakeAlpmRoot& root)
{
    root.addLocal(FakePackage("drv-open", "620-1", { "DRV-MODULE" }).dependsOn({ "drv-utils" }));
    root.addLocal(FakePackage("drv-utils", "620-1"));
    root.addLocal(FakePackage("drv-prime", "1-1").dependsOn({ "drv-utils" }));
    root.addLocal(FakePackage("editor", "1.0-1"));
    root.addSyncDb("extra", { FakePackage("editor", "1.0-1") });
    root.addSyncDb("chaotic-aur",
                   { FakePackage("drv-580-dkms", "580-1", { "DRV-MODULE" }).conflictsWith({ "DRV-MODULE" }),
                     FakePackage("drv-580-utils", "580-1", { "drv-utils" }).conflictsWith({ "drv-utils" }) });
    const AlpmConfig config = root.config();
    REQUIRE(QDir(f.path("db")).removeRecursively());
    REQUIRE(QFile::link(QDir(config.dbPath).absolutePath(), f.path("db")));
    writeFile(f.path("pacman.conf"),
              "[options]\nArchitecture = auto\n\n[extra]\nInclude = /etc/pacman.d/mirrorlist\n\n"
              "[chaotic-aur]\nInclude = /etc/pacman.d/chaotic-mirrorlist\n");
}

}  // namespace

TEST_CASE("InstallRemovingConflicts removes exactly the confirmed conflicting packages", "[integration]")
{
    HelperFixture f;
    FakeAlpmRoot root;
    useConflictingDatabases(f, root);
    const QStringList legacy { "drv-580-dkms", "drv-580-utils" };
    const QStringList confirmed { "drv-utils", "drv-open" };

    SECTION("invalid arguments are rejected before polkit is asked")
    {
        REQUIRE(errorName(f.client->call("InstallRemovingConflicts", { names(legacy), names({ }), false }))
                == HelperDBus::errorInvalidArgument);
        REQUIRE(
            errorName(f.client->call("InstallRemovingConflicts", { names({ "--ask=255" }), names(confirmed), false }))
            == HelperDBus::errorInvalidArgument);
        REQUIRE(errorName(f.client->call("InstallRemovingConflicts", { names(legacy), names({ "-Rdd" }), false }))
                == HelperDBus::errorInvalidArgument);
        REQUIRE(f.polkit.requests.isEmpty());
    }

    SECTION("refused without authorization")
    {
        f.polkit.mode = PolkitStub::Mode::Deny;
        REQUIRE(errorName(f.client->call("InstallRemovingConflicts", { names(legacy), names(confirmed), false }))
                == HelperDBus::errorNotAuthorized);
        REQUIRE(f.pacmanCalls().isEmpty());
    }

    SECTION("the confirmed set: pacman -S --needed --ask=4")
    {
        const QString id = f.client->start("InstallRemovingConflicts", { names(legacy), names(confirmed), false });
        const FinishedSignal finished = f.client->waitFinished(id);
        INFO(f.client->outputLines(id).join('\n').toStdString());
        REQUIRE(finished.success);
        REQUIRE(f.pacmanCalls()
                == QList<QStringList> {
                    { "-S", "--noconfirm", "--needed", "--ask=4", "--", "drv-580-dkms", "drv-580-utils" } });
        REQUIRE(f.client->outputLines(id).join('\n').contains("drv-open, drv-utils"));
        REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionManagePackages);
    }

    SECTION("with upgrade: -Sy, the check, then -Su in one operation")
    {
        HelperClient client(f.client->connection());
        ClientEvents events(client);
        const QString id = events.waitStarted(client.installRemovingConflicts(legacy, confirmed, true));
        REQUIRE(events.waitFinished(id).success);
        REQUIRE(f.pacmanCalls()
                == QList<QStringList> {
                    { "-Sy", "--noconfirm" },
                    { "-Su", "--noconfirm", "--needed", "--ask=4", "--", "drv-580-dkms", "drv-580-utils" } });
        REQUIRE(f.polkit.requests.size() == 1);
    }

    SECTION("a different set runs no install")
    {
        // drv-prime is not in conflict: a client cannot get it removed.
        const QString more = f.client->start("InstallRemovingConflicts",
                                             { names(legacy), names({ "drv-utils", "drv-open", "drv-prime" }), false });
        const FinishedSignal refused = f.client->waitFinished(more);
        REQUIRE_FALSE(refused.success);
        REQUIRE(f.client->outputLines(more).join('\n').contains("no longer drv-prime"));
        REQUIRE(f.pacmanCalls().isEmpty());

        const QString fewer
            = f.client->start("InstallRemovingConflicts", { names(legacy), names({ "drv-utils" }), true });
        REQUIRE_FALSE(f.client->waitFinished(fewer).success);
        REQUIRE(f.client->outputLines(fewer).join('\n').contains("now also drv-open"));
        // The refresh is followed by the upgrade alone: no install, and no
        // partial upgrade left behind.
        REQUIRE(f.pacmanCalls() == QList<QStringList> { { "-Sy", "--noconfirm" }, { "-Su", "--noconfirm" } });
    }

    SECTION("a package pacman cannot find runs nothing")
    {
        const QString id
            = f.client->start("InstallRemovingConflicts", { names({ "no-such-package" }), names(confirmed), false });
        REQUIRE_FALSE(f.client->waitFinished(id).success);
        REQUIRE(f.client->outputLines(id).join('\n').contains("no-such-package was not found"));
        REQUIRE(f.pacmanCalls().isEmpty());
    }
}

TEST_CASE("HelperClient: install, remove and upgrade report output and results", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    const QString install = events.waitStarted(client.install({ "vim", "git" }));
    const FinishedSignal installed = events.waitFinished(install);
    REQUIRE(installed.success);
    REQUIRE(events.lines(install) == QStringList { "fake pacman: line 1", "fake pacman: line 2" });
    REQUIRE_FALSE(client.hasActiveOperation());

    REQUIRE(events.waitFinished(events.waitStarted(client.install({ "dep" }, true))).success);
    REQUIRE(events.waitFinished(events.waitStarted(client.remove({ "vlc" }))).success);
    REQUIRE(events.waitFinished(events.waitStarted(client.remove({ "vlc" }, true))).success);
    REQUIRE(events.waitFinished(events.waitStarted(client.upgrade())).success);
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> { { "-S", "--noconfirm", "--needed", "--", "vim", "git" },
                                    { "-S", "--noconfirm", "--needed", "--asdeps", "--", "dep" },
                                    { "-Rs", "--noconfirm", "--", "vlc" },
                                    { "-Rdd", "--noconfirm", "--", "vlc" },
                                    { "-Syu", "--noconfirm" } });
    REQUIRE(f.polkit.requests.size() == 5);
    REQUIRE(f.polkit.requests.first().subjectName == f.client->uniqueName());

    writeFile(f.path("exitcode"), "1\n");
    const FinishedSignal failed = events.waitFinished(events.waitStarted(client.install({ "vim" })));
    REQUIRE_FALSE(failed.success);
    REQUIRE(failed.message.contains("exited with code 1"));
}

TEST_CASE("HelperClient: refreshKeyring is one operation of two pacman runs", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    const QString id = events.waitStarted(client.refreshKeyring());
    REQUIRE(events.waitFinished(id).success);
    REQUIRE(events.lines(id).size() == 4);
    REQUIRE(f.pacmanCalls().size() == 2);
    REQUIRE_FALSE(client.hasActiveOperation());
}

TEST_CASE("HelperClient: refusals arrive as requestFailed with a clear error", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    REQUIRE(events.waitFailed(client.install({ "--config=x" })) == HelperClient::RequestError::InvalidArgument);
    REQUIRE(events.waitFailed(client.setRepositoryEnabled("core", false))
            == HelperClient::RequestError::InvalidArgument);

    f.polkit.mode = PolkitStub::Mode::Deny;
    const auto denied = client.upgrade();
    REQUIRE(events.waitFailed(denied) == HelperClient::RequestError::NotAuthorized);
    REQUIRE(events.failureText.value(denied).contains("Authorization"));
    REQUIRE(f.pacmanCalls().isEmpty());
    REQUIRE(events.finished.isEmpty());
}

TEST_CASE("HelperClient: busy, cancel, and other clients' operations", "[integration][helper_client]")
{
    HelperFixture f;
    // Two clients on one connection: each sees only its own operations.
    HelperClient client(f.client->connection());
    HelperClient sibling(f.client->connection());
    ClientEvents events(client);
    ClientEvents siblingEvents(sibling);

    writeFile(f.path("hold"), "");
    const QString id = events.waitStarted(client.install({ "vim" }));
    REQUIRE(waitUntil([&events, &id]() { return events.lines(id).size() == 2; }));
    REQUIRE(client.hasActiveOperation());
    REQUIRE(client.ownsOperation(id));
    REQUIRE_FALSE(sibling.ownsOperation(id));

    const auto busy = sibling.upgrade();
    REQUIRE(siblingEvents.waitFailed(busy) == HelperClient::RequestError::Busy);
    REQUIRE(siblingEvents.failureText.value(busy).contains("Another package operation is already running"));

    // The sibling may not cancel an operation it did not start.
    REQUIRE(siblingEvents.waitFailed(sibling.cancel("no-such-id")) == HelperClient::RequestError::InvalidArgument);

    const auto cancel = client.cancel(id);
    REQUIRE(waitUntil([&events, cancel]() { return events.cancelled.contains(cancel); }));
    const FinishedSignal finished = events.waitFinished(id);
    REQUIRE_FALSE(finished.success);
    REQUIRE(finished.message.contains("cancelled"));
    REQUIRE_FALSE(client.hasActiveOperation());

    REQUIRE(siblingEvents.outputs.isEmpty());
    REQUIRE(siblingEvents.finished.isEmpty());
}

TEST_CASE("HelperClient: repositories and the stale lock", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    REQUIRE(events.waitFinished(events.waitStarted(client.setRepositoryEnabled("multilib", true))).success);
    REQUIRE(PacmanConf::isMultilibEnabled(QString::fromUtf8(readFile(f.path("pacman.conf")))));
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionConfigureRepositories);

    writeFile(f.path("db/db.lck"), "");
    const auto lock = client.removeStaleLock();
    REQUIRE(waitUntil([&events, lock]() { return events.lockResults.contains(lock); }));
    REQUIRE(events.lockResults.value(lock));
    REQUIRE_FALSE(QFile::exists(f.path("db/db.lck")));

    const auto noLock = client.removeStaleLock();
    REQUIRE(waitUntil([&events, noLock]() { return events.lockResults.contains(noLock); }));
    REQUIRE_FALSE(events.lockResults.value(noLock));
}

TEST_CASE("HelperClient: initializeKeyring is an operation, refused while locked", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    REQUIRE(events.waitFinished(events.waitStarted(client.initializeKeyring())).success);
    REQUIRE(f.pacmanKeyCalls() == QList<QStringList> { { "--init" }, { "--populate" } });

    writeFile(f.path("db/db.lck"), "");
    const auto refused = client.initializeKeyring();
    REQUIRE(events.waitFailed(refused) == HelperClient::RequestError::Failed);
    REQUIRE(events.failureText.value(refused).contains("locked"));
    REQUIRE(f.pacmanKeyCalls().size() == 2);
}

TEST_CASE("HelperClient: InstallBuilt passes package files", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    const QString package = buildPackage(f.path("build"));
    const int fd = ::open(QFile::encodeName(package).constData(), O_RDONLY | O_CLOEXEC);
    REQUIRE(fd >= 0);
    const auto request = client.installBuilt({ QDBusUnixFileDescriptor(fd) }, true);
    ::close(fd);
    const FinishedSignal finished = events.waitFinished(events.waitStarted(request));
    INFO(finished.message.toStdString());
    REQUIRE(finished.success);
    REQUIRE(f.pacmanCalls().size() == 1);
    REQUIRE(f.pacmanCalls().first().mid(0, 4) == QStringList { "-U", "--noconfirm", "--asdeps", "--" });
}

TEST_CASE("HelperClient: a helper that dies mid-operation fails the operation", "[integration][helper_client]")
{
    HelperFixture f;
    HelperClient client(f.client->connection());
    ClientEvents events(client);

    writeFile(f.path("hold"), "");
    const QString id = events.waitStarted(client.install({ "vim" }));
    REQUIRE(waitUntil([&events, &id]() { return events.lines(id).size() == 2; }));

    f.helper().kill();  // our own test child
    REQUIRE(f.helper().waitForFinished(5000));
    const FinishedSignal finished = events.waitFinished(id);
    REQUIRE_FALSE(finished.success);
    REQUIRE(finished.message.contains("stopped unexpectedly"));
    REQUIRE_FALSE(client.hasActiveOperation());
}

// ---------------------------------------------------------------------------
// PackageManager routes repository operations through the helper
// ---------------------------------------------------------------------------

namespace
{

// PackageManager is a singleton; it talks to the session bus because main()
// sets EXPLORER_HELPER_BUS=session before anything creates it.
struct ManagerEvents
{
    ManagerEvents()
    {
        PackageManager& manager = PackageManager::instance();
        QObject::connect(
            &manager, &PackageManager::operationStarted, &context, [this](const QString& text) { started << text; });
        QObject::connect(
            &manager, &PackageManager::operationOutput, &context, [this](const QString& text) { output += text; });
        QObject::connect(&manager,
                         &PackageManager::operationCompleted,
                         &context,
                         [this](bool success, const QString& message) { completed << qMakePair(success, message); });
        QObject::connect(
            &manager, &PackageManager::operationError, &context, [this](const QString& error) { errors << error; });
        QObject::connect(&manager,
                         &PackageManager::operationProgress,
                         &context,
                         [this](const OperationProgress& report) { progress << report; });
    }

    bool waitDone() const
    {
        return waitUntil([this]() { return !completed.isEmpty() || !errors.isEmpty(); });
    }

    QObject context;
    QStringList started;
    QString output;
    QList<QPair<bool, QString>> completed;
    QStringList errors;
    QList<OperationProgress> progress;
};

class FakeAurBackend : public AurBackend
{
public:
    using AurBackend::AurBackend;

    QString name() const override { return QStringLiteral("fake"); }
    void install(const QString& packageName) override
    {
        calls << "install " + packageName;
        m_running = true;
    }
    void upgradeAll() override
    {
        calls << QStringLiteral("upgradeAll");
        m_running = true;
    }
    void cancel() override { calls << QStringLiteral("cancel"); }
    bool isRunning() const override { return m_running; }

    void finish(bool success)
    {
        m_running = false;
        emit output(QStringLiteral("built\n"));
        emit finished(success, success ? QStringLiteral("ok") : QStringLiteral("build failed"));
    }

    QStringList calls;

private:
    bool m_running = false;
};

}  // namespace

TEST_CASE("PackageManager installs, removes and upgrades through the helper", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(nullptr);

    {
        ManagerEvents events;
        manager.installPackage("vim", "extra");
        REQUIRE(manager.isOperationRunning());
        REQUIRE(events.waitDone());
        REQUIRE(events.started == QStringList { "Installing vim..." });
        REQUIRE(events.errors.isEmpty());
        REQUIRE(events.completed.first().first);
        REQUIRE(events.output.contains("fake pacman: line 1\n"));
        REQUIRE(events.output.contains("fake pacman: line 2\n"));
        REQUIRE_FALSE(manager.isOperationRunning());
    }
    {
        ManagerEvents events;
        manager.uninstallPackage("vlc", "extra", PackageCommands::RemoveMode::Force);
        REQUIRE(events.waitDone());
        REQUIRE(events.completed.first().first);
    }
    {
        ManagerEvents events;
        manager.updateAllPackages();  // no AUR backend: repositories only
        REQUIRE(events.waitDone());
        REQUIRE(events.started == QStringList { "Upgrading the system..." });
        REQUIRE(events.completed.first().first);
    }
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> { { "-S", "--noconfirm", "--needed", "--", "vim" },
                                    { "-Rdd", "--noconfirm", "--", "vlc" },
                                    { "-Syu", "--noconfirm" } });

    // A failure carries the hint and the helper's output tail.
    writeFile(f.path("exitcode"), "1\n");
    ManagerEvents failed;
    manager.uninstallPackage("vlc");
    REQUIRE(failed.waitDone());
    REQUIRE_FALSE(failed.completed.first().first);
    REQUIRE(failed.completed.first().second.startsWith("Operation failed."));
    REQUIRE(failed.completed.first().second.contains("pacman exited with code 1"));
    REQUIRE(f.pacmanCalls().last() == QStringList { "-Rs", "--noconfirm", "--", "vlc" });
}

TEST_CASE("PackageManager installs confirmed repository packages the way the preview said",
          "[integration][package_manager]")
{
    HelperFixture f;
    FakeAlpmRoot root;
    useConflictingDatabases(f, root);
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(nullptr);

    const auto install = [&manager](const QStringList& names, bool upgrade, const QStringList& conflicts)
    {
        ManagerEvents events;
        manager.installRepoPackages(names, upgrade, conflicts);
        REQUIRE(events.waitDone());
        REQUIRE(events.errors.isEmpty());
        INFO(events.output.toStdString());
        REQUIRE(events.completed.first().first);
        return events.started;
    };

    REQUIRE(install({ "editor", "drv-prime" }, false, { }) == QStringList { "Installing editor, drv-prime..." });
    REQUIRE(install({ "editor" }, true, { }) == QStringList { "Updating the system and installing editor..." });
    install({ "drv-580-dkms", "drv-580-utils" }, false, { "drv-utils", "drv-open" });
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> {
                { "-S", "--noconfirm", "--needed", "--", "editor", "drv-prime" },
                { "-Syu", "--noconfirm", "--needed", "--", "editor" },
                { "-S", "--noconfirm", "--needed", "--ask=4", "--", "drv-580-dkms", "drv-580-utils" } });

    ManagerEvents invalid;
    manager.installRepoPackages({ "vim", "--config=x" }, false, { });
    REQUIRE(invalid.errors.size() == 1);
    REQUIRE(f.pacmanCalls().size() == 3);
}

TEST_CASE("PackageManager refreshes the keyring and asks for the keyring setup", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(nullptr);

    {
        ManagerEvents events;
        manager.refreshKeyring();
        REQUIRE(events.waitDone());
        REQUIRE(events.started == QStringList { "Updating the signing keys and the system..." });
        REQUIRE(events.completed.first().first);
    }
    REQUIRE(
        f.pacmanCalls()
        == QList<QStringList> { { "-Sy", "--needed", "--noconfirm", "archlinux-keyring" }, { "-Su", "--noconfirm" } });

    // Nobody offers the setup yet: the caller is told so.
    REQUIRE_FALSE(manager.requestKeyringSetup());
    int requests = 0;
    QObject context;
    QObject::connect(&manager, &PackageManager::keyringSetupRequested, &context, [&requests]() { ++requests; });
    REQUIRE(manager.requestKeyringSetup());
    REQUIRE(requests == 1);
}

TEST_CASE("PackageManager reports pacman's progress bars as progress, not as output", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(nullptr);
    writeFile(f.path("progress"),
              "resolving dependencies...\n"
              "Total Installed Size:  1.00 MiB\n"
              ":: Processing package changes...\n"
              "(1/2) installing vim       [###---]  50%\r"
              "(1/2) installing vim       [######] 100%\r\n"
              "(2/2) installing vim-runtime [######] 100%\n");

    ManagerEvents events;
    manager.installPackage("vim", "extra");
    REQUIRE(events.waitDone());
    REQUIRE(events.completed.first().first);

    // pacman ran on a terminal, in the locale the parser reads.
    REQUIRE(readFile(f.path("terminal")) == "terminal LC_ALL=C.UTF-8\n");
    // One log line per bar, as pacman prints to a pipe.
    REQUIRE(events.output.contains("(1/2) installing vim\n(2/2) installing vim-runtime\nfake pacman: line 1\n"));
    REQUIRE_FALSE(events.output.contains("%"));

    REQUIRE_FALSE(events.progress.isEmpty());
    int last = -1;
    for (const OperationProgress& report : events.progress)
    {
        REQUIRE(report.percent >= last);
        last = report.percent;
    }
    const OperationProgress& final = events.progress.last();
    REQUIRE(final.phase == OperationProgress::Phase::Installing);
    REQUIRE(final.item == "vim-runtime");
    REQUIRE(final.current == 2);
    REQUIRE(final.total == 2);
    REQUIRE(final.percent > 50);
    REQUIRE(final.percent < 100);
}

TEST_CASE("PackageManager reports refusals as operationError", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(nullptr);

    {
        ManagerEvents events;
        manager.installPackage("--config=x");
        REQUIRE(events.errors == QStringList { "Invalid package name: --config=x" });
        REQUIRE(events.started.isEmpty());
    }
    {
        ManagerEvents events;
        f.polkit.mode = PolkitStub::Mode::Deny;
        manager.installPackage("vim");
        REQUIRE(events.waitDone());
        REQUIRE(events.completed.isEmpty());
        REQUIRE(events.errors.first().contains("Authorization"));
        REQUIRE_FALSE(manager.isOperationRunning());
    }
    {
        ManagerEvents events;
        manager.installPackage("yay-bin", "aur");
        REQUIRE(events.errors.first().contains("is an AUR package"));
    }
    REQUIRE(f.pacmanCalls().isEmpty());
}

TEST_CASE("PackageManager cancels its helper operation, also while authorizing", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    writeFile(f.path("hold"), "");

    // Cancel pressed while polkit is still asking: sent once the id arrives.
    f.polkit.mode = PolkitStub::Mode::Hold;
    ManagerEvents events;
    manager.installPackage("vim");
    REQUIRE(waitUntil([&f]() { return f.polkit.heldCount() == 1; }));
    {
        ManagerEvents busy;
        manager.installPackage("emacs");
        REQUIRE(busy.errors == QStringList { "Another operation is already in progress" });
    }
    manager.cancelRunningOperation();
    f.polkit.mode = PolkitStub::Mode::Allow;  // the Cancel call itself is authorized at once
    f.polkit.release(f.polkitConnection(), true);

    REQUIRE(waitUntil([&events]() { return !events.completed.isEmpty(); }));
    // Only the refused second install, which `events` saw too.
    REQUIRE(events.errors == QStringList { "Another operation is already in progress" });
    REQUIRE_FALSE(events.completed.first().first);
    REQUIRE(events.completed.first().second.startsWith("Operation cancelled by user"));
    // The SIGINT may reach the fake pacman before its trap is set up, so
    // which of them reports it is not checked here (see the Cancel test).
    REQUIRE(events.completed.first().second.contains("Operation cancelled"));
    REQUIRE(f.polkit.requests.last().actionId == HelperDBus::actionManagePackages);
    REQUIRE(f.polkit.requests.size() == 2);  // Install, then Cancel
    REQUIRE_FALSE(manager.isOperationRunning());
}

TEST_CASE("PackageManager sends AUR operations to its AUR backend", "[integration][package_manager]")
{
    HelperFixture f;
    PackageManager& manager = PackageManager::instance();
    auto* backend = new FakeAurBackend();
    manager.setAurBackend(backend);
    REQUIRE(manager.aurBackend() == backend);

    ManagerEvents events;
    QList<bool> aurRunningAtStart;
    QObject::connect(&manager,
                     &PackageManager::operationStarted,
                     &events.context,
                     [&manager, &aurRunningAtStart]() { aurRunningAtStart << manager.isAurOperationRunning(); });
    manager.installPackage("yay-bin", "AUR");
    REQUIRE(backend->calls == QStringList { "install yay-bin" });
    REQUIRE(aurRunningAtStart == QList<bool> { true });
    REQUIRE(manager.isOperationRunning());
    manager.cancelRunningOperation();
    REQUIRE(backend->calls.last() == "cancel");
    backend->finish(true);
    REQUIRE(events.completed == QList<QPair<bool, QString>> { { true, "ok" } });
    REQUIRE(events.output.endsWith("built\n"));

    manager.updatePackage("yay-bin", "aur");
    backend->finish(false);
    manager.updateAllPackages(PackageManager::UpgradeScope::IncludingAur);
    backend->finish(true);
    REQUIRE(backend->calls == QStringList { "install yay-bin", "cancel", "install yay-bin", "upgradeAll" });

    // Repositories-only upgrades and removals never use the AUR backend.
    ManagerEvents repoOnly;
    manager.updateAllPackages(PackageManager::UpgradeScope::RepositoriesOnly);
    REQUIRE(repoOnly.waitDone());
    manager.uninstallPackage("yay-bin", "aur");
    REQUIRE(waitUntil([&repoOnly]() { return repoOnly.completed.size() == 2; }));
    REQUIRE(backend->calls.size() == 4);
    REQUIRE(f.pacmanCalls()
            == QList<QStringList> { { "-Syu", "--noconfirm" }, { "-Rs", "--noconfirm", "--", "yay-bin" } });
    manager.setAurBackend(nullptr);
}

// ---------------------------------------------------------------------------
// The AUR pipeline end to end: fake git, real makepkg, the real helper
// ---------------------------------------------------------------------------

namespace
{

// "Clones" $d/aur/<name>/ like the AUR does.
const char fakeAurGit[] = R"SH(#!/bin/bash
d="$(dirname "$0")"
case "$1" in
  clone)
    dir="${@: -1}"; url="${@: -2:1}"; name="$(basename "$url" .git)"
    mkdir -p "$dir/.git"
    [ -d "$d/aur/$name" ] && cp -r "$d/aur/$name/." "$dir/" ;;
  -C)
    case "$3" in
      rev-parse) echo 1111 ;;
    esac ;;
esac
)SH";

// The real makepkg, as the user, with its output kept in the test directory.
// --nodeps only because the fake pacman never installs the dependencies.
const char makepkgWrapper[] = R"SH(#!/bin/bash
d="$(dirname "$0")"
export PKGDEST="$d/pkgdest" BUILDDIR="$d/makepkg-build" SRCDEST="$d/makepkg-src" LOGDEST="$d/makepkg-log"
mkdir -p "$PKGDEST"
exec makepkg --nodeps --noprogressbar "$@"
)SH";

void addAurPackage(const QString& root, const QString& name, const QStringList& depends)
{
    const QString dir = root + "/aur/" + name;
    REQUIRE(QDir().mkpath(dir));
    QString pkgbuild = QString("pkgname=%1\npkgver=1.0\npkgrel=1\npkgdesc='explorer pipeline test'\narch=(any)\n"
                               "license=(MIT)\ndepends=(%2)\n"
                               "package() {\n    install -Dm644 /dev/null \"$pkgdir/usr/share/%1/empty\"\n}\n")
                           .arg(name, depends.join(' '));
    QString srcinfo = QString("pkgbase = %1\n\tpkgdesc = explorer pipeline test\n\tpkgver = 1.0\n\tpkgrel = 1\n"
                              "\tarch = any\n\tlicense = MIT\n")
                          .arg(name);
    for (const auto& dep : depends)
    {
        srcinfo += "\tdepends = " + dep + "\n";
    }
    srcinfo += "\npkgname = " + name + "\n";
    writeFile(dir + "/PKGBUILD", pkgbuild.toUtf8());
    writeFile(dir + "/.SRCINFO", srcinfo.toUtf8());
}

}  // namespace

TEST_CASE("AurPipelineBackend builds AUR packages and installs them through the helper", "[integration][aur_pipeline]")
{
    if (QStandardPaths::findExecutable("makepkg").isEmpty())
    {
        SKIP("makepkg is not installed");
    }
    HelperFixture f;
    const QString tools = f.path("tools");
    REQUIRE(QDir().mkpath(tools));
    writeFile(tools + "/git", fakeAurGit);
    writeFile(tools + "/makepkg", makepkgWrapper);
    for (const auto& tool : { "/git", "/makepkg" })
    {
        REQUIRE(QFile::setPermissions(tools + tool,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }
    addAurPackage(tools, "explorer-itest-lib", { });
    addAurPackage(tools, "explorer-itest-app", { "explorer-itest-lib>=1.0", "vim" });

    // What the fake pacman "installed": -S targets, and the library once a
    // built package went in (staged files have neutral names).
    QSet<QString> installed { "glibc" };
    AurPipelineServices services;
    services.isSatisfiedLocally = [&installed](const QString& dep) { return installed.contains(dependencyName(dep)); };
    services.findSyncSatisfier
        = [](const QString& dep) { return dependencyName(dep) == "vim" ? QStringLiteral("vim") : QString(); };
    services.refreshDatabases = [&installed, &f]()
    {
        for (const QStringList& call : f.pacmanCalls())
        {
            if (call.first() == "-S")
            {
                for (const auto& name : call.mid(call.indexOf("--") + 1))
                {
                    installed.insert(name);
                }
            }
            else if (call.first() == "-U")
            {
                installed.insert("explorer-itest-lib");
            }
        }
    };
    services.lookupPackageBases = [](const QStringList& names, const AurPipelineServices::PackageBasesDone& done)
    {
        QHash<QString, QString> bases;
        for (const auto& name : names)
        {
            if (name.startsWith("explorer-itest-"))
            {
                bases.insert(name, name);
            }
        }
        QTimer::singleShot(0, [bases, done]() { done(bases, QString()); });
    };
    services.findAurUpdates = [](const AurPipelineServices::UpdatesDone& done)
    { QTimer::singleShot(0, [done]() { done({ "explorer-itest-lib" }, QString()); }); };
    services.buildJobConfig.gitProgram = tools + "/git";
    services.buildJobConfig.makepkgProgram = tools + "/makepkg";
    services.buildJobConfig.cacheRoot = f.path("cache");

    // HelperClientOperations on the session bus (main() sets EXPLORER_HELPER_BUS).
    auto* backend = new AurPipelineBackend(new HelperClientOperations(), services);
    QStringList reviewed;
    QObject context;
    QObject::connect(backend,
                     &AurPipelineBackend::reviewRequested,
                     &context,
                     [backend, &reviewed](const AurReview& review)
                     {
                         reviewed << review.pkgbase;
                         backend->acceptReview(review.id);
                     });
    PackageManager& manager = PackageManager::instance();
    manager.setAurBackend(backend);

    {
        ManagerEvents events;
        manager.installPackage("explorer-itest-app", "aur");
        REQUIRE(waitUntil([&events]() { return !events.completed.isEmpty() || !events.errors.isEmpty(); }, 120000));
        INFO(events.output.toStdString());
        REQUIRE(events.errors.isEmpty());
        INFO(events.completed.first().second.toStdString());
        REQUIRE(events.completed.first().first);
        REQUIRE(reviewed == QStringList { "explorer-itest-lib", "explorer-itest-app" });

        const QList<QStringList> calls = f.pacmanCalls();
        REQUIRE(calls.size() == 3);
        REQUIRE(calls[0] == QStringList { "-S", "--noconfirm", "--needed", "--asdeps", "--", "vim" });
        REQUIRE(calls[1].mid(0, 4) == QStringList { "-U", "--noconfirm", "--asdeps", "--" });
        REQUIRE(calls[1].size() == 5);
        REQUIRE(calls[2].mid(0, 3) == QStringList { "-U", "--noconfirm", "--" });
        REQUIRE(calls[2].size() == 4);

        // pacman got byte-identical copies of what makepkg built, in order.
        const QString pkgdest = tools + "/pkgdest/";
        const QStringList lib = QDir(pkgdest).entryList({ "explorer-itest-lib-1.0-1-any.pkg.tar*" });
        const QStringList app = QDir(pkgdest).entryList({ "explorer-itest-app-1.0-1-any.pkg.tar*" });
        REQUIRE(lib.size() == 1);
        REQUIRE(app.size() == 1);
        REQUIRE(readFile(f.path("staged"))
                == QString("staged %1 700\nstaged %2 700\n")
                       .arg(sha256(pkgdest + lib.first()), sha256(pkgdest + app.first()))
                       .toUtf8());
    }
    {
        // AUR-inclusive upgrade: pacman -Syu, then the AUR update. The
        // package is already built, so makepkg's "already built" is reused.
        ManagerEvents events;
        reviewed.clear();
        manager.updateAllPackages(PackageManager::UpgradeScope::IncludingAur);
        REQUIRE(waitUntil([&events]() { return !events.completed.isEmpty() || !events.errors.isEmpty(); }, 120000));
        INFO(events.output.toStdString());
        REQUIRE(events.errors.isEmpty());
        INFO(events.completed.first().second.toStdString());
        REQUIRE(events.completed.first().first);
        REQUIRE(reviewed == QStringList { "explorer-itest-lib" });
        const QList<QStringList> calls = f.pacmanCalls();
        REQUIRE(calls.size() == 5);
        REQUIRE(calls[3] == QStringList { "-Syu", "--noconfirm" });
        REQUIRE(calls[4].mid(0, 3) == QStringList { "-U", "--noconfirm", "--" });
    }
    manager.setAurBackend(nullptr);
}

int main(int argc, char* argv[])
{
    if (::geteuid() == 0)
    {
        // The helper refuses --session-bus as root, and makepkg refuses root.
        return 77;  // CTest SKIP_RETURN_CODE
    }
    // PackageManager's HelperClient: the helper under test, not the system's.
    qputenv("EXPLORER_HELPER_BUS", "session");
    QCoreApplication app(argc, argv);
    qDBusRegisterMetaType<QList<QDBusUnixFileDescriptor>>();
    if (!QDBusConnection::sessionBus().isConnected())
    {
        return 77;
    }
    return Catch::Session().run(argc, argv);
}

#include "test_helper_integration.moc"
