#include "system_check_strip.h"

#include "../core/package_manager.h"
#include "../utils/logging.h"
#include "action_gate.h"
#include "system_check_settings.h"

#include <QDBusConnection>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace
{

constexpr int hideDelayMs = 4000;
// While a lock is held or pacman-init.service runs.
constexpr int pollIntervalMs = 3000;
// On window activation, re-check if the last run is older than this.
constexpr qint64 activationRecheckMs = 5 * 60 * 1000;
constexpr int iconSize = 16;

// A window-modal message that does not block the event loop.
void showMessage(QWidget* parent,
                 QMessageBox::Icon icon,
                 const QString& title,
                 const QString& text,
                 const QString& details = QString())
{
    auto* box = new QMessageBox(icon, title, text, QMessageBox::Ok, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    if (!details.isEmpty())
    {
        box->setDetailedText(details);
    }
    box->open();
}

}  // namespace

// A spinner while a check is pending, otherwise a tick, warning or error icon.
class StatusIcon : public QWidget
{
public:
    explicit StatusIcon(QWidget* parent = nullptr)
        : QWidget(parent)
        , m_timer(new QTimer(this))
    {
        setFixedSize(iconSize, iconSize);
        m_timer->setInterval(80);
        connect(m_timer,
                &QTimer::timeout,
                this,
                [this]()
                {
                    m_angle = (m_angle + 30) % 360;
                    update();
                });
    }

    void setLevel(SystemChecks::Level level)
    {
        m_level = level;
        if (level == SystemChecks::Level::Pending)
        {
            m_timer->start();
        }
        else
        {
            m_timer->stop();
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (m_level == SystemChecks::Level::Pending)
        {
            QPen pen(palette().color(QPalette::Highlight), 2.0);
            pen.setCapStyle(Qt::RoundCap);
            painter.setPen(pen);
            // A 270-degree arc that turns; angles are in 1/16 degree.
            painter.drawArc(rect().adjusted(2, 2, -2, -2), -m_angle * 16, 270 * 16);
            return;
        }
        QStyle::StandardPixmap pixmap = QStyle::SP_DialogApplyButton;
        if (m_level == SystemChecks::Level::Warning)
        {
            pixmap = QStyle::SP_MessageBoxWarning;
        }
        else if (m_level == SystemChecks::Level::Blocking)
        {
            pixmap = QStyle::SP_MessageBoxCritical;
        }
        style()->standardIcon(pixmap, nullptr, this).paint(&painter, rect());
    }

private:
    QTimer* m_timer;
    SystemChecks::Level m_level = SystemChecks::Level::Pending;
    int m_angle = 0;
};

SystemCheckStrip::SystemCheckStrip(QWidget* parent)
    : SystemCheckStrip(SystemChecks::Paths(), parent)
{
}

SystemCheckStrip::SystemCheckStrip(const SystemChecks::Paths& paths, QWidget* parent)
    : QFrame(parent)
    , m_paths(paths)
    , m_hideTimer(new QTimer(this))
    , m_pollTimer(new QTimer(this))
    , m_helper(new HelperClient(this))
    , m_snapshotWatcher(new QFutureWatcher<SystemChecks::Snapshot>(this))
    , m_results(SystemChecks::pendingResults())
{
    setupUi();

    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(hideDelayMs);
    connect(m_hideTimer, &QTimer::timeout, this, &QWidget::hide);
    m_pollTimer->setSingleShot(true);
    m_pollTimer->setInterval(pollIntervalMs);
    connect(m_pollTimer, &QTimer::timeout, this, &SystemCheckStrip::recheck);

    connect(m_snapshotWatcher,
            &QFutureWatcher<SystemChecks::Snapshot>::finished,
            this,
            [this]()
            {
                m_snapshotReady = true;
                finishRunIfDone();
            });

    connect(m_helper, &HelperClient::operationStarted, this, &SystemCheckStrip::onHelperStarted);
    connect(m_helper, &HelperClient::operationFinished, this, &SystemCheckStrip::onHelperFinished);
    connect(m_helper, &HelperClient::requestFailed, this, &SystemCheckStrip::onHelperRequestFailed);
    connect(m_helper, &HelperClient::staleLockChecked, this, &SystemCheckStrip::onStaleLockChecked);

    // Every package operation may change what the checks see.
    PackageManager& manager = PackageManager::instance();
    connect(&manager, &PackageManager::operationStarted, this, &SystemCheckStrip::showResults);
    connect(&manager, &PackageManager::operationCompleted, this, &SystemCheckStrip::recheck);
    connect(&manager, &PackageManager::operationError, this, &SystemCheckStrip::recheck);

    connect(&SystemCheckPreferences::instance(),
            &SystemCheckPreferences::staleHoursChanged,
            this,
            &SystemCheckStrip::recheck);

    connect(qGuiApp,
            &QGuiApplication::applicationStateChanged,
            this,
            [this](Qt::ApplicationState state)
            {
                if (state == Qt::ApplicationActive && m_lastRun.isValid() && m_lastRun.elapsed() > activationRecheckMs)
                {
                    recheck();
                }
            });

    ActionGate::instance().setResults(m_results);
    showResults();
    startRun();
}

void SystemCheckStrip::setupUi()
{
    setObjectName("system-check-strip");
    // The card look of the Updates page's items (containers.qss).
    setProperty("class", "update-item");
    setAttribute(Qt::WA_StyledBackground, true);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 6, 6, 6);
    auto* rowsLayout = new QVBoxLayout();
    rowsLayout->setSpacing(4);
    layout->addLayout(rowsLayout, 1);

    for (int i = 0; i < m_results.size(); ++i)
    {
        Row row;
        row.widget = new QWidget(this);
        auto* rowLayout = new QHBoxLayout(row.widget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        row.icon = new StatusIcon(row.widget);
        rowLayout->addWidget(row.icon);
        row.text = new QLabel(row.widget);
        // Paths from pacman.conf and helper messages: never rich text.
        row.text->setTextFormat(Qt::PlainText);
        row.text->setWordWrap(true);
        rowLayout->addWidget(row.text, 1);
        row.button = new QPushButton(row.widget);
        row.button->hide();
        connect(row.button, &QPushButton::clicked, this, [this, i]() { onRowButton(i); });
        rowLayout->addWidget(row.button);
        rowsLayout->addWidget(row.widget);
        m_rows << row;
    }

    m_dismissButton = new QToolButton(this);
    m_dismissButton->setAutoRaise(true);
    m_dismissButton->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton, nullptr, this));
    m_dismissButton->setToolTip(tr("Hide these checks"));
    connect(m_dismissButton,
            &QToolButton::clicked,
            this,
            [this]()
            {
                m_dismissed = true;
                hide();
            });
    layout->addWidget(m_dismissButton, 0, Qt::AlignTop);
}

