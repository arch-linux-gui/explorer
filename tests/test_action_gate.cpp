#include "../src/gui/action_gate.h"

#include <QApplication>
#include <QPushButton>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <memory>

using SystemChecks::Level;
using SystemChecks::Operation;

namespace
{

void ensureApplication()
{
    if (!QApplication::instance())
    {
        if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        {
            qputenv("QT_QPA_PLATFORM", "offscreen");
        }
        static int argc = 1;
        static char name[] = "explorer_gui_tests";
        static char* argv[] = { name, nullptr };
        new QApplication(argc, argv);  // intentionally leaked: lives for the test run
    }
}

QList<SystemChecks::Result> lockHeld()
{
    QList<SystemChecks::Result> results = SystemChecks::pendingResults();
    for (SystemChecks::Result& result : results)
    {
        result.level = Level::Ok;
    }
    results[1] = SystemChecks::lockResult(true, true);
    return results;
}

QList<SystemChecks::Result> neverSynced()
{
    QList<SystemChecks::Result> results = lockHeld();
    results[1] = SystemChecks::lockResult(false, false);
    results[2] = SystemChecks::databasesResult(
        { SystemChecks::Database { .repository = "core", .exists = false, .modified = { } } }, { }, 24);
    return results;
}

QList<SystemChecks::Result> allOk()
{
    QList<SystemChecks::Result> results = lockHeld();
    results[1] = SystemChecks::lockResult(false, false);
    return results;
}

}  // namespace

TEST_CASE("ActionGate keeps a guarded button disabled while blocked", "[action_gate]")
{
    ensureApplication();
    ActionGate& gate = ActionGate::instance();
    gate.setResults(allOk());

    QWidget window;
    auto* install = new QPushButton("Install", &window);
    install->setToolTip("Install this package");
    gate.guard(install, Operation::Install);
    REQUIRE(install->isEnabled());

    gate.setResults(lockHeld());
    REQUIRE_FALSE(install->isEnabled());
    REQUIRE(install->toolTip().contains("Another package manager"));

    // The owner enabling it does not get past the gate...
    install->setEnabled(true);
    REQUIRE_FALSE(install->isEnabled());

    // ...but what it asked for comes back once nothing blocks.
    gate.setResults(allOk());
    REQUIRE(install->isEnabled());
    REQUIRE(install->toolTip() == "Install this package");

    // An owner that disabled it while blocked keeps it disabled.
    gate.setResults(lockHeld());
    install->setEnabled(false);
    gate.setResults(allOk());
    REQUIRE_FALSE(install->isEnabled());
    install->setEnabled(true);
    REQUIRE(install->isEnabled());
}

TEST_CASE("ActionGate blocks per operation and forgets destroyed buttons", "[action_gate]")
{
    ensureApplication();
    ActionGate& gate = ActionGate::instance();
    gate.setResults(allOk());

    QWidget window;
    auto* install = new QPushButton("Install", &window);
    auto* upgrade = new QPushButton("Update All", &window);
    gate.guard(install, Operation::Install);
    gate.guard(upgrade, Operation::Upgrade);

    // Never-downloaded package lists: pacman -Syu is the fix.
    gate.setResults(neverSynced());
    REQUIRE_FALSE(install->isEnabled());
    REQUIRE(upgrade->isEnabled());
    REQUIRE(gate.reason(Operation::Upgrade).isEmpty());

    // A disabled parent does not change what the owner asked for.
    window.setEnabled(false);
    window.setEnabled(true);
    gate.setResults(allOk());
    REQUIRE(install->isEnabled());

    delete upgrade;
    gate.setResults(lockHeld());  // must not touch the deleted button
    REQUIRE_FALSE(install->isEnabled());
    gate.setResults(allOk());
}
