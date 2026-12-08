#ifndef PACKAGE_DETAILS_LAUNCHER_H
#define PACKAGE_DETAILS_LAUNCHER_H

#include "../utils/types.h"
#include <QObject>
#include <QVector>

class AurHelper;
class QWidget;

/**
 * @brief Opens PackageDetailsDialog for a clicked card without a nested event
 * loop.
 *
 * AUR packages are first completed from the AUR RPC (AurHelper::requestInfo,
 * asynchronous); if that fails the dialog shows the card's info. A new open()
 * cancels a lookup that is still pending. The dialog is shown with open()
 * (window-modal, deletes itself on close) and dialogFinished() reports how it
 * was closed.
 *
 * Memory: a Qt child of the dialog parent; m_aurHelper is a Qt child of this.
 */
class PackageDetailsLauncher : public QObject
{
    Q_OBJECT

public:
    explicit PackageDetailsLauncher(QWidget* dialogParent);
    ~PackageDetailsLauncher() override = default;

    void open(const PackageInfo& info);

signals:
    void dialogFinished(const PackageInfo& info, int result);

private:
    void onInfoReceived(quint64 requestId, const QVector<PackageInfo>& packages);
    void onInfoFailed(quint64 requestId, const QString& message);
    void showDialog(const PackageInfo& info);

    QWidget* m_dialogParent = nullptr;
    AurHelper* m_aurHelper = nullptr;
    PackageInfo m_pending;
    quint64 m_requestId = 0;  // 0: no lookup pending
};

#endif  // PACKAGE_DETAILS_LAUNCHER_H
