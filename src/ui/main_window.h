#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

#include "core/config_manager.h"
#include "core/logging.h"
#include "core/session_state.h"
#include "core/types.h"
#include "context/game_story_brief_client.h"
#include "context/quest_help_flow.h"
#include "context/quest_help_client.h"
#include "context/quest_objective_extractor.h"
#include "feed/translation_correction_capture.h"
#include "feed/translation_feed_ui_adapter.h"
#include "ui/nyra/nyra_state.h"
#include "ui/quest_assist_controller.h"

class QLabel;
class QComboBox;
class QCheckBox;
class QCloseEvent;
class QDialog;
class QAction;
class QMenu;
class QPushButton;
class QEvent;
class QMoveEvent;
class QResizeEvent;
class QScrollArea;
class QShowEvent;
class QShortcut;
class QStackedWidget;
class QSplitter;
class QTimer;
class QFrame;
class QBoxLayout;
class QVBoxLayout;
class QWidget;
class QByteArray;
class GameStoryBriefDialog;
class GameStoryBriefService;
class QuestHelpDialog;
class QuestOcrService;
class QuestHelpService;
class OverlayThemePreviewWidget;
class MascotArtWidget;
class ChameleonModeController;
class LiveGameSlideOverSheet;
class LiveGameSubtitleStage;
class LiveGameAudioMeterWidget;
class AccountDialog;
class LoginDialog;
class SubscriptionDialog;
class BackendAuthClient;
class UiGuideView;
class GamePacksView;
class CharacterLabView;
class NyraController;
class NyraPresenceWidget;
class QuestAssistOverlayWindow;
class QuestAssistController;
struct ChameleonThemePack;
namespace livegame::ui
{
class ModernWindowChrome;
}

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(SessionState *sessionState, QWidget *parent = nullptr);
    ~MainWindow() override;

    void applySettings(const AppSettings &settings);
    AppSettings currentSettings() const;
    void beginStartupLoginFlow();

public slots:
    void appendLogEntry(const LogEntry &entry);
    void handleCorrectionCaptureResult(const TranslationCorrectionCaptureResult &result);

signals:
    void startRequested();
    void stopRequested();
    void settingsChanged(const AppSettings &settings);
    void correctionCaptureRequested(const TranslationCorrectionCaptureRequest &request);
    void questAssistCardStateForOverlayChanged(const QuestAssistCardState &state);

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;

