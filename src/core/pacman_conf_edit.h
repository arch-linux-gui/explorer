#ifndef PACMAN_CONF_EDIT_H
#define PACMAN_CONF_EDIT_H

#include <QString>

// Pure transformations of pacman.conf text, used by the privileged helper to
// toggle repositories. Like PacmanConf, they take and return the file contents
// so they can be tested on fixture text; writing the result is the caller's
// job (see AtomicFile::replace).
namespace PacmanConfEdit
{

// Returns `contents` with the [repository] section enabled or disabled.
//
// Enabling uncomments the section header and, if the section has no active
// Include/Server line, its commented Include/Server/SigLevel/Usage lines (a
// commented block ends at the first blank line or the next header). If there
// is no section at all, "[repository]\nInclude = <defaultInclude>" is
// appended. Already enabled sections are left alone.
//
// Disabling comments out every active [repository] header and the active
// lines below it up to the next header.
//
// Everything else, including the trailing newline, is preserved byte for byte.
[[nodiscard]] QString
setRepositoryEnabled(const QString& contents, const QString& repository, bool enabled, const QString& defaultInclude);

// The DBPath set in [options], or pacman's default "/var/lib/pacman/".
[[nodiscard]] QString dbPath(const QString& contents);

}  // namespace PacmanConfEdit

#endif  // PACMAN_CONF_EDIT_H
