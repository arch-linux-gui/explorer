#ifndef PACMAN_CONF_EDIT_H
#define PACMAN_CONF_EDIT_H

#include <QString>
#include <QStringList>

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
// commented block ends at the first blank line or the next header). If that
// still leaves no Include/Server line, the lines of `defaultBody` are added
// below the header, except directives the section already sets. If there is
// no section at all, "[repository]" followed by `defaultBody` is appended at
// the end of the file. Already enabled sections are left alone.
//
// `defaultBody` holds whole directive lines, e.g. { "Include = /etc/pacman.d/
// mirrorlist" } or { "SigLevel = ...", "Server = ..." }, and must contain an
// Include or Server line.
//
// Disabling comments out every active [repository] header and the active
// lines below it up to the next header.
//
// Everything else, including the trailing newline, is preserved byte for byte.
[[nodiscard]] QString
setRepositoryEnabled(const QString& contents, const QString& repository, bool enabled, const QStringList& defaultBody);

// The DBPath set in [options], or pacman's default "/var/lib/pacman/".
[[nodiscard]] QString dbPath(const QString& contents);

}  // namespace PacmanConfEdit

#endif  // PACMAN_CONF_EDIT_H
