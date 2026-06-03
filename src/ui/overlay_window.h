#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMargins>
#include <QObject>
#include <QQueue>
#include <QRect>
#include <QStringList>
#include <QWidget>

#include "core/config_manager.h"
#include "core/dialogue_display_commit_gate.h"
#include "streaming/StreamingTypes.hpp"
#include "ui/overlay_progressive_rebase.h"
#include "ui/overlay_theme.h"
#include "ui/subtitle_composer.h"

class QLabel;
class QEnterEvent;
class QEvent;
class QFocusEvent;
class QKeyEvent;
class QMouseEvent;
class QPropertyAnimation;
class QScreen;
class QTimer;
class QWheelEvent;

class OverlayWindow final : public QWidget, public CommittedSubtitlePublisher
{
    Q_OBJECT

public:
    explicit OverlayWindow(QWidget *parent = nullptr);

    static void beginAuthorizedCommitGatePublish();
    static void endAuthorizedCommitGatePublish();

    void publishCommittedSubtitle(const DialogueDisplayCandidate &candidate) override;

    void applySettings(const AppSettings &settings);
    void setTargetWindow(quintptr windowHandle, const QRect &windowRect);
    void showTranslation(const QString &text,
                         const QString &logicalRequestId = QString(),
                         const QString &turnId = QString(),
                         const QString &segmentLineageId = QString(),
                         const QString &speakerId = QString(),
                         int speakerSlot = 0,
                         bool dialogueMetadataValidated = false,
                         qint64 sequence = 0,
                         int sourceRevision = 0,
                         bool provisional = false,
                         bool controllerApprovedProvisional = false,
                         const QString &subtitleUnitId = QString(),
                         const QString &revisionId = QString(),
                         const QString &revisionKind = QString(),
                         const QString &sourceMaturity = QString(),
                         const QString &supersedesRevisionId = QString(),
                         const QString &speechEpochId = QString(),
                         qint64 sourceSequenceId = 0,
                         const QString &commitKind = QString());
    void replaceCurrentTranslation(const QString &text,
                                   const QString &logicalRequestId = QString(),
                                   const QString &turnId = QString(),
                                   const QString &segmentLineageId = QString(),
                                   const QString &speakerId = QString(),
                                   int speakerSlot = 0,
                                   bool dialogueMetadataValidated = false,
                                   qint64 sequence = 0,
                                   int sourceRevision = 0,
                                   bool provisional = false,
                                   bool controllerApprovedProvisional = false,
                                   const QString &subtitleUnitId = QString(),
                                   const QString &revisionId = QString(),
                                   const QString &revisionKind = QString(),
                                   const QString &sourceMaturity = QString(),
                                   const QString &supersedesRevisionId = QString(),
                                   const QString &speechEpochId = QString(),
                                   qint64 sourceSequenceId = 0,
                                   const QString &commitKind = QString());
    void updateOrCreateSubtitleUnit(const QString &subtitleUnitId,
                                    const QString &text,
                                    const QString &logicalRequestId = QString(),
                                    const QString &turnId = QString(),
                                    const QString &segmentLineageId = QString(),
                                    const QString &speakerId = QString(),
                                    int speakerSlot = 0,
                                    bool dialogueMetadataValidated = false,
                                    qint64 sequence = 0,
                                    int sourceRevision = 0,
                                    bool provisional = false,
                                    bool controllerApprovedProvisional = false,
                                    const QString &revisionId = QString(),
                                    const QString &revisionKind = QString(),
                                    const QString &sourceMaturity = QString(),
                                    const QString &supersedesRevisionId = QString(),
                                   const QString &speechEpochId = QString(),
                                   qint64 sourceSequenceId = 0,
                                   const QString &commitKind = QString(),
                                   bool controllerApprovedForDisplay = false,
                                   const QString &progressiveUtteranceId = QString(),
                                   qint64 progressiveRevision = 0,
                                   const QString &progressivePatchKind = QString(),
                                   int stablePrefixLength = 0,
                                   int mutableTailStart = 0,
                                   const QString &appendSuffix = QString(),
                                   const QString &replacementTail = QString(),
                                   bool progressiveFinal = false,
                                   ProgressivePatchScope progressivePatchScope = ProgressivePatchScope::LogicalUtterance,
                                   const QString &progressiveChainId = QString(),
                                   const QString &paragraphOwnerKey = QString(),
                                   qint64 baseRevision = -1,
                                   quint64 baseLogicalHash = 0,
                                   int stablePrefixGraphemes = -1,
                                   const QString &joiner = QString());
    void showStreamingSubtitle(const StreamingOverlayLine &line);
    void clearTranslation();

signals:
    void visibilityStateChanged(bool visible);
    void displayedTextChanged(const QString &text);
    void displayedProgressiveTextChanged(const QString &text, const QString &utteranceId, qint64 revision);
    void queuePressureEvent(const QString &detail);

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;

private:
    enum class SubtitleContinuityKind
    {
        NewUnit,
        SameUnfinishedUnit,
        SameComposedUnit
    };

