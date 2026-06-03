#pragma once

#include <QDialog>
#include <QStringList>

#include "context/quest_help_client.h"
#include "context/quest_help_flow.h"
#include "context/quest_objective_extractor.h"

class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QWidget;
class QFrame;
class QuestHelpAnalysisIndicator;
class QuestHelpService;
class QHideEvent;
class QShowEvent;

class QuestHelpDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit QuestHelpDialog(QuestHelpService *service, QWidget *parent = nullptr);

    void beginQuestRead(const QString &requestId,
                        const QString &gameId,
                        const QString &gameTitle,
                        const QString &questSignature = QString(),
                        const QString &questStableSignature = QString());
    void requestFromEvidence(const QuestOcrEvidence &evidence, const QStringList &contextLines);
    void showQuestReadFailure(const QString &gameId,
                              const QString &gameTitle,
                              const QString &message,
                              const QString &subtitle = QString(),
                              const QString &reason = QString(),
                              const QString &requestId = QString());

signals:
    void visibilityChanged(bool visible);
    void retryRequested();

private slots:
    void handleQuestHelpReady(const QuestHelpResult &result);
    void openYouTubeSearch();

private:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void buildUi();
    void transitionFlowState(QuestHelpFlowState state,
                             const QString &event,
                             const QString &reason = QString());
    void showLoadingState();
    void showSuccessState(const QuestHelpResult &result);
    void showFailureState(const QString &message, bool allowRetry);
    void updateHeaderBar(const QString &gameTitle = QString());
    void setContentSection(QFrame *sectionFrame,
                           QLabel *titleLabel,
                           QLabel *bodyLabel,
                           const QString &title,
                           const QString &body,
                           const QString &tone = QString(),
                           const QString &fallback = QString());
    QString userFacingErrorText(const QuestHelpResult &result) const;
    void updateYouTubeButtonState();
    QString youtubeSearchQuery() const;
    void presentWindow();
    bool isShowingSuccessfulQuest() const;
    bool isSameDisplayedQuestStage(const QString &gameId,
                                   const QString &questTitle,
                                   const QString &objectiveText,
                                   const QString &locationText,
                                   const QString &descriptionText,
                                   const QString &questSignature = QString()) const;
    bool isSameDisplayedQuestFamily(const QString &gameId,
                                    const QString &questTitle,
                                    const QString &objectiveText,
                                    const QString &locationText,
                                    const QString &descriptionText,
                                    const QString &questStableSignature = QString()) const;
    static int qualityTierRank(QuestHelpQualityTier tier);

    QuestHelpService *m_service = nullptr;
    QuestHelpFlowState m_flowState = QuestHelpFlowState::Idle;
    QString m_lastCancelledRequestId;
    QString m_currentRequestId;
    QString m_currentQuestStableSignature;
    QString m_currentQuestSignature;
    QString m_currentGameId;
    QString m_currentGameTitle;
    QString m_currentQuestTitle;
    QString m_currentObjectiveText;
    QString m_currentLocationText;
    QString m_currentDescriptionText;
    QString m_currentExplanationText;
    QuestHelpQualityTier m_currentQualityTier = QuestHelpQualityTier::None;

    QFrame *m_shellFrame = nullptr;
    QLabel *m_headerTitleLabel = nullptr;
    QLabel *m_headerGameLabel = nullptr;
    QFrame *m_bodyFrame = nullptr;
    QStackedWidget *m_stateStack = nullptr;
    QWidget *m_loadingPage = nullptr;
    QWidget *m_contentPage = nullptr;
    QWidget *m_errorPage = nullptr;
    QuestHelpAnalysisIndicator *m_loadingIndicator = nullptr;
    QLabel *m_errorLabel = nullptr;
    QFrame *m_resultCard = nullptr;
    QFrame *m_titleSection = nullptr;
    QLabel *m_titleSectionLabel = nullptr;
    QLabel *m_titleValueLabel = nullptr;
    QFrame *m_translationSection = nullptr;
    QLabel *m_translationSectionLabel = nullptr;
    QLabel *m_translationValueLabel = nullptr;
    QFrame *m_objectiveSection = nullptr;
    QLabel *m_objectiveSectionLabel = nullptr;
    QLabel *m_objectiveValueLabel = nullptr;
    QFrame *m_locationSection = nullptr;
    QLabel *m_locationSectionLabel = nullptr;
    QLabel *m_locationValueLabel = nullptr;
    QScrollArea *m_contentScrollArea = nullptr;
    QPushButton *m_youtubeButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    QPushButton *m_footerCloseButton = nullptr;
};
