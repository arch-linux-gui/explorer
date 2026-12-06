#include "pacman_conf.h"
#include "../utils/logging.h"

#include <QProcess>

namespace PacmanConf
{

bool isMultilibEnabled(const QString& contents)
{
    bool inMultilibSection = false;

    const QStringList lines = contents.split('\n');
    for (const QString& rawLine : lines)
    {
        const QString line = rawLine.trimmed();

        // Check for [multilib] section header
        if (line == "[multilib]")
        {
            inMultilibSection = true;
            continue;
        }

        // If we found [multilib] section, check if it's not commented
        if (inMultilibSection && !line.isEmpty() && !line.startsWith("#"))
        {
            // If we find Include directive, multilib is enabled
            if (line.startsWith("Include"))
            {
                return true;
            }
        }

        // If we hit another section, stop
        if (inMultilibSection && line.startsWith("[") && line != "[multilib]")
        {
            break;
        }
    }

    return false;
}

bool isChaoticAurEnabled(const QString& contents)
{
    bool inChaoticAurSection = false;

    const QStringList lines = contents.split('\n');
    for (const QString& rawLine : lines)
    {
        const QString line = rawLine.trimmed();

        // Check for [chaotic-aur] section header
        if (line == "[chaotic-aur]")
        {
            inChaoticAurSection = true;
            continue;
        }

        // If we found [chaotic-aur] section, check if it's not commented
        if (inChaoticAurSection && !line.isEmpty() && !line.startsWith("#"))
        {
            // If we find Include or Server directive, chaotic-aur is enabled
            if (line.startsWith("Include") || line.startsWith("Server"))
            {
                return true;
            }
        }

        // If we hit another section, stop
        if (inChaoticAurSection && line.startsWith("[") && line != "[chaotic-aur]")
        {
            break;
        }
    }

    return false;
}

bool writeSystemConfig(const QStringList& lines)
{
    QByteArray contents;
    for (const QString& line : lines)
    {
        contents += line.toUtf8();
        contents += '\n';
    }

    QProcess process;
    process.start("pkexec",
                  { "install", "-m", "644", "-o", "root", "-g", "root", "--", "/dev/stdin", "/etc/pacman.conf" });
    if (!process.waitForStarted())
    {
        spdlog::error("{}", QString("Failed to start pkexec: %1").arg(process.errorString()).toStdString());
        return false;
    }

    process.write(contents);
    process.closeWriteChannel();

    // No timeout: the user may take a while to answer the polkit dialog, and
    // a timeout would kill pkexec mid-copy when `process` goes out of scope.
    if (!process.waitForFinished(-1) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
    {
        spdlog::error("{}",
                      QString("Failed to write /etc/pacman.conf (exit code %1): %2")
                          .arg(process.exitCode())
                          .arg(QString::fromUtf8(process.readAllStandardError()).trimmed())
                          .toStdString());
        return false;
    }

    return true;
}

}  // namespace PacmanConf
