#ifndef PKGBUILD_REVIEW_DIALOG_H
#define PKGBUILD_REVIEW_DIALOG_H

#include "../core/aur_pipeline_backend.h"

#include <QDialog>

/**
 * @brief Shows one AUR PKGBUILD (and its changes) before it is built.
 *
 * Window-modal; open it with open(). accepted() means "Build and Install",
 * rejected() (Cancel, Escape, closing the window) means don't. All text from
 * the AUR is shown as plain text. Deletes itself when closed.
 */
class PkgbuildReviewDialog : public QDialog
{
    Q_OBJECT

public:
    explicit PkgbuildReviewDialog(const AurReview& review, QWidget* parent = nullptr);
    ~PkgbuildReviewDialog() override = default;

    [[nodiscard]] quint64 reviewId() const { return m_reviewId; }

private:
    quint64 m_reviewId;
};

#endif  // PKGBUILD_REVIEW_DIALOG_H
