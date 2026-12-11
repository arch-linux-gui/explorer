#include "proc_scan.h"

#include <QDir>
#include <QFile>

namespace ProcScan
{

bool isProcessRunning(const QString& procRoot, const QString& comm)
{
    const QDir root(procRoot);
    const QStringList entries = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& entry : entries)
    {
        bool isPid = false;
        entry.toLongLong(&isPid);
        if (!isPid)
        {
            continue;
        }
        QFile file(root.filePath(entry + QStringLiteral("/comm")));
        if (file.open(QIODevice::ReadOnly) && QString::fromUtf8(file.readAll()).trimmed() == comm)
        {
            return true;
        }
    }
    return false;
}

}  // namespace ProcScan
