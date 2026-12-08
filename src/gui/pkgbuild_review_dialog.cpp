#include "pkgbuild_review_dialog.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace
{

QPlainTextEdit* sourceView(const QString& text, QWidget* parent)
{
    auto* view = new QPlainTextEdit(parent);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view->setPlainText(text);
    return view;
}

QLabel* plainLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setText(text);
    return label;
}

}  // namespace

PkgbuildReviewDialog::PkgbuildReviewDialog(const AurReview& review, QWidget* parent)
    : QDialog(parent)
    , m_reviewId(review.id)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Review PKGBUILD: %1").arg(review.pkgbase));
    resize(820, 680);

    auto* layout = new QVBoxLayout(this);

    QString heading = tr("%1 %2").arg(review.pkgbase, review.version);
    if (review.packageNames != QStringList { review.pkgbase })
    {
        heading += tr(" (installs %1)").arg(review.packageNames.join(", "));
    }
    if (review.asDependency)
    {
        heading += tr(", as a dependency");
    }
    if (review.stepCount > 1)
    {
        heading = tr("PKGBUILD %1 of %2: %3").arg(review.step).arg(review.stepCount).arg(heading);
    }
    auto* headingLabel = plainLabel(heading, this);
    QFont headingFont = headingLabel->font();
    headingFont.setBold(true);
    headingFont.setPointSizeF(headingFont.pointSizeF() * 1.2);
    headingLabel->setFont(headingFont);
    layout->addWidget(headingLabel);

    auto* warning = plainLabel(tr("Building this package runs the PKGBUILD below with your user's rights: it can "
                                  "read and change your files. AUR packages are written by other users and are not "
                                  "checked by Arch Linux or ALG. Only continue if you trust it, and read it "
                                  "(and the changes, for an update) first."),
                               this);
    warning->setProperty("class", "review-warning");
    layout->addWidget(warning);

    if (!review.planSummary.isEmpty())
    {
        layout->addWidget(plainLabel(tr("What will happen once every PKGBUILD is approved:"), this));
        auto* summary = sourceView(review.planSummary.trimmed(), this);
        summary->setMaximumHeight(summary->fontMetrics().lineSpacing() * 8);
        layout->addWidget(summary);
    }

    auto* pkgbuildView = sourceView(review.pkgbuild, this);
    if (review.diff.isEmpty())
    {
        layout->addWidget(pkgbuildView, 1);
    }
    else
    {
        auto* tabs = new QTabWidget(this);
        tabs->addTab(sourceView(review.diff, tabs), tr("Changes since the last fetch"));
        tabs->addTab(pkgbuildView, tr("PKGBUILD"));
        layout->addWidget(tabs, 1);
    }

    auto* buttons = new QDialogButtonBox(this);
    auto* buildButton = buttons->addButton(tr("Build and Install"), QDialogButtonBox::AcceptRole);
    auto* cancelButton = buttons->addButton(QDialogButtonBox::Cancel);
    // Enter must not approve by accident.
    buildButton->setAutoDefault(false);
    cancelButton->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}
