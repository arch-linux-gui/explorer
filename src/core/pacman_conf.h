#ifndef PACMAN_CONF_H
#define PACMAN_CONF_H

#include <QString>
#include <QStringList>

// Pure section-scanning helpers for pacman.conf content. Take the file
// contents as a QString rather than a path so callers (and tests) can feed
// in fixture text instead of hitting /etc/pacman.conf directly.
namespace PacmanConf
{

bool isMultilibEnabled(const QString& contents);
bool isChaoticAurEnabled(const QString& contents);

// Replace /etc/pacman.conf with `lines` (each written with a trailing '\n').
// The contents are piped to `pkexec install -m644 /dev/stdin /etc/pacman.conf`,
// so no file in a shared directory (such as /tmp) is ever read by root.
// Blocks until the polkit prompt is answered and the copy finishes. Returns
// false if pkexec could not start, was dismissed, or install failed.
[[nodiscard]] bool writeSystemConfig(const QStringList& lines);

}  // namespace PacmanConf

#endif  // PACMAN_CONF_H
