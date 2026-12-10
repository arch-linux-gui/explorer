#ifndef ACTION_GATE_H
#define ACTION_GATE_H

#include "../core/system_checks.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class QAbstractButton;

/**
 * @brief Disables package action buttons while a system check blocks them.
 *
 * A guarded button stays disabled, with the reason as its tooltip, while
 * SystemChecks::blockingReason() names one for its operation (install,
 * remove or upgrade). The button's owner keeps calling setEnabled() as
 * before. The gate disables a button the way a disabled parent does: Qt's
 * WA_ForceDisabled keeps saying what the owner asked for, also for calls
 * made while blocked, and that state and the old tooltip come back once
 * nothing blocks. Browsing and search are never affected.
 *
 * SystemCheckStrip feeds it the results. GUI thread only.
 */
class ActionGate : public QObject
{
    Q_OBJECT

public:
    static ActionGate& instance();

    ~ActionGate() override = default;
    ActionGate(const ActionGate&) = delete;
    ActionGate& operator=(const ActionGate&) = delete;

    // Until the button is destroyed.
    void guard(QAbstractButton* button, SystemChecks::Operation operation);

    void setResults(const QList<SystemChecks::Result>& results);
    // Empty if `operation` may run.
    [[nodiscard]] QString reason(SystemChecks::Operation operation) const;

signals:
    void changed();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Guarded
    {
        QPointer<QAbstractButton> button;
        SystemChecks::Operation operation = SystemChecks::Operation::Install;
        bool blocked = false;
        // The owner's tooltip, restored when no longer blocked.
        QString toolTip;
    };

    ActionGate() = default;

    void apply(Guarded& guarded);
    // Disables the button but keeps WA_ForceDisabled, the owner's request.
    void disableKeepingRequest(QAbstractButton* button);
    Guarded* find(const QObject* button);

    QList<Guarded> m_guarded;
    // Nothing blocked until the first results arrive.
    QList<SystemChecks::Result> m_results;
    // Set while the gate itself calls setEnabled().
    bool m_applying = false;
};

#endif  // ACTION_GATE_H
