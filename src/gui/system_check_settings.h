#ifndef SYSTEM_CHECK_SETTINGS_H
#define SYSTEM_CHECK_SETTINGS_H

#include <QGroupBox>
#include <QObject>

/**
 * @brief The system checks' user setting: how old the package lists may get
 * before the strip warns that they are out of date. Stored with QSettings.
 * GUI thread only.
 */
class SystemCheckPreferences : public QObject
{
    Q_OBJECT

public:
    static constexpr int minStaleHours = 1;
    static constexpr int maxStaleHours = 24 * 30;

    static SystemCheckPreferences& instance();

    ~SystemCheckPreferences() override = default;
    SystemCheckPreferences(const SystemCheckPreferences&) = delete;
    SystemCheckPreferences& operator=(const SystemCheckPreferences&) = delete;

    // SystemChecks::defaultStaleHours unless the user changed it.
    [[nodiscard]] int staleHours() const;
    void setStaleHours(int hours);

signals:
    void staleHoursChanged(int hours);

private:
    SystemCheckPreferences() = default;
};

/**
 * @brief The "System Checks" group of the Settings page.
 */
class SystemCheckSettingsGroup : public QGroupBox
{
    Q_OBJECT

public:
    explicit SystemCheckSettingsGroup(QWidget* parent = nullptr);
    ~SystemCheckSettingsGroup() override = default;
};

#endif  // SYSTEM_CHECK_SETTINGS_H