void SystemCheckStrip::recheck()
{
    startRun();
}

void SystemCheckStrip::startRun()
{
    if (m_running)
    {
        m_rerunRequested = true;
        return;
    }
    m_running = true;
    m_rerunRequested = false;
    m_snapshotReady = false;
    m_unitReady = false;
    m_pollTimer->stop();
    const quint64 generation = ++m_generation;

    // Captures nothing of this object: the watcher delivers the result.
    m_snapshotWatcher->setFuture(QtConcurrent::run([paths = m_paths]() { return SystemChecks::takeSnapshot(paths); }));
    SystemdUnit::queryState(QDBusConnection::systemBus(),
                            QString::fromLatin1(SystemdUnit::pacmanInit),
                            this,
                            [this, generation](SystemdUnit::State state)
                            {
                                if (generation != m_generation)
                                {
                                    return;
                                }
                                m_pacmanInit = state;
                                m_unitReady = true;
                                finishRunIfDone();
                            });
}

void SystemCheckStrip::finishRunIfDone()
{
    if (!m_running || !m_snapshotReady || !m_unitReady)
    {
        return;
    }
    m_running = false;
    m_lastRun.start();

    const QList<SystemChecks::Result> previous = m_results;
    m_results = SystemChecks::evaluate(m_snapshotWatcher->result(),
                                       m_pacmanInit,
                                       QDateTime::currentDateTime(),
                                       SystemCheckPreferences::instance().staleHours());
    if (m_keyringRequest != 0 || !m_keyringOperation.isEmpty())
    {
        // Our own InitializeKeyring is still running.
        SystemChecks::Result& keyring = m_results[static_cast<int>(SystemChecks::Check::Keyring)];
        keyring.level = SystemChecks::Level::Pending;
        keyring.text = tr("Setting up package signing keys…");
        keyring.action = SystemChecks::Action::None;
    }

    for (int i = 0; i < m_results.size() && i < previous.size(); ++i)
    {
        const SystemChecks::Result& result = m_results[i];
        // Logged once per change, not on every poll.
        if (result.text != previous[i].text && result.level != SystemChecks::Level::Ok)
        {
            spdlog::info("System check: {}", result.text.toStdString());
        }
        // A new problem shows the strip again even if it was dismissed.
        if (result.level != previous[i].level && result.level != SystemChecks::Level::Ok)
        {
            m_dismissed = false;
        }
    }

    ActionGate::instance().setResults(m_results);
    showResults();

    if (SystemChecks::shouldRecheckSoon(m_results))
    {
        m_pollTimer->start();
    }
    if (m_rerunRequested)
    {
        startRun();
    }
}

