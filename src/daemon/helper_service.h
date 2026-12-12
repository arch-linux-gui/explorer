#ifndef HELPER_SERVICE_H
#define HELPER_SERVICE_H

#include "chaotic_aur.h"
#include "core/alpm_config.h"
#include "helper_config.h"
#include "keyring_setup.h"
#include "output_buffer.h"
#include "pacman_output.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <memory>

class PolkitAuthority;

// The org.arkalinuxgui.Explorer1 interface of explorer-helper.
//
// Every method asks polkit first (asynchronously), then replies. Methods that
// start an operation reply with its id at once; pacman's output and the
// result follow as OperationOutput/OperationFinished signals sent only to the
// caller that started it. One operation at a time; others get Error.Busy.
//
// pacman runs on a pseudo-terminal (see pseudo_terminal.h) in the C.UTF-8
// locale; OperationOutput carries its text without the progress bars, and
// OperationProgress (added in 0.5; clients that don't know it ignore it)
// what the bars said: the phase (core/operation_progress.h names them, e.g.
// "download", "install", "hooks"), the overall percentage (-1 while unknown;
// it never decreases and stays below 100 until OperationFinished), item
// `current` of `total` in the phase, and the item's name. It is sent when
// any of these changes. pacman-key's output is passed on line by line.
//
// Errors: org.arkalinuxgui.Explorer1.Error.{NotAuthorized, InvalidArgument,
// Busy, Failed} (see core/helper_dbus.h).
class HelperService : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.arkalinuxgui.Explorer1")
    // Written out so that argument names are part of the contract and the
    // signals (sent as targeted messages, not Qt signals) are listed.
    Q_CLASSINFO("D-Bus Introspection",
                "  <interface name=\"org.arkalinuxgui.Explorer1\">\n"
                "    <method name=\"Install\">\n"
                "      <arg name=\"names\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"asDeps\" type=\"b\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"Remove\">\n"
                "      <arg name=\"names\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"force\" type=\"b\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"Upgrade\">\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"RefreshKeyring\">\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"UpgradeAndInstall\">\n"
                "      <arg name=\"names\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"UpgradeAndInstallDeps\">\n"
                "      <arg name=\"names\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"InstallRemovingConflicts\">\n"
                "      <arg name=\"names\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"conflicts\" type=\"as\" direction=\"in\"/>\n"
                "      <arg name=\"upgrade\" type=\"b\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"InstallBuilt\">\n"
                "      <arg name=\"packageFiles\" type=\"ah\" direction=\"in\"/>\n"
                "      <arg name=\"asDeps\" type=\"b\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"SetRepositoryEnabled\">\n"
                "      <arg name=\"repository\" type=\"s\" direction=\"in\"/>\n"
                "      <arg name=\"enabled\" type=\"b\" direction=\"in\"/>\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"Cancel\">\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"in\"/>\n"
                "    </method>\n"
                "    <method name=\"RemoveStaleLock\">\n"
                "      <arg name=\"removed\" type=\"b\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <method name=\"InitializeKeyring\">\n"
                "      <arg name=\"operationId\" type=\"s\" direction=\"out\"/>\n"
                "    </method>\n"
                "    <signal name=\"OperationOutput\">\n"
                "      <arg name=\"operationId\" type=\"s\"/>\n"
                "      <arg name=\"line\" type=\"s\"/>\n"
                "    </signal>\n"
                "    <signal name=\"OperationProgress\">\n"
                "      <arg name=\"operationId\" type=\"s\"/>\n"
                "      <arg name=\"phase\" type=\"s\"/>\n"
                "      <arg name=\"percent\" type=\"i\"/>\n"
                "      <arg name=\"current\" type=\"i\"/>\n"
                "      <arg name=\"total\" type=\"i\"/>\n"
                "      <arg name=\"item\" type=\"s\"/>\n"
                "    </signal>\n"
                "    <signal name=\"OperationFinished\">\n"
                "      <arg name=\"operationId\" type=\"s\"/>\n"
                "      <arg name=\"success\" type=\"b\"/>\n"
                "      <arg name=\"message\" type=\"s\"/>\n"
                "    </signal>\n"
                "  </interface>\n")

public:
    HelperService(const HelperConfig& config, const QDBusConnection& bus, QObject* parent = nullptr);
    ~HelperService() override;

    HelperService(const HelperService&) = delete;
    HelperService& operator=(const HelperService&) = delete;

