#include "ui/character_lab_view.h"

#include <QAbstractItemView>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTextOption>
#include <QVBoxLayout>

using namespace CharacterIntelligence;

namespace
{

QFrame *panel(QWidget *parent, const QString &objectName = QStringLiteral("characterLabPanel"))
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setAttribute(Qt::WA_StyledBackground, true);
    return frame;
}

QLabel *label(const QString &text, QWidget *parent, const QString &objectName = QString())
{
    auto *value = new QLabel(text, parent);
    if (!objectName.isEmpty())
    {
        value->setObjectName(objectName);
    }
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    value->setLayoutDirection(Qt::RightToLeft);
    return value;
}

QPlainTextEdit *readOnlyPanel(QWidget *parent)
{
    auto *edit = new QPlainTextEdit(parent);
    edit->setReadOnly(true);
    edit->setMinimumHeight(112);
    edit->setFrameShape(QFrame::NoFrame);
    edit->setWordWrapMode(QTextOption::WordWrap);
    edit->setLayoutDirection(Qt::RightToLeft);
    return edit;
}

QString scoreText(const double score)
{
    return score < 0.0 ? QString::fromUtf8(u8"غير متاح") : QString::number(qRound(score));
}

QString optionalIntText(const std::optional<int> &value)
{
    return value.has_value() ? QString::number(value.value()) : QString::fromUtf8(u8"غير متاح");
}

QString visibilityLabelAr(const AccountVisibilityState state)
{
    switch (state)
    {
    case AccountVisibilityState::Public:
        return QString::fromUtf8(u8"عام");
    case AccountVisibilityState::Partial:
        return QString::fromUtf8(u8"جزئي");
    case AccountVisibilityState::Private:
        return QString::fromUtf8(u8"خاص");
    case AccountVisibilityState::NotFound:
        return QString::fromUtf8(u8"غير موجود");
    case AccountVisibilityState::UnsupportedGame:
        return QString::fromUtf8(u8"غير مدعوم");
    case AccountVisibilityState::ResolverUnavailable:
        return QString::fromUtf8(u8"الخدمة غير متاحة");
    case AccountVisibilityState::RateLimited:
        return QString::fromUtf8(u8"طلبات كثيرة مؤقتًا");
    case AccountVisibilityState::Error:
        return QString::fromUtf8(u8"خطأ");
    case AccountVisibilityState::Unknown:
        break;
    }
    return QString::fromUtf8(u8"غير معروف");
}

QString coverageLabelAr(const AccountCoverageState state)
{
    switch (state)
    {
    case AccountCoverageState::Complete:
        return QString::fromUtf8(u8"تغطية الحساب مؤكدة من المصدر");
    case AccountCoverageState::DevFixture:
        return QString::fromUtf8(u8"بيانات تطوير داخلية وليست حسابًا حقيقيًا");
    case AccountCoverageState::PublicShowcase:
        return QString::fromUtf8(u8"الشخصيات المعروضة للعامة");
    case AccountCoverageState::Partial:
        return QString::fromUtf8(u8"بيانات جزئية");
    case AccountCoverageState::Unknown:
        break;
    }
    return QString::fromUtf8(u8"نطاق البيانات غير مؤكد");
}

QString incompleteDataWarning()
{
    return QString::fromUtf8(u8"البيانات المتاحة غير كاملة، لذلك التقييم تقريبي");
}

QStringList characterMetaLines(const ResolvedAccountCharacter &character)
{
    QStringList lines;
    lines.append(QString::fromUtf8(u8"المستوى: %1").arg(optionalIntText(character.level)));
    lines.append(QString::fromUtf8(u8"الندرة: %1").arg(optionalIntText(character.rarity)));
    if (!character.roleTags.isEmpty())
    {
        lines.append(QString::fromUtf8(u8"الدور: %1").arg(character.roleTags.join(QString::fromUtf8(u8"، "))));
    }
    if (!character.elementOrTypeTags.isEmpty())
    {
        lines.append(QString::fromUtf8(u8"النوع: %1").arg(character.elementOrTypeTags.join(QString::fromUtf8(u8"، "))));
    }
    return lines;
}

} // namespace

