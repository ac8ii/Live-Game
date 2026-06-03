#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QVector>

#include "core/openai_model_config.h"

enum class ServiceState
{
    Idle,
    Starting,
    Running,
    Error,
    Stopped
};
Q_DECLARE_METATYPE(ServiceState)

enum class SttOutcome
{
    Success,
    NoSpeechDetected,
    EmptyTranscript,
    ProviderError,
    MalformedResponse,
    TimedOut,
    Cancelled,
    Dropped
};
Q_DECLARE_METATYPE(SttOutcome)

enum class NoiseRisk
{
    Low,
    Medium,
    High
};
Q_DECLARE_METATYPE(NoiseRisk)

enum class AudioProcessingMode
{
    Raw,
    VoiceFocused,
    VoiceFocusedLight
};
Q_DECLARE_METATYPE(AudioProcessingMode)

enum class SourceConfidence
{
    High,
    Medium,
    Low,
    Corrupted
};
Q_DECLARE_METATYPE(SourceConfidence)

enum class SubtitleSource
{
    Audio,
    VisualText
};
Q_DECLARE_METATYPE(SubtitleSource)

enum class VisualTextType
{
    Dialogue,
    Choice,
    Quest,
    Tooltip,
    Menu,
    Unknown
};
Q_DECLARE_METATYPE(VisualTextType)

enum class ProgressivePatchScope
{
    LogicalUtterance,
    ParagraphComposite
};
Q_DECLARE_METATYPE(ProgressivePatchScope)

struct AudioFrontendAnalysis
{
    double rmsLevel = 0.0;
    double peakLevel = 0.0;
    double estimatedNoiseFloor = 0.0;
    double speechBandEnergyRatio = 0.0;
    double lowFrequencyNoiseRatio = 0.0;
    double highFrequencyNoiseRatio = 0.0;
    double clippingRatio = 0.0;
    double silenceRatio = 0.0;
    double voicedFrameRatio = 0.0;
    double snrEstimateDb = 0.0;
    double speechPresenceScore = 0.0;
    NoiseRisk noiseRisk = NoiseRisk::Low;
};
Q_DECLARE_METATYPE(AudioFrontendAnalysis)

struct AudioChunk
{
    QVector<float> samples;
    int sampleRate = 0;
    int channels = 1;
    quint64 sequence = 0;
    bool isSilent = false;
    QString sourceId;
    QString sourceType;
    QString deviceName;
    int bufferFrames = 0;
};
Q_DECLARE_METATYPE(AudioChunk)

struct AudioActivitySnapshot
{
    double level = 0.0;
    double peak = 0.0;
    bool aboveThreshold = false;
    bool captureActive = false;
};
Q_DECLARE_METATYPE(AudioActivitySnapshot)

struct SpeechSegment
{
    QString requestId;
    QString logicalSegmentId;
    int segmentRevision = 0;
    bool interim = false;
    bool rollingWindow = false;
    bool finalizationWindow = false;
    bool continuation = false;
    bool hasOverlap = false;
    qint64 previousWindowSequenceId = 0;
    int overlapMs = 0;
    qint64 windowSequenceId = 0;
    qint64 windowStartSample = 0;
    qint64 windowEndSample = 0;
    qint64 windowStartMs = 0;
    qint64 windowEndMs = 0;
    qint64 originalWindowStartSample = 0;
    qint64 originalWindowStartMs = 0;
    int contextBackfillMs = 0;
    QByteArray wavData;
    int sampleRate = 0;
    int channels = 1;
    qint64 durationMs = 0;
    int voiceMs = 0;
    double rms = 0.0;
    double peak = 0.0;
    AudioFrontendAnalysis audioAnalysis;
    QByteArray voiceFocusedWavData;
    QByteArray voiceFocusedLightWavData;
    AudioProcessingMode selectedAudioProcessingMode = AudioProcessingMode::Raw;
    QString sourceDevice;
    qint64 openedAtMs = 0;
    qint64 emittedAtMs = 0;
    QDateTime capturedAt;
};
Q_DECLARE_METATYPE(SpeechSegment)

struct SttRequest
{
    QString requestId;
    SpeechSegment segment;
    qint64 enqueuedAtMs = 0;
    qint64 startedAtMs = 0;
    QString model = openAiTranscriptionModel();
    QString promptHint;
    QString languageHint;
    AudioProcessingMode audioProcessingMode = AudioProcessingMode::Raw;
    bool rescueAttempt = false;
    QString parentRequestId;
    int sttCandidateCount = 1;
    QString sttCandidateSelectionReason;
    SourceConfidence sourceConfidence = SourceConfidence::High;
    QStringList sourceQualityReasons;
    int timeoutMs = 45000;
};
Q_DECLARE_METATYPE(SttRequest)

