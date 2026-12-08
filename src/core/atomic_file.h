#ifndef ATOMIC_FILE_H
#define ATOMIC_FILE_H

#include <QByteArray>
#include <QString>

#include <sys/types.h>

namespace AtomicFile
{

// Replaces `path` with `contents` so that readers only ever see the old or
// the new file, never a partial one: the data goes to a fresh temporary file
// in the same directory (O_EXCL, never a predictable name), which is fsync'd,
// given `mode` and rename()d over `path`; the directory is fsync'd last.
//
// If `backupPath` is not empty and `path` exists, the current contents are
// first saved to `backupPath` the same way.
//
// On failure nothing is replaced, the temporary file is removed and `error`
// (if given) says why.
[[nodiscard]] bool replace(const QString& path,
                           const QByteArray& contents,
                           mode_t mode,
                           const QString& backupPath = QString(),
                           QString* error = nullptr);

}  // namespace AtomicFile

#endif  // ATOMIC_FILE_H
