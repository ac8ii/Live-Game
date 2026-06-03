#include "ui/game_story_brief_dialog.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

#include "context/game_story_brief_service.h"
#include "core/utility.h"

namespace
{

QFrame *makeStoryPanel(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

}

GameStoryBriefDialog::GameStoryBriefDialog(GameStoryBriefService *service, QWidget *parent)
    : QDialog(parent)
    , m_service(service)
{
    buildUi();

    if (m_service != nullptr)
    {
        connect(m_service, &GameStoryBriefService::briefReady, this, &GameStoryBriefDialog::handleBriefReady);
    }
}

void GameStoryBriefDialog::openForGame(const QString &gameId, const QString &gameTitle)
{
    const QString normalizedGameId = gameId.trimmed();
    const QString normalizedTitle = gameTitle.trimmed();
    if (normalizedTitle.isEmpty())
    {
        return;
    }

    const bool sameGame = matchesCurrentGame(normalizedGameId, normalizedTitle);
    m_currentGameId = normalizedGameId;
    m_currentGameTitle = normalizedTitle;

    if (m_titleLabel != nullptr)
    {
        m_titleLabel->setText(m_currentGameTitle);
    }

    if (sameGame)
    {
        presentWindow();
        return;
    }

    if (m_service != nullptr && m_service->hasCachedBrief(m_currentGameId, m_currentGameTitle))
    {
        const GameStoryBriefResult cached = m_service->cachedBrief(m_currentGameId, m_currentGameTitle);
        showSuccessState(cached.briefText);
        presentWindow();
        return;
    }

    showLoadingState();
    m_currentRequestId = m_service != nullptr
        ? m_service->requestBrief(m_currentGameId, m_currentGameTitle)
        : QString();
    presentWindow();
}

void GameStoryBriefDialog::handleBriefReady(const GameStoryBriefResult &result)
{
    if (result.requestId.isEmpty() || result.requestId != m_currentRequestId)
    {
        return;
    }

    if (result.success)
    {
        showSuccessState(result.briefText);
        return;
    }

    showFailureState(result);
}

void GameStoryBriefDialog::retryCurrentGame()
{
    if (m_service == nullptr || m_currentGameTitle.trimmed().isEmpty())
    {
        return;
    }

    showLoadingState();
    m_currentRequestId = m_service->requestBrief(m_currentGameId, m_currentGameTitle);
}

void GameStoryBriefDialog::buildUi()
{
    setObjectName(QStringLiteral("gameStoryBriefDialog"));
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("نبذة اللعبة"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    setMinimumSize(620, 500);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(26, 24, 26, 22);
    dialogLayout->setSpacing(16);

    m_titleLabel = new QLabel(QStringLiteral("نبذة اللعبة"), this);
    m_titleLabel->setObjectName(QStringLiteral("storyBriefDialogTitle"));
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->setWordWrap(true);
    dialogLayout->addWidget(m_titleLabel);

    m_subtitleLabel = new QLabel(QStringLiteral("نبذة عربية رسمية الأسلوب دون حرق"), this);
    m_subtitleLabel->setObjectName(QStringLiteral("storyBriefDialogSubtitle"));
    m_subtitleLabel->setAlignment(Qt::AlignCenter);
    m_subtitleLabel->setWordWrap(true);
    dialogLayout->addWidget(m_subtitleLabel);

    m_stateStack = new QStackedWidget(this);
    dialogLayout->addWidget(m_stateStack, 1);

    m_loadingPage = new QWidget(this);
    auto *loadingPageLayout = new QVBoxLayout(m_loadingPage);
    loadingPageLayout->setContentsMargins(0, 0, 0, 0);
    auto *loadingPanel = makeStoryPanel(QStringLiteral("storyBriefLoadingPanel"));
    auto *loadingPanelLayout = new QVBoxLayout(loadingPanel);
    loadingPanelLayout->setContentsMargins(26, 28, 26, 28);
    loadingPanelLayout->setSpacing(14);
    loadingPanelLayout->addStretch(1);
    m_loadingLabel = new QLabel(QStringLiteral("جارٍ إعداد نبذة اللعبة..."), loadingPanel);
    m_loadingLabel->setObjectName(QStringLiteral("storyBriefLoadingLabel"));
    m_loadingLabel->setAlignment(Qt::AlignCenter);
    m_loadingLabel->setWordWrap(true);
    loadingPanelLayout->addWidget(m_loadingLabel);
    m_loadingProgress = new QProgressBar(loadingPanel);
    m_loadingProgress->setObjectName(QStringLiteral("storyBriefProgress"));
    m_loadingProgress->setRange(0, 0);
    m_loadingProgress->setTextVisible(false);
    loadingPanelLayout->addWidget(m_loadingProgress);
    loadingPanelLayout->addStretch(1);
    loadingPageLayout->addWidget(loadingPanel);
    m_stateStack->addWidget(m_loadingPage);

    m_contentPage = new QWidget(this);
    auto *contentPageLayout = new QVBoxLayout(m_contentPage);
    contentPageLayout->setContentsMargins(0, 0, 0, 0);
    auto *contentPanel = makeStoryPanel(QStringLiteral("storyBriefContentPanel"));
    auto *contentPanelLayout = new QVBoxLayout(contentPanel);
    contentPanelLayout->setContentsMargins(18, 18, 18, 18);
    contentPanelLayout->setSpacing(0);
    auto *scrollArea = new QScrollArea(contentPanel);
    scrollArea->setObjectName(QStringLiteral("storyBriefScrollArea"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *scrollWidget = new QWidget(scrollArea);
    auto *scrollLayout = new QVBoxLayout(scrollWidget);
    scrollLayout->setContentsMargins(8, 6, 8, 6);
    scrollLayout->setSpacing(0);
    m_summaryLabel = new QLabel(scrollWidget);
    m_summaryLabel->setObjectName(QStringLiteral("storyBriefBody"));
    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_summaryLabel->setLayoutDirection(Qt::RightToLeft);
    m_summaryLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);
    scrollLayout->addWidget(m_summaryLabel);
    scrollLayout->addStretch(1);
    scrollArea->setWidget(scrollWidget);
    contentPanelLayout->addWidget(scrollArea);
    contentPageLayout->addWidget(contentPanel);
    m_stateStack->addWidget(m_contentPage);

    m_errorPage = new QWidget(this);
    auto *errorPageLayout = new QVBoxLayout(m_errorPage);
    errorPageLayout->setContentsMargins(0, 0, 0, 0);
    auto *errorPanel = makeStoryPanel(QStringLiteral("storyBriefErrorPanel"));
    auto *errorPanelLayout = new QVBoxLayout(errorPanel);
    errorPanelLayout->setContentsMargins(26, 28, 26, 28);
    errorPanelLayout->setSpacing(12);
    errorPanelLayout->addStretch(1);
    m_errorLabel = new QLabel(errorPanel);
    m_errorLabel->setObjectName(QStringLiteral("storyBriefErrorLabel"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setAlignment(Qt::AlignCenter);
    errorPanelLayout->addWidget(m_errorLabel);
    errorPanelLayout->addStretch(1);
    errorPageLayout->addWidget(errorPanel);
    m_stateStack->addWidget(m_errorPage);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->setContentsMargins(0, 0, 0, 0);
    buttonRow->setSpacing(10);
    buttonRow->addStretch(1);
    m_retryButton = new QPushButton(QStringLiteral("إعادة المحاولة"), this);
    m_retryButton->setObjectName(QStringLiteral("storyBriefRetryButton"));
    m_retryButton->setVisible(false);
    buttonRow->addWidget(m_retryButton);
    m_closeButton = new QPushButton(QStringLiteral("إغلاق"), this);
    m_closeButton->setObjectName(QStringLiteral("storyBriefCloseButton"));
    buttonRow->addWidget(m_closeButton);
    dialogLayout->addLayout(buttonRow);

    connect(m_retryButton, &QPushButton::clicked, this, &GameStoryBriefDialog::retryCurrentGame);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::hide);

    showLoadingState();
}

void GameStoryBriefDialog::showLoadingState()
{
    m_currentRequestId.clear();
    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(false);
    }
    if (m_stateStack != nullptr && m_loadingPage != nullptr)
    {
        m_stateStack->setCurrentWidget(m_loadingPage);
    }
}

void GameStoryBriefDialog::showSuccessState(const QString &briefText)
{
    m_currentRequestId.clear();
    if (m_summaryLabel != nullptr)
    {
        m_summaryLabel->setText(briefText);
    }
    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(false);
    }
    if (m_stateStack != nullptr && m_contentPage != nullptr)
    {
        m_stateStack->setCurrentWidget(m_contentPage);
    }
}

void GameStoryBriefDialog::showFailureState(const GameStoryBriefResult &result)
{
    m_currentRequestId.clear();
    if (m_errorLabel != nullptr)
    {
        m_errorLabel->setText(userFacingErrorText(result));
    }
    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(true);
    }
    if (m_stateStack != nullptr && m_errorPage != nullptr)
    {
        m_stateStack->setCurrentWidget(m_errorPage);
    }
}

QString GameStoryBriefDialog::userFacingErrorText(const GameStoryBriefResult &result) const
{
    switch (result.failureReason)
    {
    case GameStoryBriefFailureReason::MissingApiKey:
        return QStringLiteral("تعذر إعداد نبذة اللعبة حالياً لأن مفتاح OpenAI غير متوفر لهذه الميزة.");
    case GameStoryBriefFailureReason::Timeout:
        return QStringLiteral("استغرقت خدمة النبذة وقتاً أطول من المتوقع. يمكنك إعادة المحاولة بعد لحظات.");
    case GameStoryBriefFailureReason::NetworkError:
        return QStringLiteral("تعذر الاتصال بخدمة نبذة اللعبة حالياً. حاول مرة أخرى.");
    case GameStoryBriefFailureReason::EmptyResponse:
    case GameStoryBriefFailureReason::InvalidResponse:
        return QStringLiteral("تعذر تجهيز نبذة مناسبة لهذه اللعبة حالياً. يمكنك إعادة المحاولة.");
    case GameStoryBriefFailureReason::None:
        break;
    }

    return QStringLiteral("تعذر تحميل نبذة اللعبة حالياً. حاول مرة أخرى.");
}

void GameStoryBriefDialog::presentWindow()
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

bool GameStoryBriefDialog::matchesCurrentGame(const QString &gameId, const QString &gameTitle) const
{
    return Utility::normalizeComparableText(m_currentGameId) == Utility::normalizeComparableText(gameId)
        && Utility::normalizeComparableText(m_currentGameTitle) == Utility::normalizeComparableText(gameTitle);
}