private:
    enum class LayoutMode
    {
        Full,
        Medium,
        Compact
    };

    enum class WorkspaceSection
    {
        Live,
        UiGuide,
        GamePacks,
        CharacterLab
    };

    struct TranslationHistoryItem
    {
        QString translation;
        QString source;
        QString feedEntryId;
        QString logicalRequestId;
        QString subtitleUnitId;
        QString correctionId;
        QString correctionStatus = QStringLiteral("none");
        QString sourceHash;
        qint64 sequence = 0;
        bool finalPresentation = false;
        bool correctionPending = false;
        bool hasAcceptedCorrection = false;
        QString timestamp;
        QString contextTitle;
    };

    struct StoryBriefTarget
    {
        QString gameId;
        QString gameTitle;
        bool valid = false;
    };

    struct QuestHelpTarget
    {
        QString gameId;
        QString gameTitle;
        QStringList contextLines;
        quintptr targetWindowHandle = 0;
        QRect targetWindowRect;
        QString targetExecutablePath;
        bool liveCaptureAvailable = false;
        bool snapshotAvailable = false;
        QString unavailableReason;
        bool valid = false;
    };

    static constexpr int kTranslationHistoryCapacity = 30;
    static constexpr int kPersistentContentStabilityWindowMs = 12000;
    static constexpr int kQuestHelpMaximumLines = 6;
    static constexpr int kQuestHelpOcrTimeoutMs = 4500;
    static constexpr qint64 kQuestSnapshotFreshnessWindowMs = 15LL * 60LL * 1000LL;
    static constexpr int kQuestSnapshotRefreshWarmMs = 1600;
    static constexpr int kQuestSnapshotRefreshSteadyMs = 1600;
    static constexpr int kQuestHelpAutoRegenerateDebounceMs = 500;

    void buildUi();
    void applyNativeWindowChrome();
    void updateModernChromeState();
    void toggleMaximizedState();
    QFrame *buildDesktopRoot(QWidget *root);
    QFrame *buildDesktopWorkspace(QWidget *root);
    QFrame *buildLeftControlRail(QWidget *parent);
    QFrame *buildGameAssistHub(QWidget *parent);
    QFrame *buildQuickToolsRow(QWidget *parent);
    QFrame *buildPersistentTranslationFeed(QWidget *parent);
    void applyDesktopTheme();
    void refreshDesktopVisualState();
    void buildSettingsDialog();
    void connectSessionState();
    void emitSettingsChanged();
    void setSelectedAudioInputMode(AudioInputMode mode, bool emitChanged = true);
    void syncAudioInputModeButtons();
    void openSettingsDialog();
    void updateResponsiveLayout();
    void applyWorkspaceSectionLayout();
    void noteWindowInteraction();
    void setWorkspaceInteractionPerformanceMode(bool enabled);
    LayoutMode layoutModeForWidth(int width) const;
    void scheduleAudioActivityUiUpdate(const AudioActivitySnapshot &activity);
    void applyPendingAudioActivityUiUpdate();
    void scheduleRefreshUiState();
    void refreshUiState();
    void updateNyraState();
    int workspaceSectionStackIndex(WorkspaceSection section) const;
    void switchWorkspaceSection(WorkspaceSection section);
    void openLiveSection();
    void openUiGuideSection();
    void openGamePacksSection();
    void openCharacterLabSection();
    void syncIdentityActionShelfVisibility();
    void updateContextBar();
    void updateHeroPresentation();
    void updateControlPresentation();
    void updateBrandPresentation();
    void applyChameleonPack(const ChameleonThemePack &pack);
    void updateHistoryView();
    bool backendTranslationFeedUiEnabled() const;
    bool correctionCaptureUiEnabled() const;
    void handleTranslationFeedSnapshotChanged(const TranslationFeedSnapshot &snapshot);
    void applyBackendTranslationFeedRows(const QVector<TranslationFeedUiRow> &rows);
    void openCorrectionDialogForHistoryItem(const TranslationHistoryItem &item);
    void updateRuntimeStatus(const RuntimeStatusSnapshot &snapshot);
    void updateDiagnosticNotes(const DiagnosticEventList &events);
    void handleEmbeddedQuestHelpReady(const QuestHelpResult &result);
    void handleQuestOcrEvidenceReady(const QuestOcrEvidence &evidence);
    void transitionQuestHelpFlow(const QString &requestId,
                                 QuestHelpFlowState state,
                                 const QString &event,
                                 const QString &reason = QString(),
                                 const QString &layout = QString(),
                                 const QString &cacheKey = QString());
    void scheduleQuestSnapshotRefresh(const RuntimeStatusSnapshot &snapshot);
    void requestBackgroundQuestSnapshot();
    void storeQuestContextSnapshot(const QuestOcrEvidence &evidence,
                                   const QStringList &contextLines,
                                   bool backgroundCaptured);
    QuestContextSnapshot latestQuestSnapshotForGame(const QString &gameId) const;
    std::optional<QuestAssistSourceText> extractQuestAssistSourceText() const;
    bool hasFreshQuestSnapshotForGame(const QString &gameId) const;
    bool hasLiveQuestCaptureTarget(const QString &gameId) const;
    void scheduleQuestHelpAutoGeneration(const QuestContextSnapshot &snapshot,
                                         bool signatureChanged);
    void requestAutoQuestHelpForPendingSignature();
    QString requestQuestHelpFromSnapshot(const QuestContextSnapshot &snapshot,
                                         bool presentDialog,
                                         bool autoTriggered,
                                         const QString &requestId = QString());
    void syncPersistentContentState(const RuntimeStatusSnapshot &snapshot);
    RuntimeStatusSnapshot stableContentStatus() const;
    bool hasUsableContentState(const RuntimeStatusSnapshot &snapshot) const;
    void clearPersistentContentState();
    void updatePill(QLabel *pill, const QString &text, const QString &tone);
    void updateSettingsPreview();
    void syncEmbeddedCards(const QuestHelpTarget &questTarget);
    void positionQuestAssistCard();
    void updateQuestAssistOverlayTarget(const QuestHelpTarget &target);
    void renderQuestAssistOverlay();
    void updateQuestAssistTarget(const QuestHelpTarget &target);
    void publishQuestAssistMissionFromResult(const QuestHelpResult &result);
    bool registerQuestAssistGlobalHotkey();
    void unregisterQuestAssistGlobalHotkey();
    void initializeQuestAssistHotkey();
    void toggleQuestAssistCard();
    void hideQuestAssistCard();
    void requestQuestAssistOnDemandRead(const QuestHelpTarget &target);
    void handleQuestAssistOcrEvidence(const QuestOcrEvidence &evidence);
    bool tryShowCachedQuestAssistResult(const QuestHelpTarget &target);
    QString questAssistMissionHashForSnapshot(const QuestContextSnapshot &snapshot) const;
    QString questAssistMissionHashForEvidence(const QuestOcrEvidence &evidence) const;
    void trackQuestAssistMissionHash(const QString &gameId,
                                     const QString &missionHash,
                                     const QString &source);
    bool questAssistNoResultCooldownActive(const QString &gameId,
                                           const QString &missionHash,
                                           const QString &source) const;
    void setQuestAssistNoResultCooldown(const QString &gameId,
                                        const QString &missionHash,
                                        const QString &reason);
    bool questAssistHasDuplicateRequest(const QString &gameId,
                                        const QString &questSignature,
                                        const QString &questStableSignature,
                                        const QString &missionHash = QString()) const;
    void syncEmbeddedQuestCard(const QuestHelpTarget &target);
    void showEmbeddedQuestResult(const QuestHelpResult &result);
    void showEmbeddedQuestStatus(const QString &gameId,
                                 const QString &questSignature,
                                 const QString &questStableSignature,
                                 const QString &statusText,
                                 bool loading);
    void clearEmbeddedQuestCard();
    void handleTranscriptPreviewChanged(const QString &preview);
    void handleSubtitlePresentationChanged(const SubtitlePresentationSnapshot &presentation);
    void recordHistoryLine(const QString &translationText,
                           const QString &sourceText,
                           const SubtitlePresentationSnapshot &presentation = SubtitlePresentationSnapshot{});
    bool shouldPromoteTranslationToHistory(const QString &currentText, const QString &nextText) const;
    const ChameleonThemePack &resolvedChameleonPack() const;
    void refreshPillStyles();
    void applyPillTheme(QLabel *pill, const ChameleonThemePack &pack) const;
    void refreshActionButtonStyles(const ChameleonThemePack &pack);
    void applyHistoryEntryTheme(QFrame *entryCard, const ChameleonThemePack &pack) const;
    QStringList currentQuestHelpContextLines() const;
    StoryBriefTarget currentStoryBriefTarget() const;
    QuestHelpTarget currentQuestHelpTarget() const;
    void completeLogin(const QString &email, const QString &idToken);
    void openStoryBriefDialog();
    void handleStoryBriefReady(const GameStoryBriefResult &result);
    void openAccountDialog();
    void openQuestHelpDialog();
    void openLoginDialog();
    void openSubscriptionDialog();
    void handleSignOutRequested();
    void handleSessionRestored(bool success, const QString &message, const QString &email, const QString &token);
    void handleLogoutFinished(bool success, const QString &message);
    void handleLoginDialogDismissed();
    QString questHelpReadFailureText(const QuestHelpTarget &target,
                                     const QString &reason) const;
    QString questHelpButtonToolTip(const QuestHelpTarget &target) const;
    QPixmap resolveContentIcon(const RuntimeStatusSnapshot &snapshot, int size);
    QPixmap buildFallbackContentIcon(const RuntimeStatusSnapshot &snapshot, int size) const;
    QString currentTargetLanguage() const;
    QString currentOverlayThemeId() const;
    QString currentOverlaySizeId() const;

    SessionState *m_sessionState = nullptr;
    RuntimeStatusSnapshot m_lastRuntimeStatus;
    QString m_latestDiagnosticNote;
    QString m_latestTranscriptText;
    QString m_liveTranslationText;
    QString m_liveTranslationSourceText;
    SubtitlePresentationSnapshot m_lastSubtitlePresentation;
    QVector<TranslationHistoryItem> m_translationHistory;
    QVector<TranslationHistoryItem> m_backendTranslationFeedHistory;
    QHash<QString, QPixmap> m_contentIconCache;
    RuntimeStatusSnapshot m_persistentContentStatus;
    bool m_hasPersistentContentStatus = false;
    QTimer *m_persistentContentClearTimer = nullptr;
    QTimer *m_questHelpOcrTimeoutTimer = nullptr;
    QTimer *m_questSnapshotRefreshTimer = nullptr;
    QTimer *m_questHelpAutoRegenerateTimer = nullptr;
    QuestHelpFlowState m_questHelpFlowState = QuestHelpFlowState::Idle;
    QString m_questHelpFlowRequestId;
    QString m_lastCancelledQuestHelpRequestId;
    QString m_pendingQuestHelpOcrRequestId;
    QStringList m_cancelledQuestHelpOcrRequestIds;
    bool m_pendingQuestHelpOcrDispatched = false;
    bool m_pendingQuestHelpOcrTimedOut = false;
    qint64 m_pendingQuestHelpOcrDispatchedAtMs = 0;
    QString m_pendingQuestHelpGameId;
    QString m_pendingQuestHelpGameTitle;
    QStringList m_pendingQuestHelpContextLines;
    QString m_backgroundQuestSnapshotRequestId;
    QString m_backgroundQuestSnapshotGameId;
    QString m_backgroundQuestSnapshotGameTitle;
    QStringList m_backgroundQuestSnapshotContextLines;
    QuestAssistController *m_questAssistController = nullptr;
    QTimer *m_questAssistOcrTimeoutTimer = nullptr;
    QString m_pendingQuestAssistOcrRequestId;
    QString m_pendingQuestAssistGameId;
    QString m_pendingQuestAssistGameTitle;
    QStringList m_pendingQuestAssistContextLines;
    qint64 m_lastQuestAssistToggleAtMs = 0;
    QuestAssistCardState m_questAssistCardState;
    QuestAssistOverlayWindow *m_questAssistOverlay = nullptr;
    QString m_lastQuestAssistOverlayTargetGameId;
    quintptr m_lastQuestAssistOverlayTargetWindowHandle = 0;
    QRect m_lastQuestAssistOverlayTargetWindowRect;
    QShortcut *m_questAssistShortcut = nullptr;
    bool m_questAssistGlobalHotkeyRegistered = false;
    bool m_isDestroying = false;
    QHash<QString, QuestContextSnapshot> m_questSnapshotsByGame;
    QString m_pendingAutoQuestGameId;
    QString m_pendingAutoQuestSignature;
    QHash<QString, QString> m_lastAutoGeneratedQuestSignatureByGame;
    QHash<QString, QString> m_lastConfirmedQuestSignatureByGame;
    QHash<QString, QString> m_lastMonitorVisualFingerprintByGame;
    QHash<QString, QString> m_pendingMonitorCandidateSignatureByGame;
    QHash<QString, int> m_pendingMonitorCandidateCountByGame;
    QHash<QString, QuestHelpResult> m_embeddedQuestResultsByKey;
    LayoutMode m_layoutMode = LayoutMode::Full;
    bool m_responsiveLayoutInitialized = false;
    bool m_lastBrandWordmarkVisible = true;
    bool m_startInteractionPending = false;
    bool m_workspaceInteractionPerformanceMode = false;
    bool m_refreshUiStateQueued = false;
    bool m_hasPendingAudioActivityUiUpdate = false;
    AudioActivitySnapshot m_pendingAudioActivityUiUpdate;
    QTimer *m_audioActivityUiTimer = nullptr;
    QTimer *m_windowInteractionSettleTimer = nullptr;

    QWidget *m_windowRoot = nullptr;
    QScrollArea *m_windowScrollArea = nullptr;
    QFrame *m_contextBar = nullptr;
    QLabel *m_embeddedQuestTitleCaptionLabel = nullptr;
    QLabel *m_embeddedQuestTitleValueLabel = nullptr;
    QFrame *m_liveCard = nullptr;
    QFrame *m_historyCard = nullptr;
    QFrame *m_controlCard = nullptr;
    QFrame *m_heroSupportShelf = nullptr;
    QFrame *m_heroStageFrame = nullptr;
    QFrame *m_identityActionShelf = nullptr;
    QFrame *m_identityDisplayFrame = nullptr;
    QFrame *m_embeddedQuestCard = nullptr;
    QFrame *m_contentIconFrame = nullptr;
    QFrame *m_nyraPanel = nullptr;
    QFrame *m_engineStatusCard = nullptr;
    QFrame *m_nyraMoodCard = nullptr;
    QWidget *m_centerColumnWidget = nullptr;
    LiveGameSubtitleStage *m_subtitleStage = nullptr;
    QStackedWidget *m_liveContentStack = nullptr;
    QWidget *m_liveTranslationPage = nullptr;
    UiGuideView *m_uiGuideView = nullptr;
    GamePacksView *m_gamePacksView = nullptr;
    CharacterLabView *m_characterLabView = nullptr;
    livegame::ui::ModernWindowChrome *m_modernChrome = nullptr;
    LiveGameSlideOverSheet *m_questSheet = nullptr;
    LiveGameSlideOverSheet *m_aboutSheet = nullptr;
    QSplitter *m_workbenchSplitter = nullptr;
    QVBoxLayout *m_chromeRootLayout = nullptr;
    QVBoxLayout *m_windowRootLayout = nullptr;
    QBoxLayout *m_contextBarLayout = nullptr;
    QBoxLayout *m_bodyLayout = nullptr;
    QBoxLayout *m_supportShelfLayout = nullptr;
    QVBoxLayout *m_identityColumnLayout = nullptr;
    QBoxLayout *m_liveCardLayout = nullptr;
    QVBoxLayout *m_identityCardLayout = nullptr;
    QBoxLayout *m_heroStageLayout = nullptr;
    QVBoxLayout *m_identityDisplayLayout = nullptr;
    QBoxLayout *m_identityActionButtonsLayout = nullptr;
    QLabel *m_contextTypeBadge = nullptr;
    QLabel *m_contextStateBadge = nullptr;
    QLabel *m_contentTitleLabel = nullptr;
    QLabel *m_contentSubtitleLabel = nullptr;
    QLabel *m_contentIconLabel = nullptr;
    QLabel *m_heroStateBadge = nullptr;
    QLabel *m_currentTranslationLabel = nullptr;
    QLabel *m_currentSourceLabel = nullptr;
    QWidget *m_historyViewport = nullptr;
    QBoxLayout *m_historyListLayout = nullptr;
    QLabel *m_historyHintLabel = nullptr;
    QLabel *m_controlTitleLabel = nullptr;
    QLabel *m_controlDetailLabel = nullptr;
    QLabel *m_mascotCaptionLabel = nullptr;
    QLabel *m_identityGameTitleLabel = nullptr;
    QLabel *m_identityGameSubtitleLabel = nullptr;
    QLabel *m_embeddedQuestStatusLabel = nullptr;
    QLabel *m_embeddedQuestObjectiveCaptionLabel = nullptr;
    QLabel *m_embeddedQuestObjectiveValueLabel = nullptr;
    QLabel *m_embeddedQuestExplanationCaptionLabel = nullptr;
    QLabel *m_embeddedQuestExplanationValueLabel = nullptr;
    QLabel *m_brandWordmarkLabel = nullptr;
    QLabel *m_brandCaptionLabel = nullptr;
    QLabel *m_engineStatusLabel = nullptr;
    QLabel *m_nyraTitleLabel = nullptr;
    QLabel *m_nyraSubtitleLabel = nullptr;
    QLabel *m_nyraMoodLabel = nullptr;
    QLabel *m_nyraMoodTagsLabel = nullptr;
    QLabel *m_nyraQuoteLabel = nullptr;
    QLabel *m_controlModeChipLabel = nullptr;
    QLabel *m_topListeningStatusLabel = nullptr;
    QLabel *m_audioStatusLabel = nullptr;
    QLabel *m_sttStatusLabel = nullptr;
    QLabel *m_aiStatusLabel = nullptr;
    QLabel *m_overlayStatusLabel = nullptr;
    QLabel *m_gameContextLineLabel = nullptr;
    QLabel *m_gameLiveTimerLabel = nullptr;
    QLabel *m_bottomLatencyLabel = nullptr;
    QLabel *m_bottomQualityLabel = nullptr;
    QLabel *m_bottomEngineLabel = nullptr;
    QLabel *m_bottomSecondaryAiLabel = nullptr;
    QLabel *m_bottomPrivacyLabel = nullptr;
    QPushButton *m_storyBriefButton = nullptr;
    QPushButton *m_questHelpButton = nullptr;
    QPushButton *m_liveSectionButton = nullptr;
    QPushButton *m_uiGuideButton = nullptr;
    QPushButton *m_gamePacksButton = nullptr;
    QPushButton *m_characterLabButton = nullptr;
    QPushButton *m_toolsButton = nullptr;
    QMenu *m_toolsMenu = nullptr;
    QAction *m_uiGuideAction = nullptr;
    QAction *m_gamePacksAction = nullptr;
    QAction *m_characterLabAction = nullptr;
    QAction *m_questHelpAction = nullptr;
    QAction *m_storyBriefAction = nullptr;
    QFrame *m_audioModeSelectorFrame = nullptr;
    QPushButton *m_gameModeButton = nullptr;
    QPushButton *m_generalModeButton = nullptr;
    QPushButton *m_primaryControlButton = nullptr;
    QPushButton *m_historyButton = nullptr;
    QPushButton *m_languageControlButton = nullptr;
    QPushButton *m_subtitleControlButton = nullptr;
    QPushButton *m_volumeControlButton = nullptr;
    QPushButton *m_overlayControlButton = nullptr;
    QPushButton *m_minimizeButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    QPushButton *m_accountButton = nullptr;
    QPushButton *m_settingsButton = nullptr;
    MascotArtWidget *m_mascotArtWidget = nullptr;
    LiveGameAudioMeterWidget *m_audioMeterWidget = nullptr;
    QFrame *m_identityCard = nullptr;
    QDialog *m_settingsDialog = nullptr;
    GameStoryBriefService *m_storyBriefService = nullptr;
    GameStoryBriefDialog *m_storyBriefDialog = nullptr;
    AccountDialog *m_accountDialog = nullptr;
    LoginDialog *m_loginDialog = nullptr;
    SubscriptionDialog *m_subscriptionDialog = nullptr;
    BackendAuthClient *m_authClient = nullptr;
    QuestOcrService *m_questOcrService = nullptr;
    QuestHelpService *m_questHelpService = nullptr;
    NyraController *m_nyraController = nullptr;
    NyraPresenceWidget *m_nyraPresenceWidget = nullptr;
    QuestHelpDialog *m_questHelpDialog = nullptr;
    QComboBox *m_overlayThemeCombo = nullptr;
    QComboBox *m_overlaySizeCombo = nullptr;
    QCheckBox *m_visualTextCheckBox = nullptr;
    QCheckBox *m_overlayWidgetsBetaCheckBox = nullptr;
    QCheckBox *m_overlayWidgetsBetaSubtitleCheckBox = nullptr;
    QCheckBox *m_overlayWidgetsBetaFeedMiniCheckBox = nullptr;
    QCheckBox *m_overlayWidgetsBetaQuestAssistCheckBox = nullptr;
    OverlayThemePreviewWidget *m_settingsPreviewWidget = nullptr;
    ChameleonModeController *m_chameleonModeController = nullptr;
    QString m_appliedChameleonPackId;
    QString m_authenticatedEmail;
    QString m_authenticatedIdToken;
    QString m_embeddedQuestGameId;
    QString m_embeddedQuestRequestId;
    QString m_embeddedQuestSignature;
    QString m_embeddedQuestStableSignature;
    QuestHelpResult m_embeddedQuestDisplayedResult;
    QString m_activeQuestSheetRequestId;
    QuestHelpResult m_activeQuestSheetDisplayedResult;
    QString m_activeStoryBriefRequestId;
    QString m_activeStoryBriefGameId;
    QString m_activeStoryBriefGameTitle;
    WorkspaceSection m_activeWorkspaceSection = WorkspaceSection::Live;
    bool m_authenticated = false;
    bool m_sessionRestorePending = false;
    AppSettings m_appliedSettings;
};
