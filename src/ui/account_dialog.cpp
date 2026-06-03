#include "ui/account_dialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace
{

QFrame *makeAccountPanel(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

QLabel *makeMetricValue(const QString &title, const QString &value, QWidget *parent)
{
    auto *label = new QLabel(QStringLiteral("%1\n%2").arg(title, value), parent);
    label->setObjectName(QStringLiteral("accountMetricBlock"));
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignRight | Qt::AlignTop);
    return label;
}

} // namespace

AccountDialog::AccountDialog(QWidget *parent)
    : QDialog(parent)
{
    buildUi();
}

void AccountDialog::openDialog(const QString &email)
{
    updateSummary(email);
    presentWindow();
}

void AccountDialog::buildUi()
{
    setObjectName(QStringLiteral("accountDialog"));
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("الحساب"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    setMinimumSize(640, 420);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(28, 28, 28, 24);
    dialogLayout->setSpacing(18);

    auto *titleLabel = new QLabel(QStringLiteral("الحساب"), this);
    titleLabel->setObjectName(QStringLiteral("accountDialogTitle"));
    titleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    dialogLayout->addWidget(titleLabel);

    auto *subtitleLabel = new QLabel(QStringLiteral("راجع حالة الحساب والاشتراك من مكان واحد."), this);
    subtitleLabel->setObjectName(QStringLiteral("accountDialogSubtitle"));
    subtitleLabel->setWordWrap(true);
    dialogLayout->addWidget(subtitleLabel);

    auto *summaryRow = new QHBoxLayout;
    summaryRow->setContentsMargins(0, 0, 0, 0);
    summaryRow->setSpacing(14);

    auto *statusCard = makeAccountPanel(QStringLiteral("accountSummaryCard"));
    auto *statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(22, 20, 22, 20);
    statusLayout->setSpacing(10);
    auto *statusTitle = new QLabel(QStringLiteral("حالة الحساب"), statusCard);
    statusTitle->setObjectName(QStringLiteral("accountCardTitle"));
    statusLayout->addWidget(statusTitle);
    m_emailValueLabel = makeMetricValue(QStringLiteral("البريد الإلكتروني"), QStringLiteral("-"), statusCard);
    statusLayout->addWidget(m_emailValueLabel);
    m_statusValueLabel = makeMetricValue(QStringLiteral("الحالة"), QStringLiteral("مسجّل الدخول"), statusCard);
    statusLayout->addWidget(m_statusValueLabel);
    summaryRow->addWidget(statusCard, 1);

    auto *planCard = makeAccountPanel(QStringLiteral("accountSummaryCard"));
    auto *planLayout = new QVBoxLayout(planCard);
    planLayout->setContentsMargins(22, 20, 22, 20);
    planLayout->setSpacing(10);
    auto *planTitle = new QLabel(QStringLiteral("الاشتراك"), planCard);
    planTitle->setObjectName(QStringLiteral("accountCardTitle"));
    planLayout->addWidget(planTitle);
    m_planValueLabel = makeMetricValue(QStringLiteral("الخطة الحالية"), QStringLiteral("غير مفعّلة"), planCard);
    planLayout->addWidget(m_planValueLabel);
    m_subscriptionValueLabel = makeMetricValue(QStringLiteral("حالة الاشتراك"), QStringLiteral("غير نشط"), planCard);
    planLayout->addWidget(m_subscriptionValueLabel);
    summaryRow->addWidget(planCard, 1);

    dialogLayout->addLayout(summaryRow);

    auto *actionsCard = makeAccountPanel(QStringLiteral("accountActionsCard"));
    auto *actionsLayout = new QVBoxLayout(actionsCard);
    actionsLayout->setContentsMargins(22, 20, 22, 20);
    actionsLayout->setSpacing(10);

    auto *actionsTitle = new QLabel(QStringLiteral("الإجراءات"), actionsCard);
    actionsTitle->setObjectName(QStringLiteral("accountCardTitle"));
    actionsLayout->addWidget(actionsTitle);

    m_manageSubscriptionButton = new QPushButton(QStringLiteral("إدارة الاشتراك"), actionsCard);
    m_manageSubscriptionButton->setObjectName(QStringLiteral("accountManageSubscriptionButton"));
    m_manageSubscriptionButton->setMinimumHeight(46);
    actionsLayout->addWidget(m_manageSubscriptionButton);

    m_signOutButton = new QPushButton(QStringLiteral("تسجيل الخروج"), actionsCard);
    m_signOutButton->setObjectName(QStringLiteral("accountSignOutButton"));
    m_signOutButton->setMinimumHeight(46);
    actionsLayout->addWidget(m_signOutButton);

    dialogLayout->addWidget(actionsCard);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 4, 0, 0);
    buttonRow->setSpacing(10);
    buttonRow->addStretch(1);
    m_closeButton = new QPushButton(QStringLiteral("إغلاق"), this);
    m_closeButton->setObjectName(QStringLiteral("accountCloseButton"));
    m_closeButton->setMinimumHeight(44);
    buttonRow->addWidget(m_closeButton);
    dialogLayout->addLayout(buttonRow);

    connect(m_manageSubscriptionButton, &QPushButton::clicked, this, &AccountDialog::manageSubscriptionRequested);
    connect(m_signOutButton, &QPushButton::clicked, this, &AccountDialog::signOutRequested);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::hide);
}

void AccountDialog::presentWindow()
{
    adjustSize();
    if (parentWidget() != nullptr)
    {
        move(parentWidget()->frameGeometry().center() - QPoint(width() / 2, height() / 2));
    }
    show();
    raise();
    activateWindow();
}

void AccountDialog::updateSummary(const QString &email)
{
    const QString displayEmail = email.trimmed().isEmpty() ? QStringLiteral("غير متاح") : email.trimmed();
    if (m_emailValueLabel != nullptr)
    {
        m_emailValueLabel->setText(QStringLiteral("البريد الإلكتروني\n%1").arg(displayEmail));
    }
    if (m_statusValueLabel != nullptr)
    {
        m_statusValueLabel->setText(QStringLiteral("الحالة\nمسجّل الدخول"));
    }
    if (m_planValueLabel != nullptr)
    {
        m_planValueLabel->setText(QStringLiteral("الخطة الحالية\nغير مفعّلة"));
    }
    if (m_subscriptionValueLabel != nullptr)
    {
        m_subscriptionValueLabel->setText(QStringLiteral("حالة الاشتراك\nغير نشط"));
    }
}
