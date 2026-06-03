#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRecursiveMutex>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <memory>

#include "core/config_manager.h"
#include "core/complete_utterance_authority.h"
#include "core/continuous_speech_source_assembler.h"
#include "core/dialogue_display_commit_gate.h"
#include "core/dialogue_attribution_engine.h"
#include "core/live_translation_policy.h"
#include "core/non_replaying_typewriter_composer.h"
#include "core/progressive_translation_scheduler.h"
#include "core/progressive_utterance_accumulator.h"
#include "core/progressive_preview_controller.h"
#include "core/product_preferences.h"
#include "core/session_state.h"
#include "core/types.h"
#include "context/game_context_orchestrator.h"
#include "context/session_intelligence_state.h"
#include "feed/translation_correction_capture.h"
#include "feed/translation_correction_history_model.h"
#include "feed/translation_correction_history_store.h"
#include "feed/translation_correction_model.h"
#include "feed/translation_correction_store.h"
#include "feed/game_memory_runtime_pipeline_provider.h"
#include "feed/translation_feed_model.h"
#include "feed/translation_feed_read_model.h"
#include "feed/translation_feed_store.h"
#include "streaming/StreamingTypes.hpp"
#include "translation/arabic_name_renderer.h"
#include "translation/arabic_quality_gate.h"
#include "translation/gaming_context_engine.h"
#include "translation/proper_noun_engine.h"
#include "translation/translation_context_builder.h"
#include "ui/overlay_host/overlay_host_runtime_diagnostics.h"
#include "ui/overlay_host/overlay_shadow_diagnostics_control.h"
#include "ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h"
#include "ui/quest_assist_card_state.h"
#include "visual/visual_change_detector.h"
#include "visual/visual_region_detector.h"
#include "visual/visual_text_extractor.h"

class SpeechSegmenter;
class SpeechToTextEngine;
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
class RealtimeTranscriptionClient;
#endif
class OpenAiArabicRefiner;
class OpenAiTranslator;
class OverlayHost;
class OverlaySubtitleShadowObserver;
class OverlaySubtitleWidgetShell;
class OverlayWindow;
class ProductionSubtitleWidget;
class ProductionSubtitleWidgetPublisher;
class QuestAssistWidget;
class QTimer;
class SubtitlePublisherMigrationController;
class TranslationFeedMiniWidget;
class WasapiLoopbackCapture;
class LiveStreamingEngine;
class OpenAiVisionTextExtractor;
class VisualCaptureService;

class AppController final : public QObject
{
    Q_OBJECT

public:
    AppController(ConfigManager *configManager, SessionState *sessionState, OverlayWindow *overlayWindow, QObject *parent = nullptr);
    ~AppController() override;

