#include "reload_scheduler.h"

bool ReloadScheduler::request(bool operationRunning)
{
    if (m_running || operationRunning)
    {
        m_pending = true;
        return false;
    }
    m_pending = false;
    m_running = true;
    return true;
}

bool ReloadScheduler::finish(bool operationRunning)
{
    m_running = false;
    if (!m_pending || operationRunning)
    {
        return false;
    }
    m_pending = false;
    m_running = true;
    return true;
}