    struct OverlayUnitDecision
    {
        bool sameUnit = false;
        bool identical = false;
        QString reason;
    };

    struct OverlayMessage
    {
        QString text;
        QString subtitleUnitId;
        QString revisionId;
        QString revisionKind;
        QString sourceMaturity;
        QString supersedesRevisionId;
        QString speechEpochId;
        qint64 sourceSequenceId = 0;
        QString commitKind;
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        bool dialogueMetadataValidated = false;
        QString renderedText;
        int preferredContentWidth = 0;
        int preferredLineCount = 0;
        int fragmentCount = 1;
        bool paginated = false;
        bool aggregated = false;
        bool provisional = false;
        bool controllerApprovedProvisional = false;
        bool controllerApprovedForDisplay = false;
        qint64 updatedAtMs = 0;
        qint64 uiReceivedAtMs = 0;
        qint64 layoutStartedAtMs = 0;
        qint64 layoutFinishedAtMs = 0;
        qint64 showRequestedAtMs = 0;
        qint64 layoutDurationMs = -1;
        qint64 sequence = 0;
        qint64 compositionId = 0;
        int sourceRevision = 0;
        QString progressiveUtteranceId;
        qint64 progressiveRevision = 0;
        int stablePrefixLength = 0;
        int mutableTailStart = 0;
        QString progressivePatchKind;
        QString appendSuffix;
        QString replacementTail;
        bool progressiveFinal = false;
        ProgressivePatchScope progressivePatchScope = ProgressivePatchScope::LogicalUtterance;
        QString progressiveChainId;
        QString paragraphOwnerKey;
        qint64 baseRevision = -1;
        quint64 baseLogicalHash = 0;
        int stablePrefixGraphemes = -1;
        QString joiner;
        int compositionIndex = 0;
        int compositionCount = 1;
        bool dialogueFrame = false;
        int dialogueSlotCount = 0;
    };

    struct OverlayLayout
    {
        QSize contentSize;
        QSize windowSize;
        QStringList wrappedLines;
        QMargins chromeMargins;
        int contentWidth = 0;
        int lineCount = 0;
        int maximumContentHeight = 0;
        int measuredTextWidth = 0;
        QString layoutMode;
        QString layoutModeReason;
        qreal cornerRadius = 18.0;
        bool widthExhausted = false;
        bool exceedsMaximumHeight = false;
    };

    struct ProgressiveTypingState
    {
        QString utteranceId;
        QString subtitleUnitId;
        QString currentVisibleText;
        QString targetText;
        QString patchKind;
        OverlayMessage message;
        qint64 lastRevision = 0;
        int typewriterIndex = 0;
        int stablePrefixLength = 0;
        int mutableTailStart = 0;
        int tickCount = 0;
        int lastLoggedVisibleLength = -1;
        bool active = false;
        bool finalizing = false;
        bool startLogged = false;
        bool completionLogged = false;
    };