    void logLivePipelineDiagnostics(const QString &stage = QString()) const;
    TranslationFeedReadbackResult translationFeedSnapshotForReadback(const QString &consumer = QString(),
                                                                     int limit = 0) const;
    TranslationCorrectionCaptureResult captureTranslationCorrectionForFeedEntry(
        const TranslationCorrectionCaptureRequest &request);
#ifdef LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK
    bool phase1cR2PresentDeterministicLineForProbe(const QString &logicalRequestId,
                                                   const QString &text,
                                                   qint64 sequence,
                                                   int sourceRevision,
                                                   const QString &sourcePreviewText,
                                                   const QString &subtitleUnitId,
                                                   const QString &speechEpochId,
                                                   qint64 sourceSequenceId,
                                                   const QString &progressiveUtteranceId,
                                                   qint64 progressiveRevision,
                                                   const QString &progressivePatchKind,
                                                   int stablePrefixLength,
                                                   int mutableTailStart,
                                                   const QString &appendSuffix,
                                                   const QString &replacementTail,
                                                   bool progressiveFinal);
#endif
#ifdef LIVEGAME_ENABLE_PHASE4P_PROBE_HOOK
    void phase4pSetRuntimeMemoryPathForProbe(const QString &path);
    void phase4pMaybeAttachGameMemoryPromptContextForProbe(TranslationRequestBuildInput *requestInput,
                                                           const GameContextSnapshot &gameContext,
                                                           const AppSettings &settings) const;
    static void phase4yMaybeAttachGameMemoryPromptContextForProbe(TranslationRequestBuildInput *requestInput,
                                                                  const GameContextSnapshot &gameContext,
                                                                  const AppSettings &settings,
                                                                  const QString &storePath);
#endif

public slots:
    void start();
    void stop();
    void applySettings(const AppSettings &settings);
    void beginDiagnosticSession();
    void requestOverlayShadowDiagnosticsInternalToggle(bool requested);
    void updateOverlayQuestAssistStateForBeta(const QuestAssistCardState &state);
    OverlayHostRuntimeDiagnostics overlayHostRuntimeDiagnostics() const;

signals:
    void segmenterSettingsChanged(const AppSettings &settings);
    void gameModeOnsetBackfillChanged(bool enabled);
    void segmenterResetRequested();
    void speechApiKeyChanged(const QString &apiKey);
    void translatorApiKeyChanged(const QString &apiKey);
    void refinementApiKeyChanged(const QString &apiKey);
    void transcriptionRequested(const SttRequest &request);
    void translationRequested(const TranslationRequest &request);
    void arabicRefinementRequested(const ArabicRefinementRequest &request);

private slots:
    void onAudioStatusChanged(ServiceState state, const QString &detail);
    void onAudioError(const QString &message);
    void onAudioActivityChanged(const AudioActivitySnapshot &activity);
    void onAudioDeviceChanged(const QString &deviceName);
    void onSpeechSegmentReady(const SpeechSegment &segment);
    void onSttStateChanged(ServiceState state, const QString &detail);
    void onTranslationStateChanged(ServiceState state, const QString &detail);
    void onTranscriptionReady(const SttResult &result);
    void onTranslationReady(const TranslationResult &result);
    void onArabicRefinementReady(const ArabicRefinementResult &result);
    void onSttRequestDropped(const QueueDropEvent &event);
    void onTranslationRequestDropped(const QueueDropEvent &event);
    void onArabicRefinementRequestDropped(const QueueDropEvent &event);
    void onVisualFrameReady(const VisualFrame &frame);
    void onVisualTextExtracted(const VisualTextExtractionResult &result);
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    void onRealtimeTranscriptionReady(const SttResult &result);
    void onRealtimeSessionFailed(const QString &reason);
#endif
    void onOverlayVisibilityChanged(bool visible);
    void onOverlayDisplayedTextChanged(const QString &text);
    void onOverlayProgressiveDisplayedTextChanged(const QString &text, const QString &utteranceId, qint64 revision);
    void onOverlayQueuePressure(const QString &detail);
    void onActiveContextChanged(const GameContextSnapshot &snapshot);

private:
    struct PendingArabicRefinement
    {
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        bool dialogueMetadataValidated = false;
        PreparedTranslationContext context;
        QString sourceTranscript;
        QString fallbackText;
        QStringList safeguardedTerms;
        QStringList qualityGateProtectedTerms;
        QStringList qualityGatePreservedTerms;
        ArabicQualityAssessment originalAssessment;
        bool polishRequest = false;
        bool basePresented = false;
        bool requiredSafeguardRepair = false;
        bool semanticRepairRequest = false;
        QString semanticDriftHint;
        QString subtitleUnitId;
        int sourceRevision = 0;
        qint64 sequence = 0;
    };

    struct SemanticDriftAssessment
    {
        bool hardDrift = false;
        QStringList sourceAnchors;
        QStringList missingAnchors;
        QStringList substitutedAnchors;
        QString reason;
    };

    struct PendingTranslationDelivery
    {
        PreparedTranslationContext context;
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        bool dialogueMetadataValidated = false;
        int sourceRevision = 0;
        qint64 sequence = 0;
        bool earlyPreview = false;
        QString subtitleUnitId;
        QString sourceGateLogicalUnitId;
        QString revisionId;
        QString revisionKind;
        QString sourceMaturity;
        QString supersedesRevisionId;
        QString speechEpochId;
        qint64 sourceSequenceId = 0;
        QString commitKind;
        bool isBounded = false;
        QString sourceTextHash;
        qint64 parentSourceSequenceId = 0;
        qint64 replacesSourceSequenceId = 0;
        bool sourceArtifactRisk = false;
        QStringList sourceArtifactFlags;
        QString presentationChainId;
        QString generalSourceCacheKey;
        bool generalModeSourceUnit = false;
        bool progressiveRuntime = false;
        QString progressiveUtteranceId;
        qint64 progressiveRevision = 0;
        QString progressivePatchKind;
        int stablePrefixLength = 0;
        int mutableTailStart = 0;
        QString appendSuffix;
        QString replacementTail;
        bool progressiveFinal = false;
    };

