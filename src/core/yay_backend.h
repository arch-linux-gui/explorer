#ifndef YAY_BACKEND_H
#define YAY_BACKEND_H

#include "aur_backend.h"
#include "output_tail.h"

#include <QProcess>

/**
 * @brief AurBackend that runs yay as the user.
 *
 * yay elevates its own pacman calls with `--sudo pkexec`
 * (PackageCommands::yayInstall/yayUpgradeAll). Cancelling sends SIGTERM to
 * our own yay child only.
 */
class YayBackend : public AurBackend
{
    Q_OBJECT

public:
    explicit YayBackend(QObject* parent = nullptr);
    ~YayBackend() override;

    // True if yay is on PATH.
    [[nodiscard]] static bool isAvailable();

    [[nodiscard]] QString name() const override;
    void install(const QString& packageName) override;
    void upgradeAll() override;
    void cancel() override;
    [[nodiscard]] bool isRunning() const override;

private:
    void start(const QString& program, const QStringList& arguments);
    void onFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void onErrorOccurred(QProcess::ProcessError error);
    void onReadyRead();

    QProcess* m_process;
    OutputTail m_outputTail;
    bool m_cancelRequested = false;
};

#endif  // YAY_BACKEND_H
