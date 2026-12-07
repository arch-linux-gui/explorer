#ifndef PROC_SCAN_H
#define PROC_SCAN_H

#include <QString>

namespace ProcScan
{

// True if some process under `procRoot` (normally "/proc") has the command
// name `comm` (as in /proc/<pid>/comm). Taking the root as a parameter lets
// tests use a fake tree.
[[nodiscard]] bool isProcessRunning(const QString& procRoot, const QString& comm);

}  // namespace ProcScan

#endif  // PROC_SCAN_H
