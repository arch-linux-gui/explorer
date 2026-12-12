#ifndef LAUNCH_REQUEST_H
#define LAUNCH_REQUEST_H

#include <QByteArray>
#include <QString>
#include <QStringList>

class QCommandLineParser;

// What explorer was started to do: its command line, and the message that
// carries a request to an explorer that is already running (see
// single_instance.h). Pure, so unit-tested.
//
//   explorer                      open the window (or raise the running one)
//   explorer --settings           ... with the Settings tab selected
//   explorer --install <pkg>...   ... and show the install confirmation
//                                 (transaction preview) for those repository
//                                 packages; nothing is installed before the
//                                 user confirms there
//
// archer (ALG's welcome app) hands driver packages to explorer this way.
struct LaunchRequest
{
    enum class Action
    {
        Show,
        OpenSettings,
        Install,
    };

    Action action = Action::Show;
    // Install: valid names (LaunchRequests::isValidPackageName), without
    // duplicates, in the order given.
    QStringList packages;
    // The launching app's XDG activation token (Wayland), if it passed one:
    // lets the running instance raise its window. Never shown or logged.
    QString activationToken;

    friend bool operator==(const LaunchRequest&, const LaunchRequest&) = default;
};

namespace LaunchRequests
{

// Bounds for anything read from the command line or the socket.
constexpr qsizetype maxPackages = 64;
constexpr qsizetype maxNameLength = 128;
constexpr qsizetype maxTokenLength = 512;
constexpr qsizetype maxMessageSize = 16 * 1024;

// Repository package names as pacman and the AUR allow them: lowercase
// alphanumerics and @ . _ + -, not starting with '-' or '.', at most
// maxNameLength characters. Stricter than PackageCommands::isValidPackageName
// (which the helper applies again).
[[nodiscard]] bool isValidPackageName(const QString& name);

// Printable ASCII without spaces, at most maxTokenLength characters.
[[nodiscard]] bool isValidActivationToken(const QString& token);

// Empty if `request` is acceptable; otherwise why not.
[[nodiscard]] QString validate(const LaunchRequest& request);

struct ParseResult
{
    enum class Status
    {
        // `request` says what to do.
        Run,
        // --help: print usageText() and exit 0.
        Help,
        // --version: print the version and exit 0.
        Version,
        // Unknown option or invalid arguments: print `error` and the usage,
        // exit with usageExitCode.
        Error,
    };

    Status status = Status::Run;
    LaunchRequest request;
    QString error;
};

// Exit code for a command line explorer does not accept.
constexpr int usageExitCode = 2;

// `arguments` as QCoreApplication::arguments() gives them (the program first,
// Qt's own options already removed; Log::init removed -v and -D). Duplicate
// package names are dropped. Does not read the activation token.
[[nodiscard]] ParseResult parseArguments(const QStringList& arguments);

// The --help text (needs a QCoreApplication for the program name).
[[nodiscard]] QString usageText();

// The message a second explorer sends to the running one: UTF-8 lines,
//
//   explorer-launch 1
//   action show|settings|install
//   token <activation token>        (optional)
//   package <name>                  (install only; one line per package)
//   <empty line>
//
// The running instance answers with one line, "ok" or "error <text>".
[[nodiscard]] QByteArray encode(const LaunchRequest& request);

// True once `buffer` holds a whole message (it ends with the empty line).
[[nodiscard]] bool isComplete(const QByteArray& buffer);

struct DecodeResult
{
    bool ok = false;
    LaunchRequest request;
    QString error;
};

// Strict: the header, known keys only, each at most once (but package), the
// bounds above and validate(). Nothing in a rejected message is acted on.
[[nodiscard]] DecodeResult decode(const QByteArray& message);

[[nodiscard]] QByteArray okReply();
[[nodiscard]] QByteArray errorReply(const QString& error);

}  // namespace LaunchRequests

#endif  // LAUNCH_REQUEST_H
