#include "helper_operations.h"

#include "helper_client.h"

HelperClientOperations::HelperClientOperations(QObject* parent)
    : HelperOperations(parent)
    , m_client(new HelperClient(this))
{
    connectClient();
}

HelperClientOperations::HelperClientOperations(const QDBusConnection& connection, QObject* parent)
    : HelperOperations(parent)
    , m_client(new HelperClient(connection, this))
{
    connectClient();
}

void HelperClientOperations::connectClient()
{
    connect(m_client, &HelperClient::operationStarted, this, &HelperOperations::operationStarted);
    connect(m_client, &HelperClient::operationOutput, this, &HelperOperations::operationOutput);
    connect(m_client, &HelperClient::operationProgress, this, &HelperOperations::operationProgress);
    connect(m_client, &HelperClient::operationFinished, this, &HelperOperations::operationFinished);
    connect(m_client,
            &HelperClient::requestFailed,
            this,
            [this](HelperClient::RequestId request, HelperClient::RequestError, const QString& message)
            { emit requestFailed(request, message); });
}

HelperOperations::RequestId HelperClientOperations::install(const QStringList& names, bool asDeps)
{
    return m_client->install(names, asDeps);
}

HelperOperations::RequestId HelperClientOperations::upgradeAndInstallDeps(const QStringList& names)
{
    return m_client->upgradeAndInstallDeps(names);
}

HelperOperations::RequestId HelperClientOperations::installBuilt(const QList<QDBusUnixFileDescriptor>& packageFiles,
                                                                 bool asDeps)
{
    return m_client->installBuilt(packageFiles, asDeps);
}

HelperOperations::RequestId HelperClientOperations::upgrade()
{
    return m_client->upgrade();
}

HelperOperations::RequestId HelperClientOperations::cancel(const QString& operationId)
{
    return m_client->cancel(operationId);
}
