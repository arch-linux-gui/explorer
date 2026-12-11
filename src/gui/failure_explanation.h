#ifndef FAILURE_EXPLANATION_H
#define FAILURE_EXPLANATION_H

#include "../core/operation_failure.h"
#include "../core/output_tail.h"

#include <QFrame>

class QLabel;
class QPushButton;

/**
 * @brief Explains why a package operation failed, in plain language, with a
 * button for the fix where there is a safe one.
 *
 * Shown above the operation's log (which stays available): its host feeds it
 * the operation's output with addOutput() and the result with showFailure().
 * The kind of failure comes from OperationFailures::classify(); the texts
 * live here, translated. Fixes:
 *  - signature problems: update archlinux-keyring, then the whole system
 *    (PackageManager::refreshKeyring(), after the user confirms);
 *  - keyring not set up: PackageManager::requestKeyringSetup(), or the
 *    manual commands while nothing offers the setup;
 *  - out-of-date package lists (downloads failed, dependency or target not
 *    found): a full repository upgrade, after the user confirms.
 * Conflicting files are only listed: nothing is ever overwritten for the user.
 *
 * Memory: child widgets are Qt children.
 */
class FailureExplanation : public QFrame
{
    Q_OBJECT

public:
    explicit FailureExplanation(QWidget* parent = nullptr);
    ~FailureExplanation() override = default;

    // Hides the explanation and forgets the output (an operation starts).
    void reset();
    // A chunk of the running operation's output.
    void addOutput(const QString& chunk);
    // The operation failed with `message` (PackageManager's completion text):
    // shows the explanation, unless the user cancelled. Returns whether it is
    // shown.
    bool showFailure(const QString& message);

    [[nodiscard]] OperationFailure::Kind kind() const { return m_failure.kind; }

private:
    enum class Fix
    {
        None,
        KeyringSetup,
        KeyringRefresh,
        SystemUpgrade,
    };

    void onFix();

    // Long enough for a long list of conflicting files.
    static constexpr qsizetype maxOutputLines = 2000;

    QLabel* m_title = nullptr;
    QLabel* m_body = nullptr;
    QPushButton* m_fixButton = nullptr;
    OutputTail m_output { maxOutputLines };
    OperationFailure m_failure;
    Fix m_fix = Fix::None;
};

#endif  // FAILURE_EXPLANATION_H
