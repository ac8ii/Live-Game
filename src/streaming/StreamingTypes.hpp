#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QString>

enum class StreamingConnectionState
{
    Disconnected,
    Connecting,
    Connected,
    Reconnecting
};
Q_DECLARE_METATYPE(StreamingConnectionState)

enum class StreamingErrorCode
{
    None,
    InvalidState,
    TransportError,
    InvalidJson,
    ProviderUnavailable,
    MissingApiKey,
    SessionNotReady,
    ProtocolError
};
Q_DECLARE_METATYPE(StreamingErrorCode)

struct StreamingAudioFrame
{
    QByteArray pcm16;
    int sampleRate = 0;
    int channels = 1;
    int durationMs = 0;
    quint64 sourceSequence = 0;
    quint64 sourceSequenceEnd = 0;
    qint64 firstAudioCaptureMs = 0;
    qint64 firstAudioSentMs = 0;
    double peakDb = -120.0;
    double rmsDb = -120.0;
    QString pipelineSessionId;
    QString streamingUtteranceId;
    QString traceId;
};
Q_DECLARE_METATYPE(StreamingAudioFrame)

struct StreamingDiagnostics
{
    StreamingConnectionState connectionState = StreamingConnectionState::Disconnected;
    quint64 framesAccepted = 0;
    quint64 framesSent = 0;
    quint64 messagesSent = 0;
    quint64 messagesReceived = 0;
    quint64 bytesSent = 0;
    quint64 bytesReceived = 0;
    quint64 reconnectCount = 0;
    QString lastError;
    double averageSendIntervalMs = 0.0;
};
Q_DECLARE_METATYPE(StreamingDiagnostics)

struct StreamingProviderError
{
    QString provider;
    QString stage;
    QString type;
    QString code;
    QString message;
    QString eventId;
    QString itemId;
    QString classification;
    bool isAuthError = false;
    bool isRateLimit = false;
    bool isModelError = false;
    bool isEndpointError = false;
    bool isSessionUpdateError = false;
    bool isAudioFormatError = false;
    bool isNetworkError = false;
    bool isTlsError = false;
    bool isContentFilterOrRefusal = false;
    bool isTimeout = false;
};
Q_DECLARE_METATYPE(StreamingProviderError)

struct StreamingTranscriptEvent
{
    QString provider;
    QString itemId;
    QString text;
    QString delta;
    bool isDelta = false;
    bool isFinal = false;
    int contentIndex = 0;
    quint64 sourceSequenceStart = 0;
    quint64 sourceSequenceEnd = 0;
    qint64 firstAudioCaptureMs = 0;
    qint64 firstAudioSentMs = 0;
    qint64 firstTranscriptDeltaMs = 0;
    qint64 finalTranscriptMs = 0;
    qint64 eventReceivedMs = 0;
    qint64 sequence = 0;
    int sourceRevision = 0;
    QString pipelineSessionId;
    QString pipelineMode;
    QString streamingUtteranceId;
    QString traceId;
};
Q_DECLARE_METATYPE(StreamingTranscriptEvent)

struct StreamingTranscriptState
{
    QString itemId;
    QString accumulatedText;
    bool finalReceived = false;
    qint64 firstDeltaMs = 0;
    qint64 completedMs = 0;
    int sourceRevision = 0;
};
Q_DECLARE_METATYPE(StreamingTranscriptState)

struct LiveTranscriptUnit
{
    QString itemId;
    QString speechEpochId;
    qint64 sequence = 0;

    QString fullObservedText;
    QString stablePrefixText;
    QString unstableSuffixText;
    QString finalText;

    int translatedStableChars = 0;
    bool finalReceived = false;

    qint64 firstDeltaMs = 0;
    qint64 lastDeltaMs = 0;
    qint64 finalMs = 0;
    int sourceRevision = 0;
    QString committedSourceText;
    QString committedArabicText;
};
Q_DECLARE_METATYPE(LiveTranscriptUnit)

enum class StreamingSourceCommitKind
{
    StableDeltaCommit,
    FinalSuffixCommit,
    FinalCorrectionCommit
};
Q_DECLARE_METATYPE(StreamingSourceCommitKind)