void SystemCheckStrip::showResults()
{
    const bool packageOperationRunning = PackageManager::instance().isOperationRunning();
    const bool helperBusy = m_keyringRequest != 0 || !m_keyringOperation.isEmpty() || m_lockRequest != 0;
    const QString upgradeBlockedBy = SystemChecks::blockingReason(m_results, SystemChecks::Operation::Upgrade);

    for (int i = 0; i < m_rows.size() && i < m_results.size(); ++i)
    {
        Row& row = m_rows[i];
        const SystemChecks::Result& result = m_results[i];
        row.icon->setLevel(result.level);
        row.text->setText(result.text);
        row.action = result.action;
        row.button->setVisible(result.action != SystemChecks::Action::None);
        row.button->setText(buttonText(result.action));

        bool enabled = true;
        QString toolTip;
        switch (result.action)
        {
        case SystemChecks::Action::UpdateSystem:
            enabled = !packageOperationRunning && !helperBusy && upgradeBlockedBy.isEmpty();
            toolTip = !upgradeBlockedBy.isEmpty() ? upgradeBlockedBy
                                                  : tr("Download the latest package lists and update the system "
                                                       "(pacman -Syu)");
            break;
        case SystemChecks::Action::SetUpKeys:
            enabled = !packageOperationRunning && !helperBusy;
            toolTip = tr("Create the pacman keyring and add the distribution's signing keys (pacman-key --init "
                         "and --populate). Asks for administrator authentication.");
            break;
        case SystemChecks::Action::RemoveStaleLock:
            enabled = !packageOperationRunning && !helperBusy;
            toolTip = tr("Remove the lock file. It is removed only if no pacman process is running. Asks for "
                         "administrator authentication.");
            break;
        case SystemChecks::Action::OpenMirrorlist:
            toolTip = tr("Open Archer's mirror list page to choose package mirrors");
            break;
        case SystemChecks::Action::None:
            break;
        }
        row.button->setEnabled(enabled);
        row.button->setToolTip(toolTip);
    }
    updateVisibility();
}

void SystemCheckStrip::updateVisibility()
{
    const bool blocking = !SystemChecks::blockingReason(m_results, SystemChecks::Operation::Install).isEmpty()
        || !SystemChecks::blockingReason(m_results, SystemChecks::Operation::Upgrade).isEmpty();
    // Only warnings and passes may be dismissed.
    m_dismissButton->setVisible(!blocking);
    if (blocking)
    {
        m_dismissed = false;
    }

    if (SystemChecks::allOk(m_results))
    {
        if (!isHidden() && !m_hideTimer->isActive())
        {
            m_hideTimer->start();
        }
        return;
    }
    m_hideTimer->stop();
    setVisible(!m_dismissed);
}

void SystemCheckStrip::onRowButton(int row)
{
    switch (m_rows.value(row).action)
    {
    case SystemChecks::Action::SetUpKeys:
        setUpKeys();
        break;
    case SystemChecks::Action::RemoveStaleLock:
        removeStaleLock();
        break;
    case SystemChecks::Action::UpdateSystem:
        updateSystem();
        break;
    case SystemChecks::Action::OpenMirrorlist:
        openMirrorSettings();
        break;
    case SystemChecks::Action::None:
        break;
    }
}