public slots:
    // pacman -S --noconfirm --needed [--asdeps] -- names
    Q_SCRIPTABLE QString Install(const QStringList& names, bool asDeps);
    // pacman -Rs --noconfirm -- names; force: -Rdd instead of -Rs
    Q_SCRIPTABLE QString Remove(const QStringList& names, bool force);
    // pacman -Syu --noconfirm
    Q_SCRIPTABLE QString Upgrade();
    // pacman -Sy --needed --noconfirm archlinux-keyring, then, only if that
    // succeeded, pacman -Su --noconfirm: one operation (see keyring_refresh.h).
    Q_SCRIPTABLE QString RefreshKeyring();
    // pacman -Syu --noconfirm --needed -- names (added in 0.5): installing
    // a package while updates are pending, without a partial upgrade.
    Q_SCRIPTABLE QString UpgradeAndInstall(const QStringList& names);
    // pacman -Syu --noconfirm --needed -- names, then, only if that
    // succeeded, pacman -D --asdeps -- names: one operation (added in 0.5).
    // The AUR pipeline's repository dependencies while updates are pending.
    // The packages change in the one -Syu transaction; -D only sets the
    // install reason of the named packages (see HelperCommands).
    Q_SCRIPTABLE QString UpgradeAndInstallDeps(const QStringList& names);
    // Installs `names` where they conflict with installed packages (added in
    // 0.5): `conflicts` are the installed packages the user agreed to remove
    // in the client's transaction preview. With upgrade (updates are
    // pending): pacman -Sy --noconfirm, the check, then pacman -Su
    // --noconfirm --needed --ask=4 -- names; without: the check, then pacman
    // -S --noconfirm --needed --ask=4 -- names. One operation. The check
    // computes, with libalpm on the databases pacman is about to use, which
    // installed packages that transaction removes for conflicts; pacman runs
    // only if they are exactly `conflicts` (see conflict_check.h), otherwise
    // the operation fails and nothing (but the -Sy) has run.
    Q_SCRIPTABLE QString InstallRemovingConflicts(const QStringList& names, const QStringList& conflicts, bool upgrade);
    // Copies each file into a private staging directory, checks it with
    // alpm_pkg_load, then pacman -U --noconfirm [--asdeps] -- staged files.
    Q_SCRIPTABLE QString InstallBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles, bool asDeps);
    // multilib, chaotic-aur, alg-repo or alg-settings. Enabling chaotic-aur
    // runs Chaotic-AUR's setup first, every time (see chaotic_aur.h):
    // receive, check and locally sign its key, then install chaotic-keyring
    // and chaotic-mirrorlist from its CDN; the section is written only if all
    // of that succeeds. Never syncs the databases: the client offers a full
    // -Syu afterwards. pacman.conf is replaced atomically, with a .bak.
    Q_SCRIPTABLE QString SetRepositoryEnabled(const QString& repository, bool enabled);
    // SIGINT to the operation's pacman (only the caller that started it).
    Q_SCRIPTABLE void Cancel(const QString& operationId);
    // Removes <DBPath>/db.lck if it is a regular file and no pacman process
    // is running (see stale_lock.h).
    Q_SCRIPTABLE bool RemoveStaleLock();
    // pacman-key --init, then pacman-key --populate (see keyring_setup.h),
    // for a missing pacman keyring. Refused with Error.Failed while
    // pacman-init.service is starting or queued (asked over D-Bus) or while
    // db.lck exists.
    Q_SCRIPTABLE QString InitializeKeyring();

private:
    struct Operation;
    using AuthorizedHandler = std::function<void(const QDBusMessage& request)>;

    // Defers the reply to the current call and runs `handler` once polkit
    // has authorized `actionId`; otherwise replies NotAuthorized.
    void authorizeThen(const char* actionId, AuthorizedHandler handler);
    // For handlers running after polkit: replies Busy if an operation started
    // in the meantime.
    [[nodiscard]] bool rejectIfBusy(const QDBusMessage& request);
    void replyError(const QDBusMessage& request, const char* errorName, const QString& text);

    // Creates the current operation for the caller and replies with its id.
    Operation& beginOperation(const QDBusMessage& request);
    void startPacman(const QStringList& arguments);
    // Runs `program` for the current operation. If it exits with 0,
    // `onSuccess` runs and must finish the operation or start the next
    // process; without one the operation succeeds. On failure, `failure`
    // (if any) is the last output line.
    void startProcess(const QString& program,
                      const QStringList& arguments,
                      std::function<void()> onSuccess = { },
                      const QString& failure = QString());
    // Runs the Chaotic-AUR setup steps one after another, then enables
    // [chaotic-aur]; stops at the first failure.
    void runChaoticAurSetup(QList<ChaoticAur::Step> steps);
    // Runs the keyring setup steps one after another; stops at the first
    // failure.
    void runKeyringSetup(QList<KeyringSetup::Step> steps);
    void onPacmanOutput();
    void onTerminalOutput();
    void handleTerminalUpdate(const PacmanOutput::Update& update);
    void onPacmanFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onPacmanError(QProcess::ProcessError error);
    void onStagingDone(bool asDeps);
    // InstallRemovingConflicts after the -Sy (if any): recomputes the
    // conflict removals on a worker thread, then runs the install or fails.
    void checkConflictsThenInstall(const QStringList& names, const QStringList& conflicts, bool upgrade);
    // After InstallRemovingConflicts' -Sy, when the install is refused: runs
    // -Su so the refresh never leaves a partial upgrade, then fails the
    // operation with reason.
    void finishUpgradeThenFail(const QString& reason);
    // The databases pacman uses: pacman.conf's repositories, RootDir and
    // DBPath (or the configured dbPath).
    [[nodiscard]] AlpmConfig alpmConfig() const;
    // Reports what it did as output lines.
    [[nodiscard]] bool rewritePacmanConf(const QString& repository, bool enabled);

    // Sends an OperationOutput line to the owner and keeps it for the tail.
    void sendOutput(const QString& line);
    // Sends a line the output buffer already holds.
    void sendOutputSignal(const QString& line);
    void sendProgressSignal(const OperationProgress& progress);
    void finishOperation(bool success, const QString& message = QString());
    void updateIdleTimer();
    [[nodiscard]] QString dbPath() const;

    HelperConfig m_config;
    QDBusConnection m_bus;
    PolkitAuthority* m_polkit;
    QTimer* m_idleTimer;
    int m_pendingAuthorizations = 0;
    std::unique_ptr<Operation> m_operation;
};

#endif  // HELPER_SERVICE_H