struct StreamingSourceCommitEvent
{
    QString itemId;
    QString subtitleUnitId;
    QString fullStableSourceContext;
    QString newSourceSuffix;
    QString previousCommittedSourceText;
    QString previousCommittedArabicText;
    StreamingSourceCommitKind commitKind = StreamingSourceCommitKind::StableDeltaCommit;
    int sourceRevision = 0;
    qint64 sequence = 0;
    quint64 sourceSequenceStart = 0;
    quint64 sourceSequenceEnd = 0;
    qint64 sourceFirstAudioMs = 0;
    qint64 firstAudioSentMs = 0;
    qint64 firstTranscriptDeltaMs = 0;
    qint64 finalTranscriptMs = 0;
    qint64 transcriptEventMs = 0;
    qint64 stablePromotionMs = 0;
    qint64 finalReconciliationMs = 0;
    QString pipelineSessionId;
    QString pipelineMode;
    QString streamingUtteranceId;
    QString traceId;
    QString correctionSourceText;
    QString correctionReason;
    bool finalReceived = false;
};
Q_DECLARE_METATYPE(StreamingSourceCommitEvent)

struct StreamingTranscriptAuthorityDiagnostics
{
    int observedDeltas = 0;
    int stablePrefixPromotions = 0;
    int finalReconciliations = 0;
    int finalSuffixPromotions = 0;
    int correctionEvents = 0;
    int emptySuppressedEvents = 0;
    int suspectedTruncations = 0;
    int malformedEvents = 0;
    int lostMeaningfulWords = 0;
    QString lastError;
};
Q_DECLARE_METATYPE(StreamingTranscriptAuthorityDiagnostics)

struct StreamingArabicTranslationEvent
{
    QString sourceItemId;
    QString subtitleUnitId;
    QString sourceText;
    QString stableSourceText;
    QString fullStableSourceContext;
    QString newSourceSuffix;
    QString previousCommittedSourceText;
    QString previousCommittedArabicText;
    QString arabicText;
    QString deltaArabicText;
    bool isPreview = false;
    bool isFinal = false;
    bool isCorrection = false;
    int sourceRevision = 0;
    qint64 sourceFirstAudioMs = 0;
    qint64 firstAudioSentMs = 0;
    qint64 firstTranscriptDeltaMs = 0;
    qint64 finalTranscriptMs = 0;
    qint64 transcriptEventMs = 0;
    qint64 translationStartedMs = 0;
    qint64 translationCompletedMs = 0;
    QString translationProvider;
    QString pipelineSessionId;
    QString streamingUtteranceId;
    QString traceId;
    QString failureCode;
    QString failureMessage;
};
Q_DECLARE_METATYPE(StreamingArabicTranslationEvent)

struct StreamingTranslationDiagnostics
{
    int transcriptEventsReceived = 0;
    int previewRequestsStarted = 0;
    int finalRequestsStarted = 0;
    int staleRequestsDropped = 0;
    int failedRequests = 0;
    int completedPreviewTranslations = 0;
    int completedFinalTranslations = 0;
    qint64 lastPreviewLatencyMs = 0;
    qint64 lastFinalLatencyMs = 0;
    QString lastError;
};
Q_DECLARE_METATYPE(StreamingTranslationDiagnostics)

struct StreamingOverlayLine
{
    QString sourceItemId;
    QString subtitleUnitId;
    QString arabicText;
    QString previewText;
    QString finalText;
    bool isPreview = false;
    bool isFinal = false;
    int sourceRevision = 0;
    qint64 pipelineSessionId = 0;
    QString pipelineSessionKey;
    qint64 firstAudioMs = 0;
    qint64 firstAudioSentMs = 0;
    qint64 firstTranscriptDeltaMs = 0;
    qint64 finalTranscriptMs = 0;
    qint64 translationCompletedMs = 0;
    qint64 overlayPublishedMs = 0;
    qint64 minimumDwellMs = 0;
    QString displayMode;
    QString streamingUtteranceId;
    QString traceId;
};
Q_DECLARE_METATYPE(StreamingOverlayLine)

struct StreamingOverlayDiagnostics
{
    int previewLinesReceived = 0;
    int finalLinesReceived = 0;
    int previewLinesPublished = 0;
    int finalLinesPublished = 0;
    int staleOverlayEventsDropped = 0;
    int overlayReplaceCount = 0;
    int overlayCommitCount = 0;
    qint64 lastPublishLatencyMs = 0;
    QString lastError;
};
Q_DECLARE_METATYPE(StreamingOverlayDiagnostics)
