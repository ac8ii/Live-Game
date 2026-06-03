#include "ui/subscription_dialog.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

namespace
{

QFrame *makeSubscriptionPanel(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

void repolish(QWidget *widget)
{
    if (widget == nullptr)
    {
        return;
    }

    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

QLabel *makeMetricValue(const QString &title, const QString &value, QWidget *parent)
{
    auto *container = new QLabel(QStringLiteral("%1\n%2").arg(title, value), parent);
    container->setObjectName(QStringLiteral("subscriptionMetricBlock"));
    container->setWordWrap(true);
    container->setAlignment(Qt::AlignRight | Qt::AlignTop);
    return container;
}

} // namespace

SubscriptionDialog::SubscriptionDialog(QWidget *parent)
    : QDialog(parent)
{
    buildUi();
}

void SubscriptionDialog::openDialog()
{
    updatePlanPreview();
    setMessage(QStringLiteral("راجع حالة اشتراكك الحالية أو فعّل خطتك للوصول إلى خدمات LiveGame."),
               QStringLiteral("info"));
    presentWindow();
}

void SubscriptionDialog::handlePrimaryAction()
{
    setMessage(QStringLiteral("سيتم ربط إدارة الاشتراك عند تفعيل خدمة الدفع."), QStringLiteral("info"));
}

void SubscriptionDialog::updatePlanPreview()
{
    if (m_selectionValueLabel == nullptr || m_selectionHelperLabel == nullptr || m_futureBillingValueLabel == nullptr)
    {
        return;
    }

    const bool yearlySelected = m_yearlyOptionButton != nullptr && m_yearlyOptionButton->isChecked();
    if (yearlySelected)
    {
        m_selectionValueLabel->setText(QStringLiteral("الخيار المحدد: سنوي"));
        m_selectionHelperLabel->setText(QStringLiteral("الخطة السنوية جاهزة لإضافة السعر النهائي عند ربط الدفع."));
        m_futureBillingValueLabel->setText(QStringLiteral("سيظهر سجل الفوترة السنوي هنا."));
        return;
    }

    m_selectionValueLabel->setText(QStringLiteral("الخيار المحدد: شهري"));
    m_selectionHelperLabel->setText(QStringLiteral("الخطة الشهرية جاهزة لإضافة السعر النهائي عند ربط الدفع."));
    m_futureBillingValueLabel->setText(QStringLiteral("سيظهر سجل الفوترة الشهري هنا."));
}

void SubscriptionDialog::buildUi()
{
    setObjectName(QStringLiteral("subscriptionDialog"));
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("الاشتراك"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    setMinimumSize(860, 620);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(28, 28, 28, 24);
    dialogLayout->setSpacing(18);

    auto *titleLabel = new QLabel(QStringLiteral("الاشتراك"), this);
    titleLabel->setObjectName(QStringLiteral("subscriptionDialogTitle"));
    titleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    dialogLayout->addWidget(titleLabel);

    auto *subtitleLabel = new QLabel(QStringLiteral("راجع حالة اشتراكك الحالية أو فعّل خطتك للوصول إلى خدمات LiveGame."), this);
    subtitleLabel->setObjectName(QStringLiteral("subscriptionDialogSubtitle"));
    subtitleLabel->setWordWrap(true);
    dialogLayout->addWidget(subtitleLabel);

    m_messageLabel = new QLabel(this);
    m_messageLabel->setObjectName(QStringLiteral("subscriptionMessageBanner"));
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setProperty("messageTone", QStringLiteral("info"));
    m_messageLabel->setMinimumHeight(56);
    dialogLayout->addWidget(m_messageLabel);

    auto *summaryRow = new QHBoxLayout;
    summaryRow->setContentsMargins(0, 0, 0, 0);
    summaryRow->setSpacing(14);

    auto *currentPlanCard = makeSubscriptionPanel(QStringLiteral("subscriptionSummaryCard"));
    auto *currentPlanLayout = new QVBoxLayout(currentPlanCard);
    currentPlanLayout->setContentsMargins(22, 20, 22, 20);
    currentPlanLayout->setSpacing(10);
    auto *currentPlanTitle = new QLabel(QStringLiteral("الخطة الحالية"), currentPlanCard);
    currentPlanTitle->setObjectName(QStringLiteral("subscriptionCardTitle"));
    currentPlanLayout->addWidget(currentPlanTitle);
    currentPlanLayout->addWidget(makeMetricValue(QStringLiteral("الحساب"), QStringLiteral("مسجّل"), currentPlanCard));
    currentPlanLayout->addWidget(makeMetricValue(QStringLiteral("الخطة"), QStringLiteral("غير مفعّلة"), currentPlanCard));
    auto *currentPlanHelper = new QLabel(QStringLiteral("سيظهر اسم الخطة الحالية هنا بعد ربط الاشتراك."), currentPlanCard);
    currentPlanHelper->setObjectName(QStringLiteral("subscriptionCardBody"));
    currentPlanHelper->setWordWrap(true);
    currentPlanLayout->addWidget(currentPlanHelper);
    summaryRow->addWidget(currentPlanCard, 1);

    auto *statusCard = makeSubscriptionPanel(QStringLiteral("subscriptionSummaryCard"));
    auto *statusLayout = new QVBoxLayout(statusCard);
    statusLayout->setContentsMargins(22, 20, 22, 20);
    statusLayout->setSpacing(10);
    auto *statusTitle = new QLabel(QStringLiteral("حالة الاشتراك"), statusCard);
    statusTitle->setObjectName(QStringLiteral("subscriptionCardTitle"));
    statusLayout->addWidget(statusTitle);
    statusLayout->addWidget(makeMetricValue(QStringLiteral("الحالة"), QStringLiteral("غير نشط"), statusCard));
    statusLayout->addWidget(makeMetricValue(QStringLiteral("تاريخ الانتهاء"), QStringLiteral("غير متاح"), statusCard));
    auto *statusHelper = new QLabel(QStringLiteral("سيظهر تاريخ التجديد أو الانتهاء هنا بعد التفعيل."), statusCard);
    statusHelper->setObjectName(QStringLiteral("subscriptionCardBody"));
    statusHelper->setWordWrap(true);
    statusLayout->addWidget(statusHelper);
    summaryRow->addWidget(statusCard, 1);
    dialogLayout->addLayout(summaryRow);

    auto *planCard = makeSubscriptionPanel(QStringLiteral("subscriptionPlanCard"));
    auto *planLayout = new QVBoxLayout(planCard);
    planLayout->setContentsMargins(24, 22, 24, 22);
    planLayout->setSpacing(14);
    auto *planTitle = new QLabel(QStringLiteral("اختيار الخطة"), planCard);
    planTitle->setObjectName(QStringLiteral("subscriptionCardTitle"));
    planLayout->addWidget(planTitle);

    auto *choiceRow = new QHBoxLayout;
    choiceRow->setContentsMargins(0, 0, 0, 0);
    choiceRow->setSpacing(12);
    m_choiceGroup = new QButtonGroup(this);
    m_choiceGroup->setExclusive(true);

    m_monthlyOptionButton = new QPushButton(QStringLiteral("شهري\nجاهز لإضافة السعر"), planCard);
    m_monthlyOptionButton->setObjectName(QStringLiteral("subscriptionChoiceButton"));
    m_monthlyOptionButton->setCheckable(true);
    m_monthlyOptionButton->setChecked(true);
    m_choiceGroup->addButton(m_monthlyOptionButton);
    choiceRow->addWidget(m_monthlyOptionButton, 1);

    m_yearlyOptionButton = new QPushButton(QStringLiteral("سنوي\nجاهز لإضافة السعر"), planCard);
    m_yearlyOptionButton->setObjectName(QStringLiteral("subscriptionChoiceButton"));
    m_yearlyOptionButton->setCheckable(true);
    m_choiceGroup->addButton(m_yearlyOptionButton);
    choiceRow->addWidget(m_yearlyOptionButton, 1);
    planLayout->addLayout(choiceRow);

    m_selectionValueLabel = new QLabel(planCard);
    m_selectionValueLabel->setObjectName(QStringLiteral("subscriptionSelectionValue"));
    planLayout->addWidget(m_selectionValueLabel);

    m_selectionHelperLabel = new QLabel(planCard);
    m_selectionHelperLabel->setObjectName(QStringLiteral("subscriptionCardBody"));
    m_selectionHelperLabel->setWordWrap(true);
    planLayout->addWidget(m_selectionHelperLabel);
    dialogLayout->addWidget(planCard);

    auto *benefitsRow = new QHBoxLayout;
    benefitsRow->setContentsMargins(0, 0, 0, 0);
    benefitsRow->setSpacing(14);

    auto *benefitsCard = makeSubscriptionPanel(QStringLiteral("subscriptionBenefitsCard"));
    auto *benefitsLayout = new QVBoxLayout(benefitsCard);
    benefitsLayout->setContentsMargins(22, 20, 22, 20);
    benefitsLayout->setSpacing(10);
    auto *benefitsTitle = new QLabel(QStringLiteral("المزايا"), benefitsCard);
    benefitsTitle->setObjectName(QStringLiteral("subscriptionCardTitle"));
    benefitsLayout->addWidget(benefitsTitle);
    const QStringList benefits = {
        QStringLiteral("الوصول إلى إدارة الاشتراك"),
        QStringLiteral("مراجعة حالة الخطة الحالية"),
        QStringLiteral("جاهز للربط مع الفوترة لاحقًا")
    };
    for (const QString &benefit : benefits)
    {
        auto *benefitLabel = new QLabel(QStringLiteral("- %1").arg(benefit), benefitsCard);
        benefitLabel->setObjectName(QStringLiteral("subscriptionBenefit"));
        benefitLabel->setWordWrap(true);
        benefitsLayout->addWidget(benefitLabel);
    }
    benefitsLayout->addStretch(1);
    benefitsRow->addWidget(benefitsCard, 1);

    auto *billingCard = makeSubscriptionPanel(QStringLiteral("subscriptionBillingCard"));
    auto *billingLayout = new QVBoxLayout(billingCard);
    billingLayout->setContentsMargins(22, 20, 22, 20);
    billingLayout->setSpacing(10);
    auto *billingTitle = new QLabel(QStringLiteral("الفوترة"), billingCard);
    billingTitle->setObjectName(QStringLiteral("subscriptionCardTitle"));
    billingLayout->addWidget(billingTitle);
    billingLayout->addWidget(makeMetricValue(QStringLiteral("وسيلة الدفع"), QStringLiteral("غير متاحة"), billingCard));
    billingLayout->addWidget(makeMetricValue(QStringLiteral("آخر فاتورة"), QStringLiteral("لا توجد"), billingCard));
    m_futureBillingValueLabel = new QLabel(billingCard);
    m_futureBillingValueLabel->setObjectName(QStringLiteral("subscriptionCardBody"));
    m_futureBillingValueLabel->setWordWrap(true);
    billingLayout->addWidget(m_futureBillingValueLabel);
    billingLayout->addStretch(1);
    benefitsRow->addWidget(billingCard, 1);
    dialogLayout->addLayout(benefitsRow, 1);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 4, 0, 0);
    buttonRow->setSpacing(10);
    buttonRow->addStretch(1);
    m_closeButton = new QPushButton(QStringLiteral("إغلاق"), this);
    m_closeButton->setObjectName(QStringLiteral("subscriptionCloseButton"));
    m_closeButton->setMinimumHeight(46);
    buttonRow->addWidget(m_closeButton);
    m_primaryActionButton = new QPushButton(QStringLiteral("اشترك الآن"), this);
    m_primaryActionButton->setObjectName(QStringLiteral("subscriptionPrimaryButton"));
    m_primaryActionButton->setMinimumHeight(50);
    m_primaryActionButton->setDefault(true);
    buttonRow->addWidget(m_primaryActionButton);
    dialogLayout->addLayout(buttonRow);

    connect(m_monthlyOptionButton, &QPushButton::clicked, this, &SubscriptionDialog::updatePlanPreview);
    connect(m_yearlyOptionButton, &QPushButton::clicked, this, &SubscriptionDialog::updatePlanPreview);
    connect(m_primaryActionButton, &QPushButton::clicked, this, &SubscriptionDialog::handlePrimaryAction);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::hide);

    updatePlanPreview();
    setMessage(QStringLiteral("راجع حالة اشتراكك الحالية أو فعّل خطتك للوصول إلى خدمات LiveGame."),
               QStringLiteral("info"));
}

void SubscriptionDialog::presentWindow()
{
    adjustSize();
    if (parentWidget() != nullptr)
    {
        move(parentWidget()->frameGeometry().center() - QPoint(width() / 2, height() / 2));
    }
    show();
    raise();
    activateWindow();
    if (m_primaryActionButton != nullptr)
    {
        m_primaryActionButton->setFocus(Qt::ActiveWindowFocusReason);
    }
}

void SubscriptionDialog::setMessage(const QString &text, const QString &tone)
{
    if (m_messageLabel == nullptr)
    {
        return;
    }

    m_messageLabel->setText(text.trimmed());
    m_messageLabel->setProperty("messageTone", tone.trimmed().isEmpty() ? QStringLiteral("info") : tone.trimmed());
    repolish(m_messageLabel);
}
