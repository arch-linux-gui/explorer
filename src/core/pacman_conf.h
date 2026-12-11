#ifndef PACMAN_CONF_H
#define PACMAN_CONF_H

#include <QString>
#include <QStringList>

// Pure section-scanning helpers for pacman.conf content. Take the file
// contents as a QString rather than a path so callers (and tests) can feed
// in fixture text instead of hitting /etc/pacman.conf directly. Changes to
// /etc/pacman.conf are made by explorer-helper (SetRepositoryEnabled).
namespace PacmanConf
{

// True if an active [repository] header is followed, before the next header,
// by an active Include or Server line (what pacman needs to use it).
[[nodiscard]] bool isRepositoryEnabled(const QString& contents, const QString& repository);

[[nodiscard]] bool isMultilibEnabled(const QString& contents);
[[nodiscard]] bool isChaoticAurEnabled(const QString& contents);

}  // namespace PacmanConf

#endif  // PACMAN_CONF_H