struct SttSpeakerSegment
{
    QString speakerId;
    QString text;
    qint64 startMs = -1;
    qint64 endMs = -1;
    double confidence = 0.0;
};
Q_DECLARE_METATYPE(SttSpeakerSegment)

struct SttResult
{
    QString requestId;
    QString logicalSegmentId;
    int segmentRevision = 0;
    bool rollingWindow = false;
    bool finalizationWindow = false;
    bool continuation = false;
    bool hasOverlap = false;
    qint64 previousWindowSequenceId = 0;
    int overlapMs = 0;
    qint64 windowSequenceId = 0;
    qint64 windowStartMs = 0;
    qint64 windowEndMs = 0;
    bool success = false;
    SttOutcome outcome = SttOutcome::EmptyTranscript;
    bool finalResult = true;
    QString text;
    QString error;
    int httpStatus = 0;
    QString rawResponse;
    QString model;
    qint64 sttInputDurationMs = 0;
    int sttInputVoiceMs = 0;
    double sttInputRms = 0.0;
    double sttInputPeak = 0.0;
    double providerAverageTokenLogprob = 0.0;
    double providerMinTokenLogprob = 0.0;
    int providerTokenLogprobCount = 0;
    double noSpeechProbability = -1.0;
    double avgLogprob = 0.0;
    double compressionRatio = 0.0;
    QString dialogueEvidenceClass;
    QStringList dialogueEvidenceReasons;
    bool dialogueTranslationAllowed = true;
    qint64 segmentOpenedAtMs = 0;
    qint64 segmentEmittedAtMs = 0;
    qint64 enqueuedAtMs = 0;
    qint64 startedAtMs = 0;
    qint64 completedAtMs = 0;
    QString sourceGateUnitId;
    QString sourceGateCandidateId;
    QString sourceGateSupersededCandidateId;
    QString sourceMaturity;
    QString speechEpochId;
    qint64 sourceSequenceId = 0;
    QString commitKind;
    bool isPreview = false;
    bool isBounded = false;
    QString sourceTextHash;
    qint64 parentSourceSequenceId = 0;
    qint64 replacesSourceSequenceId = 0;
    AudioFrontendAnalysis audioAnalysis;
    AudioProcessingMode audioProcessingMode = AudioProcessingMode::Raw;
    bool rescueAttempt = false;
    QString parentRequestId;
    int sttCandidateCount = 1;
    QString sttCandidateSelectionReason;
    SourceConfidence sourceConfidence = SourceConfidence::High;
    QStringList sourceQualityReasons;
    QString providerSpeakerId;
    QVector<SttSpeakerSegment> speakerSegments;
};
Q_DECLARE_METATYPE(SttResult)

struct TranslationRequest
{
    QString requestId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    int sourceRevision = 0;
    bool preview = false;
    qint64 chainSequence = 0;
    qint64 createdAtMs = 0;
    qint64 startedAtMs = 0;
    qint64 segmentOpenedAtMs = 0;
    qint64 segmentEmittedAtMs = 0;
    qint64 windowEndMs = 0;
    qint64 sttCompletedAtMs = 0;
    QString sourceGateUnitId;
    QString sourceGateCandidateId;
    QString sourceGateSupersededCandidateId;
    QString subtitleUnitId;
    QString sourceGateLogicalUnitId;
    QString revisionId;
    QString revisionKind;
    QString sourceMaturity;
    QString resultType;
    QString supersedesRevisionId;
    QString speechEpochId;
    qint64 sourceSequenceId = 0;
    QString commitKind;
    bool isBounded = false;
    QString sourceTextHash;
    QString utteranceId;
    int authoritySourceRevision = 0;
    QString authoritySourceHash;
    QString completenessLevel;
    bool provisionalSource = false;
    bool deepDialogueMode = false;
    bool standaloneShortSource = false;
    SubtitleSource source = SubtitleSource::Audio;
    VisualTextType visualTextType = VisualTextType::Unknown;
    QString visualRegionId;
    int visualRevision = 0;
    QString visualSourceTextHash;
    QDateTime visualCaptureTimestamp;
    qint64 parentSourceSequenceId = 0;
    qint64 replacesSourceSequenceId = 0;
    QString preparedText;
    QString sourceChainId;
    QStringList sourceChunkRequestIds;
    QStringList sourceChunkLogicalIds;
    QStringList sourceChunkTexts;
    int coalescedSourceCount = 1;
    qint64 firstSourceSequenceId = 0;
    qint64 lastSourceSequenceId = 0;
    SourceConfidence sourceConfidence = SourceConfidence::High;
    QStringList sourceQualityReasons;
    NoiseRisk sourceNoiseRisk = NoiseRisk::Low;
    bool sourceArtifactRisk = false;
    QStringList sourceArtifactFlags;
    QString contextHint;
    QString dialogueContextBlock;
    QString glossaryPrompt;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
    QString gameMemoryPromptPayloadText;
    bool gameMemoryPromptContextEnabled = false;
    int gameMemoryPromptPayloadEmittedCount = 0;
    QString targetLanguage = QStringLiteral("Arabic");
    QString model = desiredOpenAiTextModel();
    bool modelExplicitlyProvided = false;
    int timeoutMs = 30000;
    int retryCount = 0;
    bool compactRetryPrompt = false;
    bool policyManagedRetry = false;
    QString streamingFullStableSourceContext;
    QString streamingNewSourceSuffix;
    QString streamingPreviousCommittedSourceText;
    QString streamingPreviousCommittedArabicText;
    bool streamingContinuationRequest = false;
    bool streamingCorrectionRequest = false;
};
Q_DECLARE_METATYPE(TranslationRequest)

