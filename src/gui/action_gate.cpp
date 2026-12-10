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
        .wanted = !button->testAttribute(Qt::WA_ForceDisabled),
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
            // The owner called setEnabled() (or a parent changed): remember
            // what it asked for, and keep the button disabled if blocked.
            guarded->wanted = !guarded->button->testAttribute(Qt::WA_ForceDisabled);
            if (guarded->blocked && guarded->wanted)
            {
                m_applying = true;
                guarded->button->setEnabled(false);
                m_applying = false;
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
    m_applying = true;
    if (!blockedBy.isEmpty())
    {
        if (!guarded.blocked)
        {
            guarded.toolTip = button->toolTip();
        }
        button->setToolTip(blockedBy);
        button->setEnabled(false);
        guarded.blocked = true;
    }
    else if (guarded.blocked)
    {
        button->setToolTip(guarded.toolTip);
        button->setEnabled(guarded.wanted);
        guarded.blocked = false;
    }
    m_applying = false;
}

ActionGate::Guarded* ActionGate::find(const QObject* button)
{
    const auto it = std::find_if(
        m_guarded.begin(), m_guarded.end(), [button](const Guarded& g) { return g.button.data() == button; });
    return it != m_guarded.end() ? &*it : nullptr;
}
