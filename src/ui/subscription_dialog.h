#pragma once

#include <QDialog>

class QLabel;
class QPushButton;
class QButtonGroup;

class SubscriptionDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit SubscriptionDialog(QWidget *parent = nullptr);

    void openDialog();

private slots:
    void handlePrimaryAction();
    void updatePlanPreview();

private:
    void buildUi();
    void presentWindow();
    void setMessage(const QString &text, const QString &tone);

    QLabel *m_messageLabel = nullptr;
    QLabel *m_selectionValueLabel = nullptr;
    QLabel *m_selectionHelperLabel = nullptr;
    QLabel *m_futureBillingValueLabel = nullptr;
    QPushButton *m_monthlyOptionButton = nullptr;
    QPushButton *m_yearlyOptionButton = nullptr;
    QPushButton *m_primaryActionButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    QButtonGroup *m_choiceGroup = nullptr;
};