struct TranslationResult
{
    QString requestId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    int sourceRevision = 0;
    bool preview = false;
    qint64 chainSequence = 0;
    bool success = false;
    bool dropped = false;
    bool cancelled = false;
    bool timedOut = false;
    bool empty = false;
    QString text;
    QString error;
    int httpStatus = 0;
    QString rawResponse;
    QString providerResponseId;
    QString model;
    qint64 createdAtMs = 0;
    qint64 startedAtMs = 0;
    qint64 completedAtMs = 0;
    qint64 segmentOpenedAtMs = 0;
    qint64 segmentEmittedAtMs = 0;
    qint64 windowEndMs = 0;
    qint64 sttCompletedAtMs = 0;
    QString subtitleUnitId;
    QString sourceGateLogicalUnitId;
    QString revisionId;
    QString revisionKind;
    QString sourceMaturity;
    QString resultType;
    QString supersedesRevisionId;
    QString speechEpochId;
    qint64 sourceSequenceId = 0;
    QString commitKind;
    bool isBounded = false;
    QString sourceTextHash;
    QString utteranceId;
    int authoritySourceRevision = 0;
    QString authoritySourceHash;
    QString completenessLevel;
    bool provisionalSource = false;
    bool deepDialogueMode = false;
    bool standaloneShortSource = false;
    SubtitleSource source = SubtitleSource::Audio;
    VisualTextType visualTextType = VisualTextType::Unknown;
    QString visualRegionId;
    int visualRevision = 0;
    QString visualSourceTextHash;
    QDateTime visualCaptureTimestamp;
    qint64 parentSourceSequenceId = 0;
    qint64 replacesSourceSequenceId = 0;
    QString sourceChainId;
    QStringList sourceChunkRequestIds;
    QStringList sourceChunkLogicalIds;
    QStringList sourceChunkTexts;
    int coalescedSourceCount = 1;
    qint64 firstSourceSequenceId = 0;
    qint64 lastSourceSequenceId = 0;
    bool sourceArtifactRisk = false;
    QStringList sourceArtifactFlags;
};
Q_DECLARE_METATYPE(TranslationResult)

struct SubtitlePresentationSnapshot
{
    QString text;
    QString sourceText;
    QString logicalRequestId;
    QString subtitleUnitId;
    QString revisionId;
    QString revisionKind;
    QString sourceMaturity;
    QString supersedesRevisionId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    bool dialogueMetadataValidated = false;
    qint64 sequence = 0;
    int sourceRevision = 0;
    bool finalPresentation = false;
    SubtitleSource source = SubtitleSource::Audio;
    VisualTextType visualTextType = VisualTextType::Unknown;
    QString visualRegionId;
    int visualRevision = 0;
    QString visualSourceTextHash;
    QDateTime visualCaptureTimestamp;
};
Q_DECLARE_METATYPE(SubtitlePresentationSnapshot)

struct ArabicRefinementRequest
{
    QString requestId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    int sourceRevision = 0;
    qint64 sequence = 0;
    bool polishRequest = false;
    bool semanticRepairRequest = false;
    qint64 createdAtMs = 0;
    QString sourceTranscript;
    QString candidateText;
    QString terminologyHint;
    QString contextualHint;
    QString semanticDriftHint;
    QString model = desiredOpenAiTextModel();
    int timeoutMs = 3500;
};
Q_DECLARE_METATYPE(ArabicRefinementRequest)

struct ArabicRefinementResult
{
    QString requestId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    int sourceRevision = 0;
    qint64 sequence = 0;
    bool polishRequest = false;
    bool semanticRepairRequest = false;
    bool success = false;
    bool cancelled = false;
    bool timedOut = false;
    bool empty = false;
    QString text;
    QString error;
    int httpStatus = 0;
    QString rawResponse;
    QString model;
};
Q_DECLARE_METATYPE(ArabicRefinementResult)

struct QueueDropEvent
{
    QString requestId;
    QString stage;
    QString reason;
    QDateTime timestamp;
};
Q_DECLARE_METATYPE(QueueDropEvent)



