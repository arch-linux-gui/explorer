#include "failure_explanation.h"

#include "../core/package_manager.h"
#include "../utils/logging.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace
{

using Kind = OperationFailure::Kind;

QString tr(const char* text)
{
    return FailureExplanation::tr(text);
}

// "a, b, c and 3 more"
QString listText(const QStringList& items, qsizetype more)
{
    QString text = items.join(QStringLiteral(", "));
    if (more > 0)
    {
        text += tr(" and %1 more").arg(more);
    }
    return text;
}

// One file per line: "/usr/bin/foo (from foo, owned by bar)".
QString filesText(const OperationFailure& failure)
{
    QStringList lines;
    for (const FileConflict& file : failure.files)
    {
        lines << (file.owner.isEmpty() ? tr("%1 (from %2)").arg(file.path, file.package)
                                       : tr("%1 (from %2, owned by %3)").arg(file.path, file.package, file.owner));
    }
    if (failure.moreFiles > 0)
    {
        lines << tr("... and %1 more").arg(failure.moreFiles);
    }
    return lines.join(QLatin1Char('\n'));
}

// " (vim, git)" or nothing.
QString inParentheses(const OperationFailure& failure)
{
    return failure.packages.isEmpty() ? QString()
                                      : QStringLiteral(" (%1)").arg(listText(failure.packages, failure.morePackages));
}

}  // namespace

FailureExplanation::FailureExplanation(QWidget* parent)
    : QFrame(parent)
    , m_title(new QLabel(this))
    , m_body(new QLabel(this))
    , m_fixButton(new QPushButton(this))
{
    setObjectName(QStringLiteral("failure-explanation"));
    setFrameShape(QFrame::StyledPanel);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(6);

    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    m_title->setFont(titleFont);
    m_title->setWordWrap(true);
    m_title->setTextFormat(Qt::PlainText);
    layout->addWidget(m_title);

    // Package and file names come from pacman's output: plain text only.
    m_body->setWordWrap(true);
    m_body->setTextFormat(Qt::PlainText);
    m_body->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_body);

    auto* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    connect(m_fixButton, &QPushButton::clicked, this, &FailureExplanation::onFix);
    buttonLayout->addWidget(m_fixButton);
    layout->addLayout(buttonLayout);

    hide();
}

void FailureExplanation::reset()
{
    m_output.clear();
    m_failure = OperationFailure();
    m_fix = Fix::None;
    hide();
}

void FailureExplanation::addOutput(const QString& chunk)
{
    m_output.append(chunk);
}