    OverlayMessage makeMessage(const QString &text,
                               const QString &logicalRequestId,
                               const QString &turnId,
                               const QString &segmentLineageId,
                               const QString &speakerId,
                               int speakerSlot,
                               bool dialogueMetadataValidated,
                               qint64 sequence,
                               int sourceRevision,
                               bool provisional,
                               bool controllerApprovedProvisional,
                               const QString &subtitleUnitId = QString(),
                               const QString &revisionId = QString(),
                               const QString &revisionKind = QString(),
                               const QString &sourceMaturity = QString(),
                               const QString &supersedesRevisionId = QString(),
                               const QString &speechEpochId = QString(),
                               qint64 sourceSequenceId = 0,
                               const QString &commitKind = QString(),
                               bool controllerApprovedForDisplay = false,
                               const QString &progressiveUtteranceId = QString(),
                               qint64 progressiveRevision = 0,
                               const QString &progressivePatchKind = QString(),
                               int stablePrefixLength = 0,
                               int mutableTailStart = 0,
                               const QString &appendSuffix = QString(),
                               const QString &replacementTail = QString(),
                               bool progressiveFinal = false,
                               ProgressivePatchScope progressivePatchScope = ProgressivePatchScope::LogicalUtterance,
                               const QString &progressiveChainId = QString(),
                               const QString &paragraphOwnerKey = QString(),
                               qint64 baseRevision = -1,
                               quint64 baseLogicalHash = 0,
                               int stablePrefixGraphemes = -1,
                               const QString &joiner = QString()) const;
    bool hasSameSubtitleUnit(const OverlayMessage &left, const OverlayMessage &right) const;
    OverlayUnitDecision classifyOverlayUnitUpdate(const OverlayMessage &current,
                                                  const OverlayMessage &candidate) const;
    QString ensureOverlayUnitId(OverlayMessage *message);
    void preserveOverlayUnitId(OverlayMessage *message, const OverlayMessage &matched) const;
    void logOverlayUnitEvent(const QString &event,
                             const QString &unitId,
                             int oldTextLength,
                             int newTextLength,
                             const QString &reason,
                             const QString &action,
                             const OverlayMessage &message,
                             qint64 oldSourceSequenceId = 0) const;
    void copyRevisionMetadata(OverlayMessage *target, const OverlayMessage &source) const;
    int minimumReadableDwellMs(const OverlayMessage &message, int lineCount) const;
    int dwellDurationMs(const OverlayMessage &message, int lineCount) const;
    int maximumVisibilityDurationMs(const OverlayMessage &message, int lineCount) const;
    int provisionalVisibilityDurationMs(const OverlayMessage &message, int lineCount) const;
    int currentLineElapsedMs() const;
    int aggregationHoldMs(const OverlayMessage &message) const;
    bool shouldHoldForAggregation(const OverlayMessage &message) const;
    SubtitleContinuityKind classifySubtitleContinuity(const OverlayMessage &current,
                                                     const OverlayMessage &candidate) const;
    bool isSentenceCompleteSubtitleText(const QString &text) const;
    bool shouldMergeMessages(const OverlayMessage &leading,
                             const OverlayMessage &trailing,
                             qint64 gapMs) const;
    OverlayMessage mergeMessages(const OverlayMessage &leading, const OverlayMessage &trailing) const;
    bool isSamePresentationChain(const OverlayMessage &left, const OverlayMessage &right) const;
    bool shouldResetDialogueFrameForMessage(const OverlayMessage &message) const;
    bool isCumulativeSameLineGrowth(const OverlayMessage &current, const OverlayMessage &candidate) const;
    bool shouldComposeIntoSubtitleUnits(const OverlayMessage &message) const;
    bool shouldSplitMeasuredLayout(const OverlayLayout &layout) const;
    void logIllegalOverlayBypass(const QString &method,
                                 const QString &logicalRequestId,
                                 const QString &subtitleUnitId) const;
    OverlayLayout measureCompositionLayout(const OverlayMessage &message, const QRect &availableGeometry) const;
    QList<OverlayMessage> composeSubtitleUnits(const OverlayMessage &message);
    QList<OverlayMessage> preparePresentationMessages(const OverlayMessage &message);
    int findSubtitleSplitIndex(const QString &text, const QRect &availableGeometry, int preferredContentWidth) const;
    bool appendPendingMessage(const OverlayMessage &message, const QString &context);
    bool appendPendingMessages(const QList<OverlayMessage> &messages, const QString &context);
    bool prependPendingMessage(const OverlayMessage &message, const QString &context);
    bool prependPendingMessages(const QList<OverlayMessage> &messages, const QString &context);
    bool hasQueuedBacklog() const;
    int totalQueuedBacklogCount() const;
    QList<OverlayMessage> queuedBacklogMessages() const;
    int queuedBacklogGroupSizeAt(const QList<OverlayMessage> &messages, int index) const;
    bool belongsToSameQueuedGroup(const OverlayMessage &left, const OverlayMessage &right) const;
    int removeQueuedBacklogGroup(QList<OverlayMessage> &messages, bool fromFront) const;
    int messageFreshnessLifetimeMs(const OverlayMessage &message, int queuedCount) const;
    bool isQueuedMessageStale(const OverlayMessage &message, qint64 nowMs, int queuedCount) const;
    void trimQueuedBacklogForFreshness(QList<OverlayMessage> &messages,
                                       bool prepend,
                                       int *staleDroppedCount,
                                       int *overflowDroppedCount) const;
    bool pruneQueuedBacklogForFreshness(const QString &context, bool prepend, bool emitPressure);
    void rebuildQueuedBacklog(const QList<OverlayMessage> &messages);
    void drainSpilloverIntoPendingQueue();
    OverlayMessage &queuedBacklogTail();
    const OverlayMessage &queuedBacklogTail() const;
    void removeQueuedBacklogTail();
    int queuedCompositionMessageCount(qint64 compositionId) const;
    int preferredContentWidthForComposition(qint64 compositionId) const;
    bool queuePendingMessages(const QList<OverlayMessage> &messages, const QString &context, bool prepend);
    void displayPreparedMessageNow(const OverlayMessage &message, bool resetOpacity, const QString &overflowContext);
    void replaceActiveCompositionChain(const OverlayMessage &message);
    void replaceQueuedCompositionChain(const OverlayMessage &message, qint64 compositionId);
    void removeQueuedCompositionMessages(qint64 compositionId);
    void removeQueuedPresentationChainMessages(const OverlayMessage &message, bool provisionalOnly);
    void enqueueMessage(const OverlayMessage &message);
    void startAssemblingMessage(const OverlayMessage &message);
    void scheduleAssemblyFlush();
    void flushAssemblingMessage();
    bool tryAbsorbIntoAssemblingMessage(const OverlayMessage &message);
    bool tryMergeIntoQueuedMessage(const OverlayMessage &message);
    bool tryDisplayCurrentMessageAsCumulativeGrowth(const OverlayMessage &message, const QString &overflowContext);
    bool isDialogueTurnMessage(const OverlayMessage &message) const;
    int repairedSpeakerSlotForDialogueMessage(const OverlayMessage &message) const;
    OverlayMessage normalizeDialogueMessageForComposition(const OverlayMessage &message, const QString &mode) const;
    void presentDialogueMessageWithoutLegacyAggregation(const OverlayMessage &message, const QString &mode);
    bool tryPresentComposedDialogueMessage(const OverlayMessage &message, const QString &mode);
    SubtitleComposerInput composerInputForMessage(const OverlayMessage &message) const;
    OverlayMessage messageForComposedUnit(const OverlayMessage &source,
                                          const ComposedSubtitleUnit &unit,
                                          bool preserveCurrentWidth) const;
    QString richTextForMessage(const OverlayMessage &message) const;
    bool isProgressiveOverlayPatch(const OverlayMessage &message) const;
    bool handleProgressiveOverlayPatch(OverlayMessage *message);
    void initializeProgressiveTypingState(const OverlayMessage &message);
    OverlayLogicalState logicalStateForMessage(const OverlayMessage &message) const;
    void rememberLogicalState(const OverlayMessage &message, const QString &logicalText, const QString &renderedText);
    void logOverlayPatchAuditEvent(const QString &event,
                                   const OverlayMessage &message,
                                   const OverlayLogicalState &state,
                                   const OverlayPatchInput &input,
                                   const OverlayPatchResult &result,
                                   const QString &action,
                                   const QString &reason) const;
    bool startProgressiveAppendSuffix(const OverlayMessage &message);
    bool startProgressiveReplaceTail(const OverlayMessage &message);
    bool coalesceProgressivePatch(const OverlayMessage &message);
    void advanceProgressiveTypewriter();
    void applyProgressiveVisibleText(const QString &visibleText, const OverlayMessage &message);
    void finishProgressivePatch(bool finalizing);
    void resetProgressiveState();
    int progressiveTypewriterChunkSize() const;
    void scheduleHideTimerForCurrentState(bool resetElapsed = false);
    void displayNextMessage();
    void displayMessageNow(const OverlayMessage &message, bool resetOpacity);
    void applyMeasuredLayout(const OverlayLayout &measuredLayout);
    void dumpOverlayVisualWidgetTree(const QString &reason) const;
    OverlayLayout measureTextLayout(const QString &text, const QRect &availableGeometry, int preferredContentWidth = 0) const;
    QList<OverlayMessage> paginateMessage(const OverlayMessage &message, const OverlayLayout &layout) const;
    QRect resolvedTargetWindowRect() const;
    QScreen *resolveTargetScreen() const;
    QRect currentScreenGeometry() const;
    void refreshTextLayout();
    void updateGeometryForCurrentScreen();
    void ensureGeometryOnResolvedScreen();
    void applyNativeOverlayFlags();
    void logVisibilityDiagnostics(const OverlayMessage &message, const QString &phase = QString()) const;
    void logOverlayVisibilityState(const OverlayMessage &message, const QString &reason) const;
    void enforceVisibleOpacityForCurrentLine(const OverlayMessage &message, const QString &reason);
    void startFadeIn();
    void startFadeOut();

