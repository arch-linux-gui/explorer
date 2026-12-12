#include "core/launch_request.h"
#include "core/single_instance.h"
#include "gui/mainwindow.h"
#include "utils/logging.h"
#include "utils/version.h"
#include <QApplication>
#include <QStyleFactory>
#include <QTimer>
#include <cstdio>

int main(int argc, char* argv[])
{
    // Parses and strips -v/-vv/-vvv and -D <N> before Qt ever sees argv.
    Log::init(argc, argv);

    // Read before Qt's platform plugin can take it: a second explorer
    // passes it on so the running one may raise its window (Wayland).
    const QString activationToken = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");

    QApplication app(argc, argv);

    // resources.qrc is compiled into the static `gui` library (0.3.2's
    // granular CMake split); a static lib's resource initializer is only
    // linked in if something references it, so it must be registered
    // explicitly here instead of relying on static init order.
    Q_INIT_RESOURCE(resources);

    // Set application metadata
    app.setApplicationName("Explorer");
    app.setApplicationVersion(APP_VERSION);
    app.setOrganizationName("Arch Linux GUI");

    // explorer [--install <pkg>...|--settings]; Qt's own options are gone.
    const LaunchRequests::ParseResult parsed = LaunchRequests::parseArguments(app.arguments());
    switch (parsed.status)
    {
    case LaunchRequests::ParseResult::Status::Help:
        std::fputs(qPrintable(LaunchRequests::usageText()), stdout);
        return 0;
    case LaunchRequests::ParseResult::Status::Version:
        std::printf("explorer %s\n", APP_VERSION);
        return 0;
    case LaunchRequests::ParseResult::Status::Error:
        std::fprintf(stderr, "explorer: %s\n\n%s", qPrintable(parsed.error), qPrintable(LaunchRequests::usageText()));
        return LaunchRequests::usageExitCode;
    case LaunchRequests::ParseResult::Status::Run:
        break;
    }

    // One explorer per user: hand the request to a running one and exit.
    LaunchRequest request = parsed.request;
    if (LaunchRequests::isValidActivationToken(activationToken))
    {
        request.activationToken = activationToken;
    }
    SingleInstance instance;
    const SingleInstance::StartResult started = instance.start(request);
    switch (started.role)
    {
    case SingleInstance::Role::Forwarded:
        spdlog::info("Explorer is already running; passed the request on");
        return 0;
    case SingleInstance::Role::Failed:
        std::fprintf(stderr, "explorer: %s\n", qPrintable(started.error));
        return 1;
    case SingleInstance::Role::Primary:
        if (!started.error.isEmpty())
        {
            spdlog::warn("Requests from other Explorer processes cannot be received: {}", started.error.toStdString());
        }
        break;
    }
    // This process's own token is Qt's, for its first window.
    request.activationToken.clear();

    // Set application style
    app.setStyle(QStyleFactory::create("Fusion"));

    spdlog::info("Starting Explorer");
    spdlog::info("{}", (QString("Qt version: %1").arg(qVersion())).toStdString());

    MainWindow window;
    QObject::connect(&instance, &SingleInstance::requestReceived, &window, &MainWindow::handleLaunchRequest);
    window.show();

    spdlog::info("Application window shown");

    if (request.action != LaunchRequest::Action::Show)
    {
        // Once the event loop runs and the window is up.
        QTimer::singleShot(0, &window, [&window, request]() { window.handleLaunchRequest(request); });
    }

    int result = app.exec();

    spdlog::info("Application exiting");
    return result;
}
