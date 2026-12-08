#include "package_details_launcher.h"
#include "../core/aur_helper.h"
#include "../utils/logging.h"
#include "package_details_dialog.h"
#include <QWidget>

PackageDetailsLauncher::PackageDetailsLauncher(QWidget* dialogParent)
    : QObject(dialogParent)
    , m_dialogParent(dialogParent)
    , m_aurHelper(new AurHelper(this))
{
    connect(m_aurHelper, &AurHelper::infoReceived, this, &PackageDetailsLauncher::onInfoReceived);
    connect(m_aurHelper, &AurHelper::infoFailed, this, &PackageDetailsLauncher::onInfoFailed);
}

void PackageDetailsLauncher::open(const PackageInfo& info)
{
    if (m_requestId != 0)
    {
        m_aurHelper->cancel(m_requestId);
        m_requestId = 0;
    }

    if (info.repository.compare(QLatin1String("aur"), Qt::CaseInsensitive) != 0)
    {
        showDialog(info);
        return;
    }

    // Full details (maintainer, URL, dependencies) come from the AUR RPC.
    m_pending = info;
    m_requestId = m_aurHelper->requestInfo({ info.name });
}

void PackageDetailsLauncher::onInfoReceived(quint64 requestId, const QVector<PackageInfo>& packages)
{
    if (requestId != m_requestId)
    {
        return;
    }
    m_requestId = 0;

    for (const auto& pkg : packages)
    {
        if (pkg.name == m_pending.name)
        {
            showDialog(pkg);
            return;
        }
    }

    spdlog::warn("{}", QString("%1 not found in the AUR; showing basic info").arg(m_pending.name).toStdString());
    showDialog(m_pending);
}

void PackageDetailsLauncher::onInfoFailed(quint64 requestId, const QString& message)
{
    if (requestId != m_requestId)
    {
        return;
    }
    m_requestId = 0;

    spdlog::warn("{}", QString("Failed to fetch AUR details for %1: %2").arg(m_pending.name, message).toStdString());
    showDialog(m_pending);
}

void PackageDetailsLauncher::showDialog(const PackageInfo& info)
{
    auto* dialog = new PackageDetailsDialog(info, m_dialogParent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::finished, this, [this, info](int result) { emit dialogFinished(info, result); });
    dialog->open();
}
