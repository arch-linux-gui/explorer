#include "system_check_settings.h"

#include "../core/system_checks.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace
{

const QString staleHoursKey = QStringLiteral("systemChecks/staleDatabaseHours");

}  // namespace

SystemCheckPreferences& SystemCheckPreferences::instance()
{
    static SystemCheckPreferences preferences;
    return preferences;
}

int SystemCheckPreferences::staleHours() const
{
    const int hours = QSettings().value(staleHoursKey, SystemChecks::defaultStaleHours).toInt();
    return std::clamp(hours, minStaleHours, maxStaleHours);
}

void SystemCheckPreferences::setStaleHours(int hours)
{
    hours = std::clamp(hours, minStaleHours, maxStaleHours);
    if (hours == staleHours())
    {
        return;
    }
    QSettings().setValue(staleHoursKey, hours);
    emit staleHoursChanged(hours);
}

SystemCheckSettingsGroup::SystemCheckSettingsGroup(QWidget* parent)
    : QGroupBox(tr("System Checks"), parent)
{
    auto* layout = new QVBoxLayout(this);

    auto* description = new QLabel(tr("At startup Explorer checks that packages can be installed: signing keys, "
                                      "the package database lock, package lists and mirrors."),
                                   this);
    description->setWordWrap(true);
    description->setProperty("class", "settings-description");
    layout->addWidget(description);

    auto* row = new QHBoxLayout();
    auto* label = new QLabel(tr("Warn when the package lists are older than:"), this);
    label->setProperty("class", "settings-section-label");
    row->addWidget(label);
    row->addStretch();

    auto* hours = new QSpinBox(this);
    hours->setRange(SystemCheckPreferences::minStaleHours, SystemCheckPreferences::maxStaleHours);
    hours->setSuffix(tr(" hours"));
    hours->setValue(SystemCheckPreferences::instance().staleHours());
    hours->setToolTip(tr("Out-of-date package lists are only a warning: \"Update System\" downloads new ones and "
                         "updates the system."));
    connect(hours,
            &QSpinBox::valueChanged,
            this,
            [](int value) { SystemCheckPreferences::instance().setStaleHours(value); });
    row->addWidget(hours);
    layout->addLayout(row);
}
