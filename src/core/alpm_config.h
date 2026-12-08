#ifndef ALPM_CONFIG_H
#define ALPM_CONFIG_H

#include <QString>
#include <QStringList>

/**
 * @brief The subset of pacman.conf that AlpmWrapper needs to open the
 * databases the same way pacman does: RootDir, DBPath and the repository
 * sections in file order (pacman uses the first repository that has a
 * package, so the order matters).
 */
struct AlpmConfig
{
    QString rootDir = QStringLiteral("/");
    QString dbPath = QStringLiteral("/var/lib/pacman/");
    QStringList repositories;
    // Package caches: a package already in one is not downloaded again,
    // which the transaction preview's download size takes into account.
    QStringList cacheDirs;
};

// Pure parser for pacman.conf contents (Include files are not followed; they
// only carry Server lines, which reading the local databases doesn't need).
// Every section other than [options] is a repository, in file order, without
// duplicates. When DBPath is unset it defaults to <RootDir>/var/lib/pacman/,
// as in pacman. CacheDir may repeat; without one it is /var/cache/pacman/pkg/.
[[nodiscard]] AlpmConfig parseAlpmConfig(const QString& contents);

#endif  // ALPM_CONFIG_H
