#include "../src/daemon/proc_scan.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

namespace
{

void addProcess(const QTemporaryDir& root, const QString& pid, const QByteArray& comm)
{
    REQUIRE(QDir(root.path()).mkpath(pid));
    QFile file(root.filePath(pid + "/comm"));
    REQUIRE(file.open(QIODevice::WriteOnly));
    file.write(comm);
}

}  // namespace

TEST_CASE("ProcScan finds a process by comm in a fake /proc", "[proc_scan]")
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    addProcess(root, "1", "systemd\n");
    addProcess(root, "42", "pacman-key\n");
    addProcess(root, "self", "pacman\n");  // not a pid directory

    REQUIRE_FALSE(ProcScan::isProcessRunning(root.path(), "pacman"));

    addProcess(root, "4242", "pacman\n");
    REQUIRE(ProcScan::isProcessRunning(root.path(), "pacman"));
}

TEST_CASE("ProcScan treats a missing root as no processes", "[proc_scan]")
{
    REQUIRE_FALSE(ProcScan::isProcessRunning("/nonexistent-explorer-proc-root", "pacman"));
}