    struct ProgressiveRuntimeSourcePayload
    {
        SttResult sourceResult;
        GameContextSnapshot gameContext;
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        bool dialogueMetadataValidated = false;
        qint64 sequence = 0;
        qint64 observedAtMs = 0;
        LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
    };

    struct ProgressiveDisplayState
    {
        QString displayedText;
        int stablePrefixLength = 0;
        int mutableTailStart = 0;
        qint64 lastDisplayedRevision = 0;
        bool finalized = false;
    };

    struct LogicalSubtitleChainState
    {
        qint64 sequence = 0;
        int newestObservedSourceRevision = 0;
        int latestRequestedSourceRevision = 0;
        int provisionalQueuedSourceRevision = 0;
        int provisionalPresentedSourceRevision = 0;
        int lastPresentedSourceRevision = 0;
        QString provisionalQueuedRequestId;
        QString provisionalQueuedSourceText;
        QString latestRequestedSourceText;
        QString subtitleUnitId;
        QString provisionalRevisionId;
        QString lastPresentedRevisionId;
        QString lastPresentedSourceText;
        QString lastPresentedDisplayText;
        QString lastPresentedDisplayHash;
        qint64 lastPresentedSourceSequenceId = 0;
        qint64 lastPresentedDisplaySequence = 0;
        bool lastPresentedWasFinal = false;
        bool finalPresented = false;
    };

    struct SessionTranslationCacheEntry
    {
        QString text;
        QString outputHash;
        qint64 storedAtMs = 0;
    };

    struct GeneralSourceRequestCacheEntry
    {
        QString requestId;
        QString unitId;
        QString sourceHash;
        QString translatedText;
        qint64 updatedAtMs = 0;
        qint64 sourceSequenceId = 0;
        int sourceRevision = 0;
        bool preview = false;
        bool inFlight = false;
        bool finalPresented = false;
    };

    struct DuplicateSuppressionRecord
    {
        QDateTime observedAt;
        QString speechEpochId;
        qint64 sourceSequenceId = 0;
        int sourceRevision = 0;
        bool finalPresentation = false;
    };

    struct LiveSpeechPreviewState
    {
        QString speechEpochId;
        qint64 activeStartedAtMs = 0;
        qint64 lastSttAtMs = 0;
        qint64 lastPreviewRequestAtMs = 0;
        qint64 lastOverlayPushAtMs = 0;
        qint64 lastControllerOverlayPushAtMs = 0;
        qint64 lastTranslationResultAtMs = 0;
        qint64 lastCadenceFallbackRequestAtMs = 0;
        qint64 lastCadenceCheckLogAtMs = 0;
        QString lastPreviewRejectedReason;
        QString lastStaleDropReason;
        QString activeGeneralSubtitleUnitId;
        QString activeGeneralLogicalRequestId;
        QString lastAcceptedSourceText;
        QString lastAcceptedSourceHash;
        QString lastPreviewSourceText;
        QString lastPreviewSourceHash;
        QString lastTranslatedSourceText;
        QString lastTranslatedSourceHash;
        QString latestRollingSourceText;
        QString latestRollingLogicalRequestId;
        QString latestRollingTurnId;
        QString latestRollingSegmentLineageId;
        QString latestRollingSpeakerId;
        int latestRollingSpeakerSlot = 0;
        bool latestRollingDialogueMetadataValidated = false;
        SttResult latestRollingResult;
        GameContextSnapshot latestRollingGameContext;
        qint64 latestRollingSequence = 0;
        qint64 latestRollingReceivedAtMs = 0;
        qint64 latestRollingSourceSequenceId = 0;
        QString inFlightPreviewRequestId;
        QString pendingPreviewRequestId;
        qint64 latestPreviewSourceSequenceId = 0;
        qint64 latestFinalSourceSequenceId = 0;
        qint64 latestOverlayPreviewSequenceId = 0;
        qint64 latestOverlayFinalSequenceId = 0;
        bool active = false;
    };