void SystemCheckStrip::setUpKeys()
{
    spdlog::info("Setting up the pacman keyring");
    m_keyringRequest = m_helper->initializeKeyring();
    SystemChecks::Result& keyring = m_results[static_cast<int>(SystemChecks::Check::Keyring)];
    keyring.level = SystemChecks::Level::Pending;
    keyring.text = tr("Setting up package signing keys…");
    keyring.action = SystemChecks::Action::None;
    ActionGate::instance().setResults(m_results);
    showResults();
}

void SystemCheckStrip::removeStaleLock()
{
    spdlog::info("Removing a stale pacman lock");
    m_lockRequest = m_helper->removeStaleLock();
    showResults();
}

void SystemCheckStrip::updateSystem()
{
    if (PackageManager::instance().isOperationRunning())
    {
        return;
    }
    // pacman -Syu: refreshes every package list and upgrades with them,
    // never -Sy alone.
    PackageManager::instance().updateAllPackages(PackageManager::UpgradeScope::RepositoriesOnly);
    emit systemUpdateStarted();
}

void SystemCheckStrip::openMirrorSettings()
{
    // Archer has no option to open a page directly yet: start it, the user
    // picks "Update MirrorList". alg-welcome is its name up to 3.x.
    QString program = QStandardPaths::findExecutable(QStringLiteral("archer"));
    if (program.isEmpty())
    {
        program = QStandardPaths::findExecutable(QStringLiteral("alg-welcome"));
    }
    if (!program.isEmpty() && QProcess::startDetached(program, { }))
    {
        spdlog::info("Started {} for the mirror list", program.toStdString());
        return;
    }
    showMessage(this,
                QMessageBox::Information,
                tr("Archer Is Not Installed"),
                tr("Archer, which sets up package mirrors, could not be started. To enable mirrors by hand, "
                   "remove the # in front of at least one \"Server =\" line in /etc/pacman.d/mirrorlist (as "
                   "administrator), or install the reflector package and let it choose mirrors."));
}

void SystemCheckStrip::onHelperStarted(HelperClient::RequestId request, const QString& operationId)
{
    if (request == m_keyringRequest)
    {
        m_keyringRequest = 0;
        m_keyringOperation = operationId;
    }
}

void SystemCheckStrip::onHelperFinished(const QString& operationId, bool success, const QString& message)
{
    if (operationId != m_keyringOperation)
    {
        return;
    }
    m_keyringOperation.clear();
    spdlog::info("Keyring setup finished: {}", success ? "success" : "failure");
    if (!success)
    {
        showMessage(this,
                    QMessageBox::Warning,
                    tr("Package Signing Keys"),
                    tr("The package signing keys could not be set up."),
                    message);
    }
    recheck();
}

void SystemCheckStrip::onHelperRequestFailed(HelperClient::RequestId request,
                                             HelperClient::RequestError error,
                                             const QString& message)
{
    if (request != m_keyringRequest && request != m_lockRequest)
    {
        return;
    }
    if (request == m_keyringRequest)
    {
        m_keyringRequest = 0;
    }
    else
    {
        m_lockRequest = 0;
    }
    spdlog::warn("System check fix refused: {}", message.toStdString());
    // Dismissing the authentication dialog needs no message box.
    if (error != HelperClient::RequestError::NotAuthorized)
    {
        showMessage(this, QMessageBox::Warning, tr("Explorer"), message);
    }
    recheck();
}

void SystemCheckStrip::onStaleLockChecked(HelperClient::RequestId request, bool removed)
{
    if (request != m_lockRequest)
    {
        return;
    }
    m_lockRequest = 0;
    spdlog::info("Stale lock removed: {}", removed);
    // If pacman started meanwhile, the lock row says so after the re-check.
    recheck();
}

QString SystemCheckStrip::buttonText(SystemChecks::Action action)
{
    switch (action)
    {
    case SystemChecks::Action::SetUpKeys:
        return tr("Set Up Keys");
    case SystemChecks::Action::RemoveStaleLock:
        return tr("Remove Stale Lock");
    case SystemChecks::Action::UpdateSystem:
        return tr("Update System");
    case SystemChecks::Action::OpenMirrorlist:
        return tr("Open Mirror Settings");
    case SystemChecks::Action::None:
        break;
    }
    return { };
}
