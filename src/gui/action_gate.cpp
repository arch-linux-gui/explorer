#include "action_gate.h"

#include <QAbstractButton>
#include <QEvent>

#include <algorithm>

ActionGate& ActionGate::instance()
{
    static ActionGate gate;
    return gate;
}

void ActionGate::guard(QAbstractButton* button, SystemChecks::Operation operation)
{
    if (!button || find(button))
    {
        return;
    }
    m_guarded.append(Guarded {
        .button = button,
        .operation = operation,
        .blocked = false,
        .toolTip = { },
    });
    button->installEventFilter(this);
    connect(
        button,
        &QObject::destroyed,
        this,
        [this](QObject* destroyed)
        { m_guarded.removeIf([destroyed](const Guarded& g) { return g.button.isNull() || g.button == destroyed; }); });
    apply(m_guarded.last());
}

void ActionGate::setResults(const QList<SystemChecks::Result>& results)
{
    m_results = results;
    m_guarded.removeIf([](const Guarded& g) { return g.button.isNull(); });
    for (Guarded& guarded : m_guarded)
    {
        apply(guarded);
    }
    emit changed();
}

QString ActionGate::reason(SystemChecks::Operation operation) const
{
    return SystemChecks::blockingReason(m_results, operation);
}

bool ActionGate::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::EnabledChange && !m_applying)
    {
        if (Guarded* guarded = find(watched))
        {
            // The owner (or a parent) enabled it while blocked.
            if (guarded->blocked && guarded->button->isEnabled())
            {
                disableKeepingRequest(guarded->button);
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void ActionGate::apply(Guarded& guarded)
{
    QAbstractButton* button = guarded.button;
    if (!button)
    {
        return;
    }
    const QString blockedBy = reason(guarded.operation);
    if (!blockedBy.isEmpty())
    {
        if (!guarded.blocked)
        {
            guarded.toolTip = button->toolTip();
        }
        button->setToolTip(blockedBy);
        disableKeepingRequest(button);
        guarded.blocked = true;
    }
    else if (guarded.blocked)
    {
        button->setToolTip(guarded.toolTip);
        guarded.blocked = false;
        m_applying = true;
        button->setEnabled(!button->testAttribute(Qt::WA_ForceDisabled));
        m_applying = false;
    }
}

void ActionGate::disableKeepingRequest(QAbstractButton* button)
{
    const bool ownerDisabled = button->testAttribute(Qt::WA_ForceDisabled);
    m_applying = true;
    button->setEnabled(false);
    // As for a child of a disabled widget: disabled, but not by request. An
    // owner's setEnabled(false) while blocked sets the flag again.
    button->setAttribute(Qt::WA_ForceDisabled, ownerDisabled);
    m_applying = false;
}

ActionGate::Guarded* ActionGate::find(const QObject* button)
{
    const auto it = std::find_if(
        m_guarded.begin(), m_guarded.end(), [button](const Guarded& g) { return g.button.data() == button; });
    return it != m_guarded.end() ? &*it : nullptr;
}