    struct RollingSttOrderState
    {
        QString speechEpochId;
        qint64 newestAcceptedRollingSequence = 0;
        int newestAcceptedRollingRevision = 0;
        qint64 newestFinalSequence = 0;
        int newestFinalRevision = 0;
    };

    void initializeWorkers();
    void shutdownWorkers();
    void applyLoadedSettings(const AppSettings &settings, bool persist);
    TranslationIntelligenceSnapshot buildTranslationIntelligenceSnapshot(const GameContextSnapshot &gameContext,
                                                                        const QString &logicalRequestId,
                                                                        qint64 requestCreatedAtMs) const;
    void enqueueTranslationDelivery(const QString &requestId,
                                    const QString &logicalRequestId,
                                    const QString &turnId,
                                    const QString &segmentLineageId,
                                    const QString &speakerId,
                                    int speakerSlot,
                                    bool dialogueMetadataValidated,
                                    const PreparedTranslationContext &context,
                                    const GameContextSnapshot &gameContext,
                                    const SttResult &sourceResult,
                                    int sourceRevision,
                                    qint64 sequence,
                                    bool earlyPreview,
                                    const QString &progressiveUtteranceId = QString(),
                                    qint64 progressiveRevision = 0,
                                    bool progressiveFinal = false);
    bool shouldAttemptEarlySubtitlePreview(const QString &sourceText) const;
    bool presentTranslationLine(const QString &logicalRequestId,
                                const QString &turnId,
                                const QString &segmentLineageId,
                                const QString &speakerId,
                                int speakerSlot,
                                bool dialogueMetadataValidated,
                                const QString &text,
                                qint64 sequence,
                                int sourceRevision,
                                bool finalPresentation,
                                const QString &statusDetail,
                                const QString &sourcePreviewText = QString(),
                                bool preApprovedProvisional = false,
                                const QString &subtitleUnitId = QString(),
                                const QString &revisionId = QString(),
                                const QString &revisionKind = QString(),
                                const QString &sourceMaturity = QString(),
                                const QString &supersedesRevisionId = QString(),
                                const QString &speechEpochId = QString(),
                                qint64 sourceSequenceId = 0,
                                const QString &commitKind = QString(),
                                bool isBounded = false,
                                const QString &resultType = QString(),
                                const QString &progressiveUtteranceId = QString(),
                                qint64 progressiveRevision = 0,
                                const QString &progressivePatchKind = QString(),
                                int stablePrefixLength = 0,
                                int mutableTailStart = 0,
                                const QString &appendSuffix = QString(),
                                const QString &replacementTail = QString(),
                                bool progressiveFinal = false,
                                SubtitleSource source = SubtitleSource::Audio,
                                VisualTextType visualTextType = VisualTextType::Unknown,
                                const QString &visualRegionId = QString(),
                                int visualRevision = 0,
                                const QString &visualSourceTextHash = QString(),
                                const QDateTime &visualCaptureTimestamp = QDateTime());
    bool shouldConsiderArabicRefinement() const;
    bool shouldRouteForDialoguePolish(const ArabicQualityAssessment &assessment) const;
    bool shouldRequestRefinementForAssessment(const ArabicQualityAssessment &assessment) const;
    SemanticDriftAssessment assessSemanticDrift(const QString &sourceText,
                                                const QString &candidateText,
                                                const PreparedTranslationContext &context) const;
    QString semanticDriftHint(const SemanticDriftAssessment &assessment) const;
    QString buildSttBiasPrompt(const GameContextSnapshot &gameContext) const;
    QString sttLanguageHint() const;
    bool isRefinementOutputUsable(const QString &text, const PendingArabicRefinement &pending) const;
    QString renderArabicDisplayText(const QString &text, const PreparedTranslationContext &context) const;
    QString renderDialogueDisplayText(const QString &text,
                                      const QString &turnId,
                                      const QString &segmentLineageId,
                                      const QString &speakerId,
                                      int speakerSlot,
                                      bool dialogueMetadataValidated,
                                      const QString &sourceTranscript,
                                      const QString &finality);
    bool containsSafeguardedTermVariant(const QString &text,
                                        const QString &term,
                                        const PreparedTranslationContext &context) const;
    QStringList relevantSafeguardedTerms(const PreparedTranslationContext &context) const;
    QStringList missingSafeguardedTerms(const PreparedTranslationContext &context,
                                        const QStringList &safeguardedTerms,
                                        const QString &candidateText) const;
    bool containsOverlayArtifact(const QString &text) const;
    bool isTranslationOutputUsable(const QString &text,
                                   const PreparedTranslationContext &context,
                                   const ArabicQualityAssessment *qualityAssessment = nullptr,
                                   QStringList *missingSafeguardedTerms = nullptr,
                                   QString *failureReason = nullptr) const;
    bool canPresentRejectedFinalImmediately(const QString &text,
                                            const PreparedTranslationContext &context,
                                            const ArabicQualityAssessment *qualityAssessment = nullptr) const;
    void clearQueuedPreviewState(const QString &logicalRequestId,
                                 const QString &requestId = QString(),
                                 int sourceRevision = 0);
    void queueArabicRefinement(const QString &requestId,
                               const QString &logicalRequestId,
                               const QString &turnId,
                               const QString &segmentLineageId,
                               const QString &speakerId,
                               int speakerSlot,
                               bool dialogueMetadataValidated,
                               const PreparedTranslationContext &context,
                               const QString &finalText,
                               const ArabicQualityAssessment &assessment,
                               const QStringList &qualityGateProtectedTerms,
                               const QStringList &qualityGatePreservedTerms,
                               qint64 sequence,
                               int sourceRevision,
                               bool polishRequest,
                               bool basePresented,
                               bool requiredSafeguardRepair,
                               const SemanticDriftAssessment &semanticDrift = SemanticDriftAssessment{});
    void dispatchArabicRefinement(const QString &requestId);
    RuntimeStatusSnapshot buildRuntimeStatusSnapshot() const;
    void refreshRuntimeStatus();
    void recordDiagnostic(DiagnosticEventKind kind,
                          DiagnosticEventSeverity severity,
                          const QString &summary);
    void logLivePipelineDiagnostics(const QString &stage,
                                    const AudioActivitySnapshot *audioActivity,
                                    const SttResult *sttResult,
                                    const TranslationResult *translationResult) const;
    void logGeneralPipelineTrace(const QString &stage,
                                 const QString &chainId,
                                 const QString &unitId,
                                 const QString &revisionId,
                                 const QString &sourceHash,
                                 qint64 sourceSequenceId,
                                 bool preview,
                                 qint64 eventAtMs = 0,
                                 const QString &reason = QString()) const;
    void applyActiveContextSnapshot(const GameContextSnapshot &snapshot);
    bool shouldSuppressImmediateDuplicate(const QString &text,
                                          const QString &scopeKey,
                                          QHash<QString, DuplicateSuppressionRecord> &cache,
                                          int suppressWindowMs,
                                          int retentionWindowMs,
                                          const QString &speechEpochId = QString(),
                                          qint64 sourceSequenceId = 0,
                                          int sourceRevision = 0,
                                          bool finalPresentation = false,
                                          qint64 *elapsedMs = nullptr) const;
    void pruneDuplicateSuppressionCache(QHash<QString, DuplicateSuppressionRecord> &cache, int retentionWindowMs) const;
    void resetSessionTracking();
    void startDeferred();
    bool isCurrentSessionGeneration(quint64 generation) const;
    void updateOverlayStatus();
    void startAudioCaptureForSelectedMode();
    void stopAudioCapture();
    void startVisualTextCaptureIfAllowed();
    void stopVisualTextCapture();
    void routeVisualTextForTranslation(const VisualTextExtractionResult &result);
    VisualRegionCrop makeVisualRegionCrop(const VisualFrame &frame, const VisualRegion &region) const;
    void emitMatureSource(const ContinuousSpeechSourceAssembler::Commit &commit,
                          const SttResult &sourceResult);
    void queuePolicyTranslationWork(const LiveTranslationWorkItem &workItem,
                                    const SttResult &sourceResult,
                                    const QString &logicalRequestId,
                                    const QString &turnId,
                                    const QString &segmentLineageId,
                                    const QString &speakerId,
                                    int speakerSlot,
                                    bool dialogueMetadataValidated,
                                    const GameContextSnapshot &gameContext,
                                    qint64 sequence);
    bool processProgressiveSourceEvent(const SttResult &sourceResult,
                                       const QString &sourceText,
                                       LiveTranslationSourceKind sourceKind,
                                       const QString &logicalRequestId,
                                       const QString &turnId,
                                       const QString &segmentLineageId,
                                       const QString &speakerId,
                                       int speakerSlot,
                                       bool dialogueMetadataValidated,
                                       const GameContextSnapshot &gameContext,
                                       qint64 sequence,
                                       qint64 observedAtMs);
    void enqueueProgressiveTranslation(const ProgressiveTranslationDecision &decision,
                                       const ProgressiveRuntimeSourcePayload &payload);
    void dispatchProgressivePayloadByRequestId(const QString &requestId);
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    void queueRealtimePolicyTranslation(const SttResult &sourceResult,
                                        const QString &sourceText,
                                        const LiveTranslationSourceDecision &decision,
                                        bool preview);
#endif
    void queuePolicyManagedTranslationRetry(const TranslationResult &failedResult,
                                            const PendingTranslationDelivery &delivery);
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    bool realtimeSttEnabled() const;
#endif
    bool acceptRollingResultByOwner(const SttResult &result, qint64 nowMs);
    void recordRollingFinalByOwner(const SttResult &result, qint64 nowMs);
    QString translationCacheKeyForRequest(const TranslationRequest &request, const QString &activeGameId = QString()) const;
    QString generalSourceRequestCacheKey(const QString &unitId, const QString &sourceHash) const;
    void pruneGeneralSourceRequestCache(qint64 nowMs);
    bool shouldSuppressGeneralDuplicateTranslation(const PendingTranslationDelivery &delivery,
                                                   const QString &requestId,
                                                   qint64 nowMs,
                                                   QString *reason = nullptr);
    void rememberGeneralSourceRequest(const PendingTranslationDelivery &delivery,
                                      const QString &requestId,
                                      qint64 nowMs);
    void clearGeneralSourceRequest(const PendingTranslationDelivery &delivery);
    void markGeneralSourceTranslationPresented(const PendingTranslationDelivery &delivery,
                                               const QString &translatedText,
                                               bool finalPresentation);
    TranslationResult cachedTranslationResultForPending(const QString &requestId,
                                                        const QString &text,
                                                        bool success = true,
                                                        const QString &error = QString()) const;
    void queueCachedTranslationResult(const QString &requestId,
                                      const QString &text,
                                      bool success = true,
                                      const QString &error = QString());
    void storeTranslationCacheResult(const QString &requestId, const QString &sourceText, const QString &translatedText);
    bool maybeQueueLivePreview(const SttResult &result,
                               const QString &logicalRequestId,
                               const QString &turnId,
                               const QString &segmentLineageId,
                               const QString &speakerId,
                               int speakerSlot,
                               bool dialogueMetadataValidated,
                               const QString &canonicalTranscript,
                               const GameContextSnapshot &gameContext,
                               qint64 sequence,
                               qint64 receivedAtMs,
                               bool cadenceFallback = false);
    QString livePreviewDeltaFor(const LiveSpeechPreviewState &state,
                                const QString &canonicalTranscript,
                                bool *deltaUsed) const;
    void runLivePreviewCadenceWatchdog();
    void initializeLatencyMarkerWatcher();
    void pollLatencyMarkerFile();
    void emitLatencyMarker(const QJsonObject &command);
    bool legacyBatchPipelineActive() const;
    bool streamingPipelineActive() const;
    void logPipelineOwnership() const;
    void logDuplicatePipelineOwner(const QString &component, const QStringList &owners) const;
    void initializeTranslationFeedPersistenceIfEnabled();
    void initializeTranslationCorrectionsIfEnabled();
    void initializeTranslationCorrectionHistoryIfEnabled();
    bool findTranslationFeedEntryForCorrection(const TranslationCorrectionCaptureRequest &request,
                                               TranslationFeedEntry *entry) const;
    void appendCorrectionHistoryForCapture(const TranslationCorrectionEntry &correction,
                                           const TranslationCorrectionEntry &previousCorrection,
                                           bool hadPreviousCorrection,
                                           const TranslationCorrectionModel::AddResult &addResult);
    void recordTranslationFeedPresentation(const SubtitlePresentationSnapshot &presentation);
    void persistTranslationFeedIfEnabled(const QString &reason);
    void publishTranslationFeedSnapshotIfEnabled(const QString &reason);
    void maybeAttachGameMemoryPromptContext(TranslationRequestBuildInput *requestInput,
                                            const GameContextSnapshot &gameContext,
                                            const AppSettings &settings) const;
    void configureOverlayHostRuntime(const AppSettings &settings);
    void shutdownOverlayHostRuntime();
    void updateOverlayHostTargetGeometry(const GameContextSnapshot &snapshot);
    bool configureOverlayWidgetsBetaRuntime(const AppSettings &settings);
    void shutdownOverlayWidgetsBetaRuntime(const QString &reason);
    bool routeStreamingOverlayLine(const StreamingOverlayLine &line);
    void configureSubtitlePublisherMigrationExperiment(const AppSettings &settings);
    void shutdownSubtitlePublisherMigrationExperiment(const QString &reason);

