#ifndef HELPER_CONFIG_H
#define HELPER_CONFIG_H

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <sys/types.h>

// Where explorer-helper finds pacman and its files. The defaults are the
// production paths; the EXPLORER_HELPER_* overrides exist only for tests and
// are honoured only together with --session-bus, which root may not use.
struct HelperConfig
{
    bool sessionBus = false;
    QString pacman = QStringLiteral("/usr/bin/pacman");
    QString pacmanKey = QStringLiteral("/usr/bin/pacman-key");
    QString pacmanConf = QStringLiteral("/etc/pacman.conf");
    QString dbPath;  // empty: DBPath from pacmanConf
    QString stagingDir = QStringLiteral("/var/cache/explorer-helper");
    QString procRoot = QStringLiteral("/proc");
    int idleTimeoutMs = 60 * 1000;
};

struct HelperConfigResult
{
    bool ok = false;
    HelperConfig config;
    QString error;
};

// `arguments` excludes argv[0].
[[nodiscard]] HelperConfigResult
resolveHelperConfig(const QStringList& arguments, const QProcessEnvironment& environment, uid_t effectiveUid);

#endif  // HELPER_CONFIG_H
