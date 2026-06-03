#pragma once

#include <QDialog>

class QLabel;
class QPushButton;

class AccountDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit AccountDialog(QWidget *parent = nullptr);

    void openDialog(const QString &email);

signals:
    void manageSubscriptionRequested();
    void signOutRequested();

private:
    void buildUi();
    void presentWindow();
    void updateSummary(const QString &email);

    QLabel *m_emailValueLabel = nullptr;
    QLabel *m_statusValueLabel = nullptr;
    QLabel *m_planValueLabel = nullptr;
    QLabel *m_subscriptionValueLabel = nullptr;
    QPushButton *m_manageSubscriptionButton = nullptr;
    QPushButton *m_signOutButton = nullptr;
    QPushButton *m_closeButton = nullptr;
};
