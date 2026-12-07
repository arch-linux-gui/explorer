#ifndef PARTIAL_UPGRADE_PROMPT_H
#define PARTIAL_UPGRADE_PROMPT_H

#include <QString>
#include <QStringList>

class QWidget;

enum class PartialUpgradeChoice
{
    UpgradeSystemFirst,
    Continue,
    Cancel,
};

// Warns that installing or updating packageName on its own while
// pendingUpdates (other repo packages) are not upgraded is a partial upgrade,
// and asks what to do. continueLabel names the "do it anyway" button.
[[nodiscard]] PartialUpgradeChoice askAboutPartialUpgrade(QWidget* parent,
                                                          const QString& packageName,
                                                          const QStringList& pendingUpdates,
                                                          const QString& continueLabel);

#endif  // PARTIAL_UPGRADE_PROMPT_H