bool FailureExplanation::showFailure(const QString& message)
{
    // The completion message carries the helper's reason (pacman's exit code,
    // "Operation cancelled") after the output.
    m_failure = OperationFailures::classify(m_output.lines() + message.split(QLatin1Char('\n')), -1);

    QString title;
    QString body;
    QString button;
    m_fix = Fix::None;
    switch (m_failure.kind)
    {
    case Kind::None:
    case Kind::Cancelled:
        hide();
        return false;
    case Kind::Unknown:
        title = tr("The operation failed.");
        body = tr("The details are in the log below.");
        break;
    case Kind::KeyringNotSetUp:
        title = tr("Package signing keys aren't set up yet.");
        body = tr("pacman checks every package against the Arch Linux signing keys, but the keyring that holds them "
                  "is missing or cannot be written. Set up the keys, then try again.");
        button = tr("Set Up Keys");
        m_fix = Fix::KeyringSetup;
        break;
    case Kind::SignatureProblem:
        title = tr("A package's signature could not be verified.");
        body = tr("This usually means the signing keys on this system are out of date. Updating the keys "
                  "(archlinux-keyring) and then the whole system fixes it.");
        if (!m_failure.packages.isEmpty())
        {
            body = tr("Rejected: %1.").arg(listText(m_failure.packages, m_failure.morePackages)) + QLatin1Char(' ')
                + body;
        }
        button = tr("Update Keys and System");
        m_fix = Fix::KeyringRefresh;
        break;
    case Kind::DatabaseLocked:
        title = tr("Another package manager is running.");
        body = tr("pacman, an AUR helper or an update tool is using the package database. Wait for it to finish and "
                  "try again. If none is running, an interrupted operation left its lock behind%1: remove it in "
                  "Settings.")
                   .arg(m_failure.path.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m_failure.path));
        break;
    case Kind::DownloadFailed:
        title = tr("Packages could not be downloaded.");
        body = tr("The package lists are probably out of date, so the files they name are gone from the mirror%1, "
                  "or the mirror cannot be reached. A full system upgrade refreshes the lists. If it keeps failing, "
                  "choose other mirrors in /etc/pacman.d/mirrorlist (for example with reflector).")
                   .arg(inParentheses(m_failure));
        button = tr("Upgrade System");
        m_fix = Fix::SystemUpgrade;
        break;
    case Kind::ConflictingFiles:
        title = tr("Files are in the way.");
        body = tr("The operation would overwrite files that already exist:\n%1\n\nThey were probably left by a "
                  "program installed without pacman, or belong to another package. Explorer does not overwrite "
                  "them. Find out where they come from, move them away (or remove the package that owns them), "
                  "then try again.")
                   .arg(filesText(m_failure));
        break;
    case Kind::BreaksDependency:
        title = tr("Other packages need this one.");
        body = tr("Installed packages depend on it%1, so nothing was removed. Remove those packages first, or choose "
                  "\"Force remove\" when uninstalling if you are sure.")
                   .arg(inParentheses(m_failure));
        break;
    case Kind::UnsatisfiedDependencies:
        title = tr("Some dependencies are not available.");
        body = tr("Missing%1. The package lists may be out of date: upgrade the whole system, then try again. If a "
                  "dependency comes from a repository that is turned off, turn it on in Settings.")
                   .arg(m_failure.packages.isEmpty()
                            ? QString()
                            : QStringLiteral(": %1").arg(listText(m_failure.packages, m_failure.morePackages)));
        button = tr("Upgrade System");
        m_fix = Fix::SystemUpgrade;
        break;
    case Kind::PackageConflicts:
        title = tr("Packages conflict with each other.");
        body = tr("Some packages cannot be installed together%1. Remove one of them first, then try again.")
                   .arg(inParentheses(m_failure));
        break;
    case Kind::TargetNotFound:
        title = tr("Package not found.");
        body = tr("A package is not in the enabled repositories%1. The package lists may be out of date: upgrade the "
                  "whole system, then try again.")
                   .arg(inParentheses(m_failure));
        button = tr("Upgrade System");
        m_fix = Fix::SystemUpgrade;
        break;
    case Kind::NotEnoughDiskSpace:
        title = tr("Not enough free disk space.");
        body = tr("A partition%1 is too full for this operation. Free some space, for example by clearing old "
                  "packages from the cache (paccache -r, from pacman-contrib), then try again.")
                   .arg(m_failure.path.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m_failure.path));
        break;
    }

    m_title->setText(title);
    m_body->setText(body);
    m_fixButton->setText(button);
    m_fixButton->setEnabled(true);
    m_fixButton->setVisible(m_fix != Fix::None);
    show();
    return true;
}

void FailureExplanation::onFix()
{
    PackageManager& manager = PackageManager::instance();
    switch (m_fix)
    {
    case Fix::None:
        return;
    case Fix::KeyringSetup:
        if (!manager.requestKeyringSetup())
        {
            QMessageBox::information(this,
                                     tr("Set Up Keys"),
                                     tr("Run these commands in a terminal, then try again:\n\n"
                                        "sudo pacman-key --init\nsudo pacman-key --populate"));
        }
        return;
    case Fix::KeyringRefresh:
        if (QMessageBox::question(this,
                                  tr("Update Keys and System"),
                                  tr("This updates the signing keys and then the whole system. Continue?"),
                                  QMessageBox::Yes | QMessageBox::No)
            == QMessageBox::Yes)
        {
            spdlog::info("Fixing a signature error: refreshing the keyring");
            m_fixButton->setEnabled(false);
            manager.refreshKeyring();
        }
        return;
    case Fix::SystemUpgrade:
        if (QMessageBox::question(this,
                                  tr("Upgrade System"),
                                  tr("This refreshes the package lists and upgrades all repository packages. "
                                     "Continue?"),
                                  QMessageBox::Yes | QMessageBox::No)
            == QMessageBox::Yes)
        {
            spdlog::info("Fixing a failed operation: upgrading the system");
            m_fixButton->setEnabled(false);
            manager.updateAllPackages(PackageManager::UpgradeScope::RepositoriesOnly);
        }
        return;
    }
}
