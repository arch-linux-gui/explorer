#include "launch_request.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>

namespace LaunchRequests
{

namespace
{

QString tr(const char* text)
{
    return QCoreApplication::translate("LaunchRequest", text);
}

const QString installOption = QStringLiteral("install");
const QString settingsOption = QStringLiteral("settings");
const QString versionOption = QStringLiteral("version");

const QByteArray header = QByteArrayLiteral("explorer-launch 1");

void configure(QCommandLineParser& parser)
{
    parser.setApplicationDescription(
        tr("Explorer, the app store of Arka Linux GUI.\n\n"
           "If Explorer is already running, the request goes to the running window and this command exits.\n"
           "-v, -vv and -D <level> set how much is logged."));
    parser.addHelpOption();
    // Not addVersionOption(): -v is the log verbosity (Log::init).
    parser.addOption(QCommandLineOption(versionOption, tr("Show the version and exit.")));
    parser.addOption(QCommandLineOption(
        installOption,
        tr("Show what installing the repository packages given as arguments changes, and install them once you "
           "confirm. Packages that are already installed and up to date are skipped.")));
    parser.addOption(QCommandLineOption(settingsOption, tr("Open the Settings tab (repositories, Chaotic-AUR).")));
    parser.addPositionalArgument(
        QStringLiteral("packages"), tr("Package names, with --install."), QStringLiteral("[packages...]"));
}

QString actionName(LaunchRequest::Action action)
{
    switch (action)
    {
    case LaunchRequest::Action::Show:
        return QStringLiteral("show");
    case LaunchRequest::Action::OpenSettings:
        return QStringLiteral("settings");
    case LaunchRequest::Action::Install:
        return QStringLiteral("install");
    }
    return { };
}

bool actionFromName(const QString& name, LaunchRequest::Action& action)
{
    for (const auto candidate :
         { LaunchRequest::Action::Show, LaunchRequest::Action::OpenSettings, LaunchRequest::Action::Install })
    {
        if (actionName(candidate) == name)
        {
            action = candidate;
            return true;
        }
    }
    return false;
}

DecodeResult decodeError(const QString& error)
{
    DecodeResult result;
    result.error = error;
    return result;
}

}  // namespace

bool isValidPackageName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral("^[a-z0-9@_+][a-z0-9@._+-]*$"));
    return name.size() <= maxNameLength && pattern.match(name).hasMatch();
}

bool isValidActivationToken(const QString& token)
{
    if (token.isEmpty() || token.size() > maxTokenLength)
    {
        return false;
    }
    for (const QChar c : token)
    {
        if (c.unicode() <= 0x20 || c.unicode() >= 0x7f)
        {
            return false;
        }
    }
    return true;
}

QString validate(const LaunchRequest& request)
{
    if (!request.activationToken.isEmpty() && !isValidActivationToken(request.activationToken))
    {
        return tr("invalid activation token");
    }
    if (request.action != LaunchRequest::Action::Install)
    {
        return request.packages.isEmpty() ? QString() : tr("package names are only accepted with --install");
    }
    if (request.packages.isEmpty())
    {
        return tr("--install needs at least one package name");
    }
    if (request.packages.size() > maxPackages)
    {
        return tr("too many packages (at most %1)").arg(maxPackages);
    }
    for (const QString& name : request.packages)
    {
        if (!isValidPackageName(name))
        {
            return tr("invalid package name: \"%1\"").arg(name.left(maxNameLength));
        }
    }
    if (request.packages.size() != QSet<QString>(request.packages.begin(), request.packages.end()).size())
    {
        return tr("a package name is given twice");
    }
    return { };
}

ParseResult parseArguments(const QStringList& arguments)
{
    ParseResult result;
    QCommandLineParser parser;
    configure(parser);
    if (!parser.parse(arguments))
    {
        result.status = ParseResult::Status::Error;
        result.error = parser.errorText();
        return result;
    }
    if (parser.isSet(QStringLiteral("help")) || parser.isSet(QStringLiteral("help-all")))
    {
        result.status = ParseResult::Status::Help;
        return result;
    }
    if (parser.isSet(versionOption))
    {
        result.status = ParseResult::Status::Version;
        return result;
    }

    const bool install = parser.isSet(installOption);
    const bool settings = parser.isSet(settingsOption);
    QStringList packages = parser.positionalArguments();
    packages.removeDuplicates();

    if (install && settings)
    {
        result.error = tr("--install and --settings cannot be combined");
    }
    else if (!install && !packages.isEmpty())
    {
        result.error = tr("unexpected argument \"%1\" (package names follow --install)").arg(packages.first());
    }
    else
    {
        result.request.action = install ? LaunchRequest::Action::Install
            : settings                  ? LaunchRequest::Action::OpenSettings
                                        : LaunchRequest::Action::Show;
        result.request.packages = packages;
        result.error = validate(result.request);
    }
    if (!result.error.isEmpty())
    {
        result.status = ParseResult::Status::Error;
        result.request = { };
    }
    return result;
}

QString usageText()
{
    QCommandLineParser parser;
    configure(parser);
    return parser.helpText();
}

QByteArray encode(const LaunchRequest& request)
{
    QByteArray message = header + '\n';
    message += "action " + actionName(request.action).toUtf8() + '\n';
    if (!request.activationToken.isEmpty())
    {
        message += "token " + request.activationToken.toUtf8() + '\n';
    }
    for (const QString& name : request.packages)
    {
        message += "package " + name.toUtf8() + '\n';
    }
    return message + '\n';
}

bool isComplete(const QByteArray& buffer)
{
    return buffer.endsWith("\n\n");
}

DecodeResult decode(const QByteArray& message)
{
    if (message.size() > maxMessageSize)
    {
        return decodeError(tr("message too long"));
    }
    if (!isComplete(message))
    {
        return decodeError(tr("incomplete message"));
    }
    // The terminating empty line is not a line of the message.
    const QList<QByteArray> lines = message.chopped(2).split('\n');
    if (lines.isEmpty() || lines.first() != header)
    {
        return decodeError(tr("not an explorer request"));
    }

    DecodeResult result;
    bool sawAction = false;
    bool sawToken = false;
    for (qsizetype i = 1; i < lines.size(); ++i)
    {
        const QByteArray& line = lines[i];
        const qsizetype space = line.indexOf(' ');
        if (space <= 0)
        {
            return decodeError(tr("malformed line %1").arg(i + 1));
        }
        const QByteArray key = line.left(space);
        const QString value = QString::fromUtf8(line.mid(space + 1));
        if (key == "action" && !sawAction)
        {
            sawAction = true;
            if (!actionFromName(value, result.request.action))
            {
                return decodeError(tr("unknown action"));
            }
        }
        else if (key == "token" && !sawToken)
        {
            sawToken = true;
            result.request.activationToken = value;
        }
        else if (key == "package")
        {
            if (result.request.packages.size() >= maxPackages)
            {
                return decodeError(tr("too many packages (at most %1)").arg(maxPackages));
            }
            result.request.packages.append(value);
        }
        else
        {
            return decodeError(tr("unexpected line %1").arg(i + 1));
        }
    }
    if (!sawAction)
    {
        return decodeError(tr("no action"));
    }
    result.error = validate(result.request);
    if (!result.error.isEmpty())
    {
        result.request = { };
        return result;
    }
    result.ok = true;
    return result;
}

QByteArray okReply()
{
    return QByteArrayLiteral("ok\n");
}

QByteArray errorReply(const QString& error)
{
    // One line, whatever the text holds.
    QString text = error;
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return "error " + text.toUtf8() + '\n';
}

}  // namespace LaunchRequests