CharacterLabView::CharacterLabView(QWidget *parent)
    : QWidget(parent)
    , m_service(this)
{
    buildUi();
    connectService();
    updateContextCard(m_service.currentDetectedGameContext());
    clearAccountUi();
}

void CharacterLabView::buildUi()
{
    setLayoutDirection(Qt::RightToLeft);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *body = new QWidget(scroll);
    auto *layout = new QVBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *header = panel(body, QStringLiteral("characterLabHeader"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(16, 14, 16, 14);
    headerLayout->setSpacing(6);
    headerLayout->addWidget(label(QString::fromUtf8(u8"ابنِ الشخصية"), header, QStringLiteral("contentTitle")));
    headerLayout->addWidget(label(QString::fromUtf8(u8"أدخل UID حسابك، ثم اختر شخصية من حسابك ليبنيها LiveGame ويقيّم بنائها."),
                                  header,
                                  QStringLiteral("contentSubtitle")));
    m_statusLabel = label(QString::fromUtf8(u8"افتح اللعبة أولًا، ثم أدخل UID الحساب."), header, QStringLiteral("nativeMetricText"));
    headerLayout->addWidget(m_statusLabel);
    layout->addWidget(header);

    auto *context = panel(body);
    auto *contextLayout = new QVBoxLayout(context);
    contextLayout->setContentsMargins(14, 12, 14, 12);
    contextLayout->setSpacing(6);
    contextLayout->addWidget(label(QString::fromUtf8(u8"اللعبة الحالية"), context, QStringLiteral("hudSectionCaption")));
    m_contextTitleLabel = label(QString::fromUtf8(u8"لم يتم التعرف على لعبة نشطة"), context, QStringLiteral("contentTitle"));
    m_contextDetailLabel = label(QString::fromUtf8(u8"افتح اللعبة أولًا، ثم أدخل UID الحساب."), context, QStringLiteral("contentSubtitle"));
    contextLayout->addWidget(m_contextTitleLabel);
    contextLayout->addWidget(m_contextDetailLabel);
    layout->addWidget(context);

    m_uidCard = panel(body);
    auto *uidLayout = new QVBoxLayout(m_uidCard);
    uidLayout->setContentsMargins(14, 12, 14, 12);
    uidLayout->setSpacing(8);
    uidLayout->addWidget(label(QString::fromUtf8(u8"UID الحساب"), m_uidCard, QStringLiteral("hudSectionCaption")));
    auto *uidRow = new QHBoxLayout;
    uidRow->setContentsMargins(0, 0, 0, 0);
    uidRow->setSpacing(8);
    m_uidInput = new QLineEdit(m_uidCard);
    m_uidInput->setMinimumHeight(36);
    m_uidInput->setAlignment(Qt::AlignRight);
    m_uidInput->setLayoutDirection(Qt::LeftToRight);
    m_resolveButton = new QPushButton(QString::fromUtf8(u8"جلب الحساب"), m_uidCard);
    m_resolveButton->setMinimumHeight(36);
    m_resolveButton->setCursor(Qt::PointingHandCursor);
    uidRow->addWidget(m_uidInput, 1);
    uidRow->addWidget(m_resolveButton, 0);
    uidLayout->addLayout(uidRow);
    m_uidMessageLabel = label(QString(), m_uidCard, QStringLiteral("nativeMetricText"));
    uidLayout->addWidget(m_uidMessageLabel);
    layout->addWidget(m_uidCard);

    m_accountCard = panel(body);
    auto *accountLayout = new QVBoxLayout(m_accountCard);
    accountLayout->setContentsMargins(14, 12, 14, 12);
    accountLayout->setSpacing(6);
    accountLayout->addWidget(label(QString::fromUtf8(u8"الحساب"), m_accountCard, QStringLiteral("hudSectionCaption")));
    m_accountTitleLabel = label(QString(), m_accountCard, QStringLiteral("contentTitle"));
    m_accountDetailLabel = label(QString(), m_accountCard, QStringLiteral("contentSubtitle"));
    m_accountWarningLabel = label(QString(), m_accountCard, QStringLiteral("nativeMetricText"));
    accountLayout->addWidget(m_accountTitleLabel);
    accountLayout->addWidget(m_accountDetailLabel);
    accountLayout->addWidget(m_accountWarningLabel);
    layout->addWidget(m_accountCard);

    m_charactersCard = panel(body);
    auto *charactersLayout = new QVBoxLayout(m_charactersCard);
    charactersLayout->setContentsMargins(14, 12, 14, 12);
    charactersLayout->setSpacing(8);
    charactersLayout->addWidget(label(QString::fromUtf8(u8"الشخصيات المتاحة من الحساب"), m_charactersCard, QStringLiteral("hudSectionCaption")));
    m_characterList = new QListWidget(m_charactersCard);
    m_characterList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_characterList->setLayoutDirection(Qt::RightToLeft);
    m_characterList->setMinimumHeight(160);
    charactersLayout->addWidget(m_characterList);
    layout->addWidget(m_charactersCard);

    m_commandCard = panel(body);
    auto *commandLayout = new QVBoxLayout(m_commandCard);
    commandLayout->setContentsMargins(14, 12, 14, 12);
    commandLayout->setSpacing(8);
    commandLayout->addWidget(label(QString::fromUtf8(u8"مركز أوامر الشخصية"), m_commandCard, QStringLiteral("hudSectionCaption")));
    m_selectedTitleLabel = label(QString(), m_commandCard, QStringLiteral("contentTitle"));
    m_selectedMetaLabel = label(QString(), m_commandCard, QStringLiteral("contentSubtitle"));
    commandLayout->addWidget(m_selectedTitleLabel);
    commandLayout->addWidget(m_selectedMetaLabel);
    m_evaluateButton = new QPushButton(QString::fromUtf8(u8"قيّم بناء هذه الشخصية"), m_commandCard);
    m_evaluateButton->setMinimumHeight(38);
    m_evaluateButton->setCursor(Qt::PointingHandCursor);
    commandLayout->addWidget(m_evaluateButton);

    auto *summary = panel(m_commandCard);
    auto *summaryLayout = new QGridLayout(summary);
    summaryLayout->setContentsMargins(12, 10, 12, 10);
    summaryLayout->setHorizontalSpacing(12);
    summaryLayout->setVerticalSpacing(8);
    m_scoreLabel = label(QString::fromUtf8(u8"نتيجة البناء: غير متاح"), summary, QStringLiteral("nativeMetricValue"));
    m_readinessLabel = label(QString::fromUtf8(u8"جاهزية الشخصية: غير متاح"), summary, QStringLiteral("nativeMetricText"));
    m_mainIssueLabel = label(QString::fromUtf8(u8"المشكلة الأساسية: غير متاح"), summary, QStringLiteral("nativeMetricText"));
    m_nextActionLabel = label(QString::fromUtf8(u8"أفضل خطوة الآن: غير متاح"), summary, QStringLiteral("nativeMetricText"));
    summaryLayout->addWidget(m_scoreLabel, 0, 0);
    summaryLayout->addWidget(m_readinessLabel, 0, 1);
    summaryLayout->addWidget(m_mainIssueLabel, 1, 0);
    summaryLayout->addWidget(m_nextActionLabel, 1, 1);
    commandLayout->addWidget(summary);

    auto *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(10);
    const auto addPanel = [this, grid](int row, int column, const QString &title, QPlainTextEdit **target) {
        auto *frame = panel(m_commandCard);
        auto *frameLayout = new QVBoxLayout(frame);
        frameLayout->setContentsMargins(12, 10, 12, 10);
        frameLayout->setSpacing(6);
        frameLayout->addWidget(label(title, frame, QStringLiteral("hudSectionCaption")));
        *target = readOnlyPanel(frame);
        frameLayout->addWidget(*target);
        grid->addWidget(frame, row, column);
    };
    addPanel(0, 0, QString::fromUtf8(u8"الإحصائيات الحالية"), &m_currentStatsPanel);
    addPanel(0, 1, QString::fromUtf8(u8"ملخص المعدات"), &m_currentEquipmentPanel);
    addPanel(1, 0, QString::fromUtf8(u8"البناء المقترح"), &m_recommendedBuildPanel);
    addPanel(1, 1, QString::fromUtf8(u8"الإحصائيات المطلوبة"), &m_statPrioritiesPanel);
    addPanel(2, 0, QString::fromUtf8(u8"أولوية التطوير"), &m_upgradePanel);
    addPanel(2, 1, QString::fromUtf8(u8"الفريق المناسب"), &m_teamPanel);
    commandLayout->addLayout(grid);
    layout->addWidget(m_commandCard);
    layout->addStretch(1);

    scroll->setWidget(body);
    root->addWidget(scroll);

    connect(m_resolveButton, &QPushButton::clicked, this, &CharacterLabView::requestResolve);
    connect(m_uidInput, &QLineEdit::returnPressed, this, &CharacterLabView::requestResolve);
    connect(m_evaluateButton, &QPushButton::clicked, &m_service, &UidAccountBuilderService::evaluateSelectedCharacter);
    connect(m_characterList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current) {
        if (current == nullptr)
        {
            return;
        }
        const QString characterId = current->data(Qt::UserRole).toString().trimmed();
        if (!characterId.isEmpty())
        {
            m_service.selectCharacter(characterId);
        }
    });
}

void CharacterLabView::connectService()
{
    connect(&m_service, &UidAccountBuilderService::contextChanged, this, &CharacterLabView::updateContextCard);
    connect(&m_service, &UidAccountBuilderService::resolveStarted, this, [this]() {
        updateResolveState(true);
    });
    connect(&m_service, &UidAccountBuilderService::resolveFinished, this, [this](const AccountResolveResult &result) {
        updateResolveState(false);
        showResolveResult(result);
    });
    connect(&m_service, &UidAccountBuilderService::resolveFailed, this, [this](const QString &message) {
        m_uidMessageLabel->setText(message);
    });
    connect(&m_service, &UidAccountBuilderService::accountChanged, this, &CharacterLabView::showAccount);
    connect(&m_service, &UidAccountBuilderService::accountCleared, this, &CharacterLabView::clearAccountUi);
    connect(&m_service, &UidAccountBuilderService::characterSelected, this, &CharacterLabView::showSelectedCharacter);
    connect(&m_service, &UidAccountBuilderService::evaluationReady, this, &CharacterLabView::showEvaluation);
    connect(&m_service, &UidAccountBuilderService::stateChanged, this, [this](const QString &message) {
        m_statusLabel->setText(message);
    });
}

void CharacterLabView::updateContextCard(const DetectedGameContext &context)
{
    if (!context.detected)
    {
        m_contextTitleLabel->setText(QString::fromUtf8(u8"لم يتم التعرف على لعبة نشطة"));
        m_contextDetailLabel->setText(QString::fromUtf8(u8"افتح اللعبة أولًا، ثم أدخل UID الحساب."));
        m_uidCard->setVisible(false);
        return;
    }
    m_contextTitleLabel->setText(QString::fromUtf8(u8"اللعبة الحالية: %1").arg(context.gameName));
    if (!context.supported)
    {
        m_contextDetailLabel->setText(QString::fromUtf8(u8"هذه اللعبة لا تدعم جلب الحساب عبر UID حاليًا."));
        m_uidCard->setVisible(false);
        return;
    }
    if (context.retainedState == RetainedGameContextState::GameRunningInBackground)
    {
        m_contextDetailLabel->setText(QString::fromUtf8(u8"اللعبة تعمل في الخلفية. ما زال LiveGame محتفظًا بسياق اللعبة."));
    }
    else if (context.retainedState == RetainedGameContextState::GameLostPendingGrace)
    {
        m_contextDetailLabel->setText(QString::fromUtf8(u8"ما زال LiveGame محتفظًا بسياق اللعبة مؤقتًا."));
    }
    else
    {
        m_contextDetailLabel->setText(QString::fromUtf8(u8"أدخل UID الحساب لجلب الشخصيات المعروضة للعامة أو البيانات المتاحة من الحساب."));
    }
    m_uidCard->setVisible(true);
}

void CharacterLabView::updateResolveState(const bool active)
{
    m_resolveButton->setEnabled(!active);
    m_uidInput->setEnabled(!active);
    m_uidMessageLabel->setText(active ? QString::fromUtf8(u8"يتم جلب بيانات الحساب المتاحة...") : QString());
}

void CharacterLabView::showResolveResult(const AccountResolveResult &result)
{
    m_uidMessageLabel->setText(result.userMessageAr);
    if (!result.success)
    {
        clearAccountUi();
    }
}

void CharacterLabView::showAccount(const ResolvedGameAccount &account)
{
    m_account = account;
    m_accountCard->setVisible(true);
    m_charactersCard->setVisible(true);
    const QString name = account.displayName.trimmed().isEmpty() ? QString::fromUtf8(u8"الحساب") : account.displayName.trimmed();
    m_accountTitleLabel->setText(name);
    m_accountDetailLabel->setText(QString::fromUtf8(u8"UID: %1\nمستوى الحساب: %2\nحالة الظهور: %3\nنطاق البيانات: %4\nعدد الشخصيات المتاحة: %5")
                                      .arg(account.uid,
                                           optionalIntText(account.accountLevel),
                                           visibilityLabelAr(account.visibilityState),
                                           coverageLabelAr(account.coverageState),
                                           QString::number(account.availableCharacters.size())));
    QStringList warnings = account.warnings;
    if (account.coverageState != AccountCoverageState::Complete)
    {
        warnings.append(incompleteDataWarning());
    }
    warnings.removeDuplicates();
    m_accountWarningLabel->setText(warnings.join(QString::fromUtf8(u8"\n")));
    populateCharacters(account);
}

void CharacterLabView::clearAccountUi()
{
    m_account.reset();
    m_selectedCharacter.reset();
    if (m_accountCard != nullptr)
    {
        m_accountCard->setVisible(false);
    }
    if (m_charactersCard != nullptr)
    {
        m_charactersCard->setVisible(false);
    }
    if (m_commandCard != nullptr)
    {
        m_commandCard->setVisible(false);
    }
    if (m_characterList != nullptr)
    {
        m_characterList->clear();
    }
}

void CharacterLabView::populateCharacters(const ResolvedGameAccount &account)
{
    m_characterList->clear();
    for (const ResolvedAccountCharacter &character : account.availableCharacters)
    {
        auto *item = new QListWidgetItem(QString::fromUtf8(u8"%1\n%2")
                                             .arg(displayNameForCharacter(character),
                                                  character.roleTags.join(QString::fromUtf8(u8"، "))),
                                         m_characterList);
        item->setData(Qt::UserRole, character.characterId);
    }
    if (account.availableCharacters.isEmpty())
    {
        auto *item = new QListWidgetItem(QString::fromUtf8(u8"لا توجد شخصيات معروضة للعامة لهذا الحساب."), m_characterList);
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
}

void CharacterLabView::showSelectedCharacter(const ResolvedAccountCharacter &character)
{
    m_selectedCharacter = character;
    m_commandCard->setVisible(true);
    m_selectedTitleLabel->setText(displayNameForCharacter(character));
    m_selectedMetaLabel->setText(characterMetaLines(character).join(QString::fromUtf8(u8"\n")));
    m_scoreLabel->setText(QString::fromUtf8(u8"نتيجة البناء: غير متاح"));
    m_readinessLabel->setText(QString::fromUtf8(u8"جاهزية الشخصية: غير متاح"));
    m_mainIssueLabel->setText(QString::fromUtf8(u8"المشكلة الأساسية: غير متاح"));
    m_nextActionLabel->setText(QString::fromUtf8(u8"أفضل خطوة الآن: غير متاح"));
    setPanelText(m_currentStatsPanel, QStringList{QString::fromUtf8(u8"اضغط قيّم بناء هذه الشخصية لعرض الإحصائيات الحالية.")});
    setPanelText(m_currentEquipmentPanel, QStringList{QString::fromUtf8(u8"اضغط قيّم بناء هذه الشخصية لعرض ملخص المعدات.")});
    setPanelText(m_recommendedBuildPanel, QStringList{QString::fromUtf8(u8"سيظهر البناء المقترح بعد التقييم.")});
    setPanelText(m_statPrioritiesPanel, QStringList{QString::fromUtf8(u8"ستظهر الإحصائيات المطلوبة بعد التقييم.")});
    setPanelText(m_upgradePanel, QStringList{QString::fromUtf8(u8"ستظهر أولوية التطوير بعد التقييم.")});
    setPanelText(m_teamPanel, QStringList{QString::fromUtf8(u8"سيظهر الفريق المناسب إذا كانت بيانات الفريق متاحة.")});
}

void CharacterLabView::showEvaluation(const CharacterBuildEvaluation &evaluation)
{
    if (!evaluation.success)
    {
        m_mainIssueLabel->setText(QString::fromUtf8(u8"المشكلة الأساسية: %1").arg(evaluation.mainIssueAr));
        m_nextActionLabel->setText(QString::fromUtf8(u8"أفضل خطوة الآن: %1").arg(evaluation.bestNextActionAr));
        return;
    }
    m_scoreLabel->setText(QString::fromUtf8(u8"نتيجة البناء: %1").arg(scoreText(evaluation.score.overallScore)));
    m_readinessLabel->setText(QString::fromUtf8(u8"جاهزية الشخصية: %1").arg(evaluation.readinessAr));
    m_mainIssueLabel->setText(QString::fromUtf8(u8"المشكلة الأساسية: %1").arg(evaluation.mainIssueAr));
    m_nextActionLabel->setText(QString::fromUtf8(u8"أفضل خطوة الآن: %1").arg(evaluation.bestNextActionAr));
    setPanelText(m_currentStatsPanel, evaluation.currentStatsAr);
    setPanelText(m_currentEquipmentPanel, evaluation.currentEquipmentAr);
    setPanelText(m_recommendedBuildPanel,
                 QStringList{evaluation.recommendedBuild.titleAr,
                             evaluation.recommendedBuild.summaryAr,
                             QString::fromUtf8(u8"نتيجة توازن الإحصائيات: %1").arg(scoreText(evaluation.score.statBalanceScore)),
                             QString::fromUtf8(u8"نتيجة جودة المعدات: %1").arg(scoreText(evaluation.score.equipmentQualityScore)),
                             QString::fromUtf8(u8"نتيجة قيمة الاستثمار: %1").arg(scoreText(evaluation.score.investmentEfficiencyScore))});
    setPanelText(m_statPrioritiesPanel, evaluation.recommendedBuild.statPrioritiesAr);
    QStringList upgradeLines;
    for (const UpgradeRecommendation &upgrade : evaluation.recommendedBuild.upgradePriorities)
    {
        upgradeLines.append(QString::fromUtf8(u8"%1. %2").arg(QString::number(upgrade.rank), upgrade.titleAr));
        upgradeLines.append(upgrade.reasonAr);
    }
    setPanelText(m_upgradePanel, upgradeLines);
    setPanelText(m_teamPanel,
                 QStringList{evaluation.teamFit.summaryAr,
                             QString::fromUtf8(u8"نتيجة توافق الفريق: %1").arg(scoreText(evaluation.teamFit.score))}
                     + evaluation.teamFit.roleNotesAr);
    if (!evaluation.warningsAr.isEmpty())
    {
        m_accountWarningLabel->setText((m_accountWarningLabel->text().split(QLatin1Char('\n')) + evaluation.warningsAr).join(QString::fromUtf8(u8"\n")));
    }
}

void CharacterLabView::requestResolve()
{
    m_service.resolveUid(m_uidInput->text());
}

void CharacterLabView::setPanelText(QPlainTextEdit *panel, const QStringList &lines)
{
    if (panel == nullptr)
    {
        return;
    }
    panel->setPlainText(lines.join(QString::fromUtf8(u8"\n")));
}
