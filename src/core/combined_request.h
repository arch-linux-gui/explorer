#ifndef COMBINED_REQUEST_H
#define COMBINED_REQUEST_H

#include <QString>
#include <QVector>
#include <QtGlobal>
#include <utility>

/**
 * @brief State of one request answered in two parts: a local part (libalpm,
 * computed on a worker thread) and an AUR part (network).
 *
 * Each start() opens a new generation. Answers carry the generation they were
 * started for; answers for an older generation are dropped, so a slow earlier
 * request can never overwrite the results of a newer one. Each part is taken
 * once per generation.
 *
 * Pure value type, no Qt event loop: the widget owns one and feeds it from
 * QFutureWatcher / AurHelper signals on the GUI thread.
 */
template <typename T>
class CombinedRequest
{
public:
    // Starts a new generation and forgets everything from the previous one.
    quint64 start()
    {
        ++m_generation;
        m_local.clear();
        m_remote.clear();
        m_remoteError.clear();
        m_localDone = false;
        m_remoteDone = false;
        return m_generation;
    }

    [[nodiscard]] quint64 generation() const { return m_generation; }
    [[nodiscard]] bool isCurrent(quint64 generation) const { return generation != 0 && generation == m_generation; }

    // Each returns false (and changes nothing) for a stale generation or a
    // part that was already answered.
    [[nodiscard]] bool setLocal(quint64 generation, QVector<T> items)
    {
        if (!isCurrent(generation) || m_localDone)
        {
            return false;
        }
        m_local = std::move(items);
        m_localDone = true;
        return true;
    }

    [[nodiscard]] bool setRemote(quint64 generation, QVector<T> items)
    {
        if (!isCurrent(generation) || m_remoteDone)
        {
            return false;
        }
        m_remote = std::move(items);
        m_remoteDone = true;
        return true;
    }

    [[nodiscard]] bool setRemoteFailed(quint64 generation, const QString& error)
    {
        if (!isCurrent(generation) || m_remoteDone)
        {
            return false;
        }
        m_remote.clear();
        m_remoteError = error.isEmpty() ? QStringLiteral("unknown error") : error;
        m_remoteDone = true;
        return true;
    }

    [[nodiscard]] bool localDone() const { return m_localDone; }
    [[nodiscard]] bool remoteDone() const { return m_remoteDone; }
    [[nodiscard]] bool isComplete() const { return m_localDone && m_remoteDone; }
    [[nodiscard]] bool remoteFailed() const { return !m_remoteError.isEmpty(); }
    [[nodiscard]] const QString& remoteError() const { return m_remoteError; }
    // The two parts on their own, for callers that merge them differently.
    [[nodiscard]] const QVector<T>& local() const { return m_local; }
    [[nodiscard]] const QVector<T>& remote() const { return m_remote; }

    // Local results first, then whatever the AUR part returned so far. A failed
    // AUR part contributes nothing but keeps the local results.
    [[nodiscard]] QVector<T> results() const
    {
        QVector<T> all = m_local;
        all.append(m_remote);
        return all;
    }

private:
    quint64 m_generation = 0;
    QVector<T> m_local;
    QVector<T> m_remote;
    QString m_remoteError;
    bool m_localDone = false;
    bool m_remoteDone = false;
};

#endif  // COMBINED_REQUEST_H
