#pragma once

#include <QColor>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>

#include "core/openai_model_config.h"
#include "core/feature_flags.h"
#include "core/product_preferences.h"

inline constexpr bool kLiveGameAuthBypassEnabled = true;

enum class AudioInputMode
{
    GameMode,
    GeneralMode
};
Q_DECLARE_METATYPE(AudioInputMode)

enum class SttProviderMode
{
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    Batch,
    Realtime
#else
    Batch
#endif
};
Q_DECLARE_METATYPE(SttProviderMode)

enum class PipelineMode
{
    LegacyBatch,
    Streaming,
    StreamingTranscriptAuthority
};
Q_DECLARE_METATYPE(PipelineMode)

inline QString sttProviderModeStorageValue(const SttProviderMode mode)
{
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    return mode == SttProviderMode::Realtime ? QStringLiteral("realtime") : QStringLiteral("batch");
#else
    Q_UNUSED(mode);
    return QStringLiteral("batch");
#endif
}

inline SttProviderMode sttProviderModeFromString(const QString &value)
{
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    return value.trimmed().compare(QStringLiteral("realtime"), Qt::CaseInsensitive) == 0
        ? SttProviderMode::Realtime
        : SttProviderMode::Batch;
#else
    Q_UNUSED(value);
    return SttProviderMode::Batch;
#endif
}

inline QString pipelineModeStorageValue(const PipelineMode mode)
{
    if (mode == PipelineMode::Streaming || mode == PipelineMode::StreamingTranscriptAuthority)
    {
        return QStringLiteral("streaming_transcript_authority");
    }
    return QStringLiteral("legacy_batch");
}

inline PipelineMode pipelineModeFromString(const QString &value)
{
    const QString normalized = value.trimmed();
    if (normalized.compare(QStringLiteral("streaming"), Qt::CaseInsensitive) == 0
        || normalized.compare(QStringLiteral("streaming_transcript_authority"), Qt::CaseInsensitive) == 0
        || normalized.compare(QStringLiteral("StreamingTranscriptAuthority"), Qt::CaseInsensitive) == 0)
    {
        return PipelineMode::StreamingTranscriptAuthority;
    }
    return PipelineMode::LegacyBatch;
}

inline QString pipelineModeLabel(const PipelineMode mode)
{
    if (mode == PipelineMode::Streaming || mode == PipelineMode::StreamingTranscriptAuthority)
    {
        return QStringLiteral("StreamingTranscriptAuthority");
    }
    return QStringLiteral("LegacyBatch");
}

inline QString audioInputModeStorageValue(const AudioInputMode mode)
{
    Q_UNUSED(mode);
    return QStringLiteral("general_mode");
}

inline AudioInputMode audioInputModeFromString(const QString &value)
{
    Q_UNUSED(value);
    return AudioInputMode::GeneralMode;
}

inline QString audioInputModeLabel(const AudioInputMode mode)
{
    Q_UNUSED(mode);
    return QStringLiteral("WASAPI Loopback");
}

#if 0
inline AudioInputMode legacyAudioInputModeFromString(const QString &value)
{
    const QString normalized = value.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("general_mode"))
    {
        return AudioInputMode::GeneralMode;
    }
    return AudioInputMode::GameMode;
}

inline QString legacyAudioInputModeLabel(const AudioInputMode mode)
{
    switch (mode)
    {
    case AudioInputMode::GeneralMode:
        return QStringLiteral("General Mode");
    case AudioInputMode::GameMode:
    default:
        return QStringLiteral("Game Mode");
    }
}
#endif

struct RuntimeMemoryBetaConfig
{
    bool configPresent = false;
    bool configValid = false;
    bool betaEnabled = false;
    QStringList allowedGameIds;
    QStringList allowedProfileIds;
    bool enableTranslationFeed = false;
    bool enableUserCorrections = false;
    bool enableGameMemory = false;
    bool enablePromptContext = false;
    bool enableRuntimePipeline = false;
    bool diagnosticsMetadataOnly = false;
    int maxRecords = 3;
    int maxPayloadChars = 600;
    int maxEstimatedTokens = 160;
    QString skippedReason;
};
Q_DECLARE_METATYPE(RuntimeMemoryBetaConfig)

struct AppSettings
{
    AppSettings();

    static QString desiredOpenAiTextModel();
    static QString openAiTranscriptionModel();

