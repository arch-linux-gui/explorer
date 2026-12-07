#ifndef TEST_APP_H
#define TEST_APP_H

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <functional>

// Shared helpers for tests that need a Qt event loop.
namespace TestApp
{

inline void ensure()
{
    if (!QCoreApplication::instance())
    {
        static int argc = 1;
        static char name[] = "explorer_tests";
        static char* argv[] = { name, nullptr };
        new QCoreApplication(argc, argv);  // intentionally leaked: lives for the test run
    }
}

// Runs the event loop until `done` returns true or `timeoutMs` pass.
inline bool waitFor(const std::function<bool()>& done, int timeoutMs = 5000)
{
    QTimer timeout;
    timeout.setSingleShot(true);
    timeout.start(timeoutMs);
    while (!done() && timeout.isActive())
    {
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    }
    return done();
}

}  // namespace TestApp

#endif  // TEST_APP_H