    AppSettings m_settings;
    QLabel *m_textLabel = nullptr;
    QTimer *m_hideTimer = nullptr;
    QTimer *m_assemblyTimer = nullptr;
    QTimer *m_progressiveTypewriterTimer = nullptr;
    QPropertyAnimation *m_opacityAnimation = nullptr;
    OverlayMessage m_currentMessage;
    OverlayLayout m_currentLayout;
    OverlayMessage m_assemblingMessage;
    QQueue<OverlayMessage> m_pendingQueue;
    QQueue<OverlayMessage> m_spilloverQueue;
    QElapsedTimer m_currentLineTimer;
    QElapsedTimer m_assemblyLifetimeTimer;
    QElapsedTimer m_assemblyGapTimer;
    SubtitleComposer m_subtitleComposer;
    int m_currentMinimumDwellMs = 0;
    int m_currentMaximumVisibilityMs = 0;
    qint64 m_nextCompositionId = 1;
    qint64 m_nextOverlaySubtitleUnitId = 1;
    quintptr m_targetWindowHandle = 0;
    QRect m_targetWindowRect;
    mutable QString m_lastResolvedScreenName;
    bool m_hasCurrentMessage = false;
    bool m_hasAssemblingMessage = false;
    bool m_nativeOverlayQtAttributesApplied = false;
    quintptr m_lastNativeOverlayHwnd = 0;
    qintptr m_lastNativeOverlayExStyle = 0;
    OverlayTheme m_activeTheme;
    ProgressiveTypingState m_progressiveTyping;
    QHash<QString, OverlayLogicalState> m_overlayLogicalStateByUnitId;

    static thread_local int s_commitGatePublishDepth;
};

