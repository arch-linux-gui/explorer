#ifndef PACKAGE_CARD_H
#define PACKAGE_CARD_H

#include "../utils/types.h"
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QWidget>

/**
 * @brief A clickable card widget displaying package information.
 * 
 * Memory Management:
 * - All Qt widget members use Qt parent-child ownership (raw pointers are non-owning)
 */
class PackageCard : public QWidget
{
    Q_OBJECT

public:
    // `installed` sets the badge; the card never queries libalpm itself, so
    // callers look the state up once for all cards (on a worker thread).
    PackageCard(const PackageInfo& info, bool installed, QWidget* parent = nullptr);
    ~PackageCard() override = default;

    const PackageInfo& packageInfo() const { return m_info; }
    void updateInstallStatus(bool installed);

signals:
    void clicked(const PackageInfo& info);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent*) override;

private:
    void setupUi();

    PackageInfo m_info;

    // Qt parent-child managed widgets (non-owning pointers)
    QLabel* m_nameLabel = nullptr;
    QLabel* m_descriptionLabel = nullptr;
    QLabel* m_versionLabel = nullptr;
    QLabel* m_repositoryLabel = nullptr;
    QLabel* m_statusLabel = nullptr;

    bool m_isInstalled = false;
};

#endif  // PACKAGE_CARD_H
