#ifndef AUR_BACKEND_H
#define AUR_BACKEND_H

#include <QObject>
#include <QString>

/**
 * @brief How PackageManager installs and upgrades AUR packages.
 *
 * Repository operations always go through explorer-helper; AUR operations
 * need a build step as the user first, so they are delegated to an
 * AurBackend (AurPipelineBackend). PackageManager starts at most one
 * operation at a time and forwards the signals as its own.
 *
 * Contract: after install() or upgradeAll() the backend emits output()
 * chunks and then exactly one of finished() (the operation ran) or
 * failedToStart() (nothing was done). cancel() asks the running operation
 * to stop; the result still arrives through finished(). A backend may also
 * emit progress(): the operation's status text and overall percentage (-1
 * while unknown), each time it changes.
 */
class AurBackend : public QObject
{
    Q_OBJECT

public:
    explicit AurBackend(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
    ~AurBackend() override = default;

    // Short name for logs and messages.
    [[nodiscard]] virtual QString name() const = 0;

    // Install one AUR package, or update it to the newest version, with any
    // dependencies it needs. packageName is already validated.
    virtual void install(const QString& packageName) = 0;
    // Bring all repository and AUR packages up to date.
    virtual void upgradeAll() = 0;
    virtual void cancel() = 0;
    [[nodiscard]] virtual bool isRunning() const = 0;

signals:
    void output(const QString& text);
    void progress(const QString& text, int percent);
    void finished(bool success, const QString& message);
    void failedToStart(const QString& error);
};

#endif  // AUR_BACKEND_H