    ConfigManager *m_configManager = nullptr;
    SessionState *m_sessionState = nullptr;
    OverlayWindow *m_overlayWindow = nullptr;
    std::unique_ptr<OverlayHost> m_overlayHost;
    std::unique_ptr<OverlaySubtitleShadowObserver> m_overlayShadowObserver;
    std::unique_ptr<OverlaySubtitleWidgetShell> m_overlayShadowDiagnosticShell;
    std::unique_ptr<OverlaySubtitleWidgetShell> m_subtitlePublisherMigrationShell;
    std::unique_ptr<SubtitlePublisherMigrationController> m_subtitlePublisherMigrationController;
    std::unique_ptr<ProductionSubtitleWidget> m_productionSubtitleWidget;
    std::unique_ptr<ProductionSubtitleWidgetPublisher> m_productionSubtitlePublisher;
    std::unique_ptr<TranslationFeedMiniWidget> m_translationFeedMiniWidget;
    std::unique_ptr<QuestAssistWidget> m_questAssistWidget;
    bool m_overlayWidgetsBetaActive = false;
    AppSettings m_settings;
    ProductBehaviorPolicy m_productPolicy;
    ArabicNameRenderer m_arabicNameRenderer;
    ArabicQualityGate m_arabicQualityGate;
    GamingContextEngine m_contextEngine;
    GameContextOrchestrator m_gameContextOrchestrator;
    ProperNounEngine m_properNounEngine;
    SessionIntelligenceState m_sessionIntelligence;
    TranslationContextBuilder m_translationContextBuilder;
    ProgressivePreviewController m_progressivePreviewController;
    DialogueAttributionEngine m_dialogueAttributionEngine;
    ContinuousSpeechSourceAssembler m_sourceAssembler;
    CompleteUtteranceAuthority m_completeUtteranceAuthority;
    LiveTranslationPolicy m_liveTranslationPolicy;
    ProgressiveUtteranceAccumulator m_progressiveUtteranceAccumulator;
    ProgressiveTranslationScheduler m_progressiveTranslationScheduler;
    NonReplayingTypewriterComposer m_nonReplayingTypewriterComposer;
    DialogueDisplayCommitGate m_displayCommitGate;
    TranslationFeedModel m_translationFeed;
    TranslationFeedStore m_translationFeedStore;
    TranslationCorrectionModel m_translationCorrections;
    TranslationCorrectionStore m_translationCorrectionStore;
    TranslationCorrectionHistoryModel m_translationCorrectionHistory;
    TranslationCorrectionHistoryStore m_translationCorrectionHistoryStore;
    GameMemoryRuntimePipelineProvider m_gameMemoryRuntimePipelineProvider;
    OverlayShadowDiagnosticsControl m_overlayShadowDiagnosticsControl;
    OverlayShadowDiagnosticsInternalToggle m_overlayShadowDiagnosticsInternalToggle;
    VisualRegionDetector m_visualRegionDetector;
    VisualChangeDetector m_visualChangeDetector;
    QHash<QString, PendingTranslationDelivery> m_pendingTranslations;
    QHash<QString, ProgressiveRuntimeSourcePayload> m_progressivePayloadsByRequestId;
    QHash<QString, ProgressiveDisplayState> m_progressiveDisplayStates;
    QHash<QString, ProgressiveDisplayState> m_pendingOverlayProgressiveVisualStates;
    QHash<QString, PendingArabicRefinement> m_pendingArabicRefinements;
    QHash<QString, LogicalSubtitleChainState> m_logicalSubtitleChains;
    QHash<QString, RollingSttOrderState> m_rollingSttOrder;
    QHash<QString, LiveSpeechPreviewState> m_liveSpeechPreviewStates;
    QHash<QString, DuplicateSuppressionRecord> m_recentTranscriptSuppressions;
    QHash<QString, DuplicateSuppressionRecord> m_recentTranslationSuppressions;
    QHash<QString, DuplicateSuppressionRecord> m_recentPresentedLineSuppressions;
    QHash<QString, SessionTranslationCacheEntry> m_sessionTranslationCache;
    QHash<QString, GeneralSourceRequestCacheEntry> m_generalSourceRequestCache;
    QHash<QString, QString> m_translationCacheKeyByRequestId;
    QHash<QString, QString> m_inFlightTranslationRequestByCacheKey;
    QHash<QString, QStringList> m_translationCacheWaitersByPrimaryRequestId;
    QHash<QString, qint64> m_lastSttPartialAtMs;
    QHash<QString, qint64> m_firstSttPartialAtMs;
    QString m_overlayDisplayedText;
    QString m_overlayDisplayedProgressiveUtteranceId;
    qint64 m_overlayDisplayedProgressiveRevision = 0;
    QHash<QString, QString> m_overlayProgressiveLastVisibleByUtterance;
    QHash<QString, qint64> m_overlayProgressiveLastRevisionByUtterance;
    QSet<QString> m_overlayProgressivePatchStartLogged;
    QSet<QString> m_overlayProgressivePatchCompletionLogged;
    QString m_currentAudioDeviceName;
    QString m_latencyMarkerInputPath;
    QString m_lastCommittedSemanticSourceText;
    mutable QRecursiveMutex m_controllerDispatchMutex;
    quint64 m_sessionGeneration = 0;
    bool m_dispatchActive = false;
    bool m_startRequested = false;
    bool m_audioOperational = false;
    bool m_overlayVisible = false;
    int m_droppedSttJobs = 0;
    int m_droppedTranslationJobs = 0;
    qint64 m_lateStaleRefinementsRejected = 0;
    qint64 m_overlayReplacementsSuppressed = 0;
    qint64 m_captureToSttLatencyTotalMs = 0;
    qint64 m_captureToSttLatencyCount = 0;
    qint64 m_commitToOverlayLatencyTotalMs = 0;
    qint64 m_commitToOverlayLatencyCount = 0;
    qint64 m_endToEndLatencyTotalMs = 0;
    qint64 m_endToEndLatencyCount = 0;
    qint64 m_translationSequenceCounter = 0;
    qint64 m_lastPresentedTranslationSequence = 0;
    mutable qint64 m_lastAudioActivityDiagnosticAtMs = 0;
    mutable QString m_lastPipelineDiagnosticSignature;
    int m_consecutiveStrongNoSpeech = 0;
    GameContextSnapshot m_lastGameContextSnapshot;
    RuntimeStatusSnapshot m_rememberedGameStatus;
    QDateTime m_lastContextChangedAt;
    QDateTime m_lastRefinementActivityAt;
    QString m_lastRefinementActivityGameId;
    bool m_lastRefinementWasPolishing = false;
    bool m_auditRefinementForced = false;
    bool m_translationFeedStoreLoaded = false;
    bool m_translationCorrectionStoreLoaded = false;
    bool m_translationCorrectionHistoryStoreLoaded = false;
    QTimer *m_latencyMarkerTimer = nullptr;
    QTimer *m_livePreviewCadenceTimer = nullptr;
    qint64 m_latencyMarkerReadOffset = 0;

    QThread m_audioThread;
    QThread m_sttThread;
    QThread m_translationThread;
    QThread m_refinementThread;
    WasapiLoopbackCapture *m_generalAudioCapture = nullptr;
    SpeechSegmenter *m_segmenter = nullptr;
    SpeechToTextEngine *m_sttEngine = nullptr;
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    RealtimeTranscriptionClient *m_realtimeSttClient = nullptr;
#endif
    LiveStreamingEngine *m_liveStreamingEngine = nullptr;
    OpenAiTranslator *m_translator = nullptr;
    OpenAiArabicRefiner *m_arabicRefiner = nullptr;
    VisualCaptureService *m_visualCaptureService = nullptr;
    OpenAiVisionTextExtractor *m_visualTextExtractor = nullptr;
};