    QString openAiApiKey;
    QString openAiRefineApiKey;
    PipelineMode pipelineMode = PipelineMode::LegacyBatch;
    AudioInputMode audioInputMode = AudioInputMode::GeneralMode;
    SttProviderMode sttProviderMode = SttProviderMode::Batch;
    QString realtimeEndpointBase = QStringLiteral("wss://api.openai.com/v1/realtime");
    QString realtimeConnectionModel = QStringLiteral("gpt-realtime");
    QString realtimeTranscriptionModel = QStringLiteral("gpt-realtime-whisper");
    QString realtimeTranscriptionLanguage = QStringLiteral("en");
    int streamingChunkMs = 100;
    double streamingServerVadThreshold = 0.5;
    int streamingServerVadPrefixPaddingMs = 300;
    int streamingServerVadSilenceDurationMs = 500;
    bool streamingTranslationEnabled = true;
    int streamingTranslationPreviewDebounceMs = 180;
    int streamingTranslationMinStableChars = 18;
    int streamingTranslationMinStableWords = 3;
    int streamingTranslationStabilityRepeats = 2;
    int streamingTranslationFinalTimeoutMs = 8000;
    QString streamingTranslationModel = desiredOpenAiTextModel();
    bool streamingOverlayEnabled = true;
    int streamingOverlayMinPreviewDwellMs = 800;
    int streamingOverlayMinFinalDwellMs = 1500;
    int streamingOverlayMaxFinalDwellMs = 4200;
    bool streamingOverlayReplacePreviewWithFinal = true;
    bool visualTextEnabled = false;
    bool overlayWidgetsBetaEnabled = false;
    bool overlayWidgetsBetaSubtitleEnabled = true;
    bool overlayWidgetsBetaFeedMiniEnabled = false;
    bool overlayWidgetsBetaQuestAssistEnabled = false;
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    bool sttAllowBatchFallback = false;
    QString realtimeSttModel = QStringLiteral("gpt-4o-mini-transcribe");
    double realtimeVadThreshold = 0.5;
    int realtimeVadPrefixPaddingMs = 300;
    int realtimeVadSilenceMs = 400;
    QString realtimeNoiseReduction = QStringLiteral("near_field");
    int realtimeAudioChunkMs = 40;
#endif
    QString sttModel = openAiTranscriptionModel();
    QString translationModel = desiredOpenAiTextModel();
    QString arabicRefinementModel = desiredOpenAiTextModel();
    bool enableDiarization = false;
    bool enableDiarizedTranscription = false;
    QString diarizationModel = QStringLiteral("gpt-4o-transcribe-diarize");
    QString diarizationResponseFormat = QStringLiteral("diarized_json");
    bool enableKnownSpeakerReferences = false;
    bool enableVisualSpeakerNameAnchor = false;
    bool enableCharacterNameResolver = true;
    bool showUnknownSpeakerLabelsInOverlay = false;
    bool approvedFallbackMode = false;
    QString targetLanguage = QStringLiteral("Arabic");
    int overlayFontSize = 28;
    int overlayWidth = 1180;
    QString overlayPosition = QStringLiteral("Bottom Center");
    int overlayVisibleMs = 6500;
    QString overlayThemeId = QStringLiteral("elegant");
    QString overlaySizePreset = QStringLiteral("large");
    QColor overlayThemeBackgroundColor;
    QColor overlayThemeBorderColor;
    QColor overlayThemeTextColor;
    QColor overlayThemeOrnamentColor;
    QColor overlayThemeAccentColor;
    qreal overlayThemeOpacity = -1.0;
    int overlayThemeCornerRadius = -1;
    int overlayThemeBorderWidth = -1;
    int overlayThemeOrnamentDensity = -1;
    bool overlayThemeShowDecorations = false;
    bool overlayThemeCompactPadding = false;
    bool progressivePreviewEnabled = true;
    bool arabicRefinementEnabled = true;
    int arabicRefinementTimeoutMs = 3500;
    bool terminologyEnabled = true;
    QString terminologyPath = QStringLiteral(":/terminology/default_terminology.json");
    double voiceStartThreshold = 0.020;
    double voiceContinueThreshold = 0.014;
    int preRollMs = 220;
    int trailingSilenceMs = 650;
    int minSpeechMs = 450;
    int maxSegmentMs = 12000;
    int minSegmentMs = 700;
    int rollingWindowMs = 1800;
    int rollingInterimCadenceMs = 1450;
    int rollingStartupCadenceMs = 900;
    int rollingFinalSilenceMs = 620;
    int rollingSoftPauseExtensionMs = 180;
    int rollingMinimumVoiceMs = 320;
    CompanionFeatureFlags companionFeatureFlags;
    RuntimeMemoryBetaConfig runtimeMemoryBeta;
    bool subtitleWidgetPublisherEnvFlag = false;
    bool subtitleWidgetPublisherFeature = false;
    bool subtitleWidgetProductionEnablementEnvFlag = false;
    bool subtitleWidgetProductionEnablementFeature = false;
    ProductPreferences productPreferences;
};
Q_DECLARE_METATYPE(AppSettings)

class ConfigManager final : public QObject
{
    Q_OBJECT

public:
    explicit ConfigManager(QObject *parent = nullptr);

    AppSettings settings() const;
    void saveSettings(const AppSettings &settings);

private:
    QString resolvedOpenAiApiKey() const;
    QString resolvedOpenAiRefineApiKey() const;

    mutable QSettings m_settings;
};
