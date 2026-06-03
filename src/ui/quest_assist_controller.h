#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QHash>
#include <QStringList>
#include <QTimer>

#include "ui/quest_assist_card_state.h"
#include "ui/quest_assist_localizer.h"

class QuestAssistOverlayWindow;
class QuestHelpService;
class QuestOcrService;
struct QuestHelpResult;
struct QuestOcrEvidence;

class QuestAssistController final : public QObject
{
    Q_OBJECT

public:
    explicit QuestAssistController(QObject *parent = nullptr);
    ~QuestAssistController() override;

    void setTargetWindow(quintptr hwnd, const QRect &rect, const QString &gameId = QString());
    void setServices(QuestOcrService *ocrService, QuestHelpService *helpService);
    void setTargetContext(const QString &gameId,
                          const QString &gameTitle,
                          quintptr hwnd,
                          const QRect &rect,
                          const QString &targetExecutablePath,
                          const QStringList &contextLines,
                          bool liveCaptureAvailable);
    void setSubtitleOverlayActive(bool active);
    void toggleFromHotkey();
    enum class Trigger
    {
        Hotkey,
        Button
    };
    enum class RuntimeState
    {
        Hidden,
        ShowingCached,
        Capturing,
        Analyzing,
        ShowingResult,
        Error
    };
    void toggleQuestAssist(Trigger trigger);
    void requestQuestExplanation(Trigger trigger);
    void hideNow(const QString &reason = QString());
    void updateSafeMission(const QuestAssistMission &mission);
    void updateSafeSource(const QuestAssistSourceText &source);
    void clearMissionSource(const QString &reason = QString());
    void beginShutdown();
    bool isVisible() const;

    enum class ShowReason
    {
        Hotkey,
        MissionChanged
    };

signals:
    void cardStateChanged(const QuestAssistCardState &state);

private:
    void handleAutoHide();
    void handleOcrEvidence(const QuestOcrEvidence &evidence);
    void handleQuestHelpResult(const QuestHelpResult &result);
    void handleLocalizedReady(const QuestAssistLocalizedText &localized);
    void handleLocalizedFailed(const QString &fingerprint, QuestAssistLocalizeError error, const QString &message);
    void showReady(ShowReason reason);
    void showLoading(ShowReason reason);
    void showLoadingForRequest(const QString &requestId, const QString &statusText);
    void showEmpty(ShowReason reason);
    void showError(const QString &message, const QString &requestId = QString(), const QString &missionHash = QString());
    void showState(const QuestAssistCardState &state, int dwellMs, const QString &reason);
    void scheduleAutoHide(int dwellMs, const QString &reason);
    void refreshOverlayTarget();
    QuestAssistCardState cardStateForMission() const;
    QuestAssistSourceText sourceFromMission(const QuestAssistMission &mission) const;
    QString normalizedMissionHash(const QuestAssistMission &mission) const;
    bool hasFreshMission() const;
    bool inPostSuccessCooldown() const;
    bool showCachedCardForHash(const QString &cacheKey, const QString &source);
    void startSingleCapture(Trigger trigger, bool retry = false, const QString &retryReason = QString());
    QString semanticMissionTextFromEvidence(const QuestOcrEvidence &evidence) const;
    QString semanticMissionTextFromResult(const QuestHelpResult &result) const;
    QString semanticMissionHash(const QString &text) const;
    QString cacheKeyForMissionHash(const QString &missionHash) const;
    QuestAssistCardState cardStateFromResult(const QuestHelpResult &result,
                                             const QString &missionHash,
                                             const QString &cacheKey) const;
    QuestAssistCardState cachedCardForCurrentResult() const;
    void rememberCachedCard(const QString &cacheKey, const QuestAssistCardState &state);
    void loadPersistentCache();
    void savePersistentCache() const;
    QString persistentCachePath() const;

    QPointer<QuestAssistOverlayWindow> m_overlay;
    QTimer m_autoHideTimer;
    QuestAssistLocalizer m_localizer;
    QPointer<QuestOcrService> m_ocrService;
    QPointer<QuestHelpService> m_helpService;
    QHash<QString, QuestAssistCardState> m_resultCache;
    QuestAssistMission m_mission;
    QuestAssistSourceText m_sourceText;
    QuestAssistLocalizedText m_localizedText;
    QString m_lastShownMissionHash;
    QString m_lastSourceFingerprint;
    QString m_currentRenderedHash;
    QString m_currentCacheKey;
    QString m_pendingCaptureRequestId;
    QString m_pendingAnalysisRequestId;
    QString m_pendingMissionHash;
    QString m_pendingCacheKey;
    QString m_targetGameId;
    QString m_targetGameTitle;
    QString m_targetExecutablePath;
    QStringList m_targetContextLines;
    quintptr m_targetWindowHandle = 0;
    QRect m_targetWindowRect;
    qint64 m_lastSuccessAtMs = 0;
    qint64 m_lastToggleAtMs = 0;
    bool m_hasSource = false;
    bool m_hasLocalizedText = false;
    bool m_visible = false;
    bool m_liveCaptureAvailable = false;
    bool m_captureRetryUsed = false;
    bool m_subtitleOverlayActive = false;
    bool m_shuttingDown = false;
    RuntimeState m_runtimeState = RuntimeState::Hidden;
};
