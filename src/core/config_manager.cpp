#include "core/config_manager.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace
{

QString applicationOrganization()
{
    return QStringLiteral("LiveGame");
}

QString applicationName()
{
    return QStringLiteral("LiveGame");
}

QString defaultSttModel()
{
    return openAiTranscriptionModel();
}

QString defaultTranslationModel()
{
    return desiredOpenAiTextModel();
}

QString defaultRefinementModel()
{
    return defaultTranslationModel();
}

QString normalizedSttModel(QString model)
{
    model = model.trimmed();
    if (model.isEmpty() || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive))
    {
        return defaultSttModel();
    }

    return model;
}

QString normalizedRealtimeSttModel(QString model)
{
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    model = model.trimmed();
    if (model.isEmpty())
    {
        return QStringLiteral("gpt-4o-mini-transcribe");
    }
    if (model.compare(QStringLiteral("gpt-4o-transcribe"), Qt::CaseInsensitive) == 0
        || model.compare(QStringLiteral("gpt-4o-mini-transcribe"), Qt::CaseInsensitive) == 0
        || model.compare(QStringLiteral("gpt-4o-transcribe-latest"), Qt::CaseInsensitive) == 0)
    {
        return model;
    }
    return QStringLiteral("gpt-4o-mini-transcribe");
#else
    Q_UNUSED(model);
    return QString();
#endif
}

QString envString(const char *name)
{
    return QString::fromUtf8(qgetenv(name)).trimmed();
}

bool envFlagEnabled(const char *name)
{
    const QString value = envString(name).toCaseFolded();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes")
        || value == QStringLiteral("on");
}

QString runtimeMemoryBetaConfigPath()
{
    const QString envPath = envString("LIVEGAME_RUNTIME_MEMORY_BETA_CONFIG_PATH");
    if (!envPath.isEmpty())
    {
        return envPath;
    }

    const QString configRoot = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (configRoot.isEmpty())
    {
        return {};
    }
    return QDir(configRoot).filePath(QStringLiteral("runtime_memory_beta.json"));
}

RuntimeMemoryBetaConfig invalidRuntimeMemoryBetaConfig(const bool present, const QString &reason)
{
    RuntimeMemoryBetaConfig config;
    config.configPresent = present;
    config.configValid = false;
    config.betaEnabled = false;
    config.skippedReason = reason;
    return config;
}

bool readJsonBool(const QJsonObject &object, const QString &key, bool *value)
{
    if (value == nullptr || !object.contains(key) || !object.value(key).isBool())
    {
        return false;
    }
    *value = object.value(key).toBool();
    return true;
}

bool readRuntimeMemoryGate(const QJsonObject &root,
                           const QJsonObject &gates,
                           const QString &key,
                           bool *value)
{
    return readJsonBool(root, key, value) || readJsonBool(gates, key, value);
}

QStringList readStringArray(const QJsonObject &object, const QString &key, bool *ok)
{
    if (ok != nullptr)
    {
        *ok = false;
    }
    if (!object.contains(key) || !object.value(key).isArray())
    {
        return {};
    }

    QStringList values;
    const QJsonArray array = object.value(key).toArray();
    values.reserve(array.size());
    for (const QJsonValue &value : array)
    {
        if (!value.isString())
        {
            return {};
        }
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
        {
            values.append(text);
        }
    }
    values.removeDuplicates();
    if (ok != nullptr)
    {
        *ok = !values.isEmpty();
    }
    return values;
}

int readBoundedJsonInt(const QJsonObject &object,
                       const QString &key,
                       const int fallback,
                       const int minimum,
                       const int maximum,
                       bool *ok)
{
    if (ok != nullptr)
    {
        *ok = true;
    }
    if (!object.contains(key))
    {
        return fallback;
    }
    if (!object.value(key).isDouble())
    {
        if (ok != nullptr)
        {
            *ok = false;
        }
        return fallback;
    }

    return qBound(minimum, object.value(key).toInt(fallback), maximum);
}

RuntimeMemoryBetaConfig loadRuntimeMemoryBetaConfig()
{
    const QString path = runtimeMemoryBetaConfigPath();
    if (path.trimmed().isEmpty())
    {
        return invalidRuntimeMemoryBetaConfig(false, QStringLiteral("beta_config_path_unavailable"));
    }

    QFile file(path);
    if (!file.exists())
    {
        return invalidRuntimeMemoryBetaConfig(false, QStringLiteral("beta_config_missing"));
    }
    if (!file.open(QIODevice::ReadOnly))
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_unreadable"));
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_invalid_json"));
    }

    const QJsonObject root = document.object();
    RuntimeMemoryBetaConfig config;
    config.configPresent = true;
    if (!readJsonBool(root, QStringLiteral("betaEnabled"), &config.betaEnabled))
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_missing_enabled"));
    }

    if (!config.betaEnabled)
    {
        config.configValid = true;
        config.skippedReason = QStringLiteral("beta_config_disabled");
        return config;
    }

    bool listsOk = false;
    config.allowedGameIds = readStringArray(root, QStringLiteral("allowedGameIds"), &listsOk);
    if (!listsOk)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_missing_games"));
    }
    config.allowedProfileIds = readStringArray(root, QStringLiteral("allowedProfileIds"), &listsOk);
    if (!listsOk)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_missing_profiles"));
    }

    const QJsonObject gates = root.value(QStringLiteral("gates")).toObject();
    if (!readRuntimeMemoryGate(root, gates, QStringLiteral("enableTranslationFeed"), &config.enableTranslationFeed)
        || !readRuntimeMemoryGate(root, gates, QStringLiteral("enableUserCorrections"), &config.enableUserCorrections)
        || !readRuntimeMemoryGate(root, gates, QStringLiteral("enableGameMemory"), &config.enableGameMemory)
        || !readRuntimeMemoryGate(root, gates, QStringLiteral("enablePromptContext"), &config.enablePromptContext)
        || !readRuntimeMemoryGate(root, gates, QStringLiteral("enableRuntimePipeline"), &config.enableRuntimePipeline))
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_missing_gates"));
    }

    const QJsonObject diagnostics = root.value(QStringLiteral("diagnostics")).toObject();
    if (!readJsonBool(root, QStringLiteral("diagnosticsMetadataOnly"), &config.diagnosticsMetadataOnly))
    {
        readJsonBool(diagnostics, QStringLiteral("metadataOnly"), &config.diagnosticsMetadataOnly);
    }
    if (!config.diagnosticsMetadataOnly)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_diagnostics_not_metadata_only"));
    }

    bool intOk = true;
    config.maxRecords = readBoundedJsonInt(root, QStringLiteral("maxRecords"), config.maxRecords, 1, 3, &intOk);
    if (!intOk)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_invalid_max_records"));
    }
    config.maxPayloadChars = readBoundedJsonInt(root, QStringLiteral("maxPayloadChars"), config.maxPayloadChars, 1, 600, &intOk);
    if (!intOk)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_invalid_max_payload_chars"));
    }
    config.maxEstimatedTokens = readBoundedJsonInt(root,
                                                   QStringLiteral("maxEstimatedTokens"),
                                                   config.maxEstimatedTokens,
                                                   1,
                                                   160,
                                                   &intOk);
    if (!intOk)
    {
        return invalidRuntimeMemoryBetaConfig(true, QStringLiteral("beta_config_invalid_max_estimated_tokens"));
    }

    config.configValid = true;
    config.skippedReason = QString();
    return config;
}

QString normalizedTranslationModel(QString model)
{
    model = model.trimmed();
    if (model.isEmpty()
        || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive)
        || model.compare(desiredOpenAiTextModel(), Qt::CaseInsensitive) != 0)
    {
        return defaultTranslationModel();
    }

    return model;
}

QString normalizedRefinementModel(QString model)
{
    model = model.trimmed();
    if (model.isEmpty()
        || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive)
        || model.compare(desiredOpenAiTextModel(), Qt::CaseInsensitive) != 0)
    {
        return defaultRefinementModel();
    }

    return model;
}

int boundedIntSetting(const QSettings &settings, const QString &key, const int fallback, const int minimum, const int maximum)
{
    return qBound(minimum, settings.value(key, fallback).toInt(), maximum);
}

int envBoundedInt(const char *name, const int fallback, const int minimum, const int maximum)
{
    const QString value = envString(name);
    if (value.isEmpty())
    {
        return fallback;
    }
    bool ok = false;
    const int parsed = value.toInt(&ok);
    return ok ? qBound(minimum, parsed, maximum) : fallback;
}

QColor readColorSetting(const QSettings &settings, const QString &key)
{
    const QVariant value = settings.value(key);
    if (!value.isValid())
    {
        return {};
    }

    const QColor directColor = value.value<QColor>();
    if (directColor.isValid())
    {
        return directColor;
    }

    const QColor parsedColor(value.toString());
    return parsedColor;
}

void writeColorSetting(QSettings &settings, const QString &key, const QColor &color)
{
    if (color.isValid())
    {
        settings.setValue(key, color);
    }
    else
    {
        settings.remove(key);
    }
}

}

AppSettings::AppSettings() = default;

QString AppSettings::desiredOpenAiTextModel()
{
    return ::desiredOpenAiTextModel();
}

QString AppSettings::openAiTranscriptionModel()
{
    return ::openAiTranscriptionModel();
}

ConfigManager::ConfigManager(QObject *parent)
    : QObject(parent)
    , m_settings(QSettings::IniFormat, QSettings::UserScope, applicationOrganization(), applicationName())
{
}

AppSettings ConfigManager::settings() const
{
    AppSettings settings;

    settings.openAiApiKey = resolvedOpenAiApiKey();
    settings.openAiRefineApiKey = resolvedOpenAiRefineApiKey();
    if (m_settings.contains(QStringLiteral("pipeline/mode")))
    {
        settings.pipelineMode = pipelineModeFromString(
            m_settings.value(QStringLiteral("pipeline/mode"),
                             pipelineModeStorageValue(settings.pipelineMode)).toString());
    }
    else if (m_settings.contains(QStringLiteral("streaming/enabled")))
    {
        settings.pipelineMode = m_settings.value(QStringLiteral("streaming/enabled"), false).toBool()
            ? PipelineMode::StreamingTranscriptAuthority
            : PipelineMode::LegacyBatch;
    }
    const QString envPipelineMode = envString("LIVEGAME_PIPELINE_MODE");
    if (!envPipelineMode.isEmpty())
    {
        settings.pipelineMode = pipelineModeFromString(envPipelineMode);
    }
    settings.audioInputMode = audioInputModeFromString(
        m_settings.value(QStringLiteral("audio/input_mode"),
                         audioInputModeStorageValue(settings.audioInputMode)).toString());
    settings.realtimeEndpointBase =
        m_settings.value(QStringLiteral("openai/realtimeEndpointBase"), settings.realtimeEndpointBase).toString().trimmed();
    if (settings.realtimeEndpointBase.isEmpty())
    {
        settings.realtimeEndpointBase = QStringLiteral("wss://api.openai.com/v1/realtime");
    }
    const QString envRealtimeEndpoint = envString("LIVEGAME_REALTIME_ENDPOINT_BASE");
    if (!envRealtimeEndpoint.isEmpty())
    {
        settings.realtimeEndpointBase = envRealtimeEndpoint;
    }
    settings.realtimeConnectionModel =
        m_settings.value(QStringLiteral("openai/realtimeConnectionModel"), settings.realtimeConnectionModel).toString().trimmed();
    if (settings.realtimeConnectionModel.isEmpty())
    {
        settings.realtimeConnectionModel = QStringLiteral("gpt-realtime");
    }
    const QString envConnectionModel = envString("LIVEGAME_REALTIME_CONNECTION_MODEL");
    if (!envConnectionModel.isEmpty())
    {
        settings.realtimeConnectionModel = envConnectionModel;
    }
    settings.realtimeTranscriptionModel =
        m_settings.value(QStringLiteral("openai/realtimeTranscriptionModel"), settings.realtimeTranscriptionModel).toString().trimmed();
    if (settings.realtimeTranscriptionModel.isEmpty())
    {
        settings.realtimeTranscriptionModel = QStringLiteral("gpt-realtime-whisper");
    }
    const QString envRealtimeModel = envString("LIVEGAME_REALTIME_STT_MODEL");
    if (!envRealtimeModel.isEmpty())
    {
        settings.realtimeTranscriptionModel = envRealtimeModel;
    }
    settings.realtimeTranscriptionLanguage =
        m_settings.value(QStringLiteral("openai/realtimeTranscriptionLanguage"), settings.realtimeTranscriptionLanguage).toString().trimmed();
    if (settings.realtimeTranscriptionLanguage.isEmpty())
    {
        settings.realtimeTranscriptionLanguage = QStringLiteral("en");
    }
    const QString envRealtimeLanguage = envString("LIVEGAME_REALTIME_STT_LANGUAGE");
    if (!envRealtimeLanguage.isEmpty())
    {
        settings.realtimeTranscriptionLanguage = envRealtimeLanguage;
    }
    settings.streamingChunkMs = boundedIntSetting(m_settings, QStringLiteral("streaming/chunkMs"), settings.streamingChunkMs, 40, 200);
    settings.streamingChunkMs = envBoundedInt("LIVEGAME_STREAMING_CHUNK_MS", settings.streamingChunkMs, 40, 200);
    settings.streamingServerVadThreshold =
        qBound(0.05, m_settings.value(QStringLiteral("streaming/serverVadThreshold"), settings.streamingServerVadThreshold).toDouble(), 0.95);
    settings.streamingServerVadPrefixPaddingMs = boundedIntSetting(m_settings,
                                                                    QStringLiteral("streaming/serverVadPrefixPaddingMs"),
                                                                    settings.streamingServerVadPrefixPaddingMs,
                                                                    0,
                                                                    1000);
    settings.streamingServerVadSilenceDurationMs = boundedIntSetting(m_settings,
                                                                     QStringLiteral("streaming/serverVadSilenceDurationMs"),
                                                                     settings.streamingServerVadSilenceDurationMs,
                                                                     200,
                                                                     1200);
    settings.streamingTranslationEnabled =
        m_settings.value(QStringLiteral("streamingTranslation/enabled"), settings.streamingTranslationEnabled).toBool();
    settings.streamingTranslationPreviewDebounceMs =
        boundedIntSetting(m_settings, QStringLiteral("streamingTranslation/previewDebounceMs"), settings.streamingTranslationPreviewDebounceMs, 80, 500);
    settings.streamingTranslationPreviewDebounceMs =
        envBoundedInt("LIVEGAME_STREAMING_TRANSLATION_PREVIEW_DEBOUNCE_MS", settings.streamingTranslationPreviewDebounceMs, 80, 500);
    settings.streamingTranslationMinStableChars =
        boundedIntSetting(m_settings, QStringLiteral("streamingTranslation/minStableChars"), settings.streamingTranslationMinStableChars, 6, 80);
    settings.streamingTranslationMinStableChars =
        envBoundedInt("LIVEGAME_STREAMING_TRANSLATION_MIN_STABLE_CHARS", settings.streamingTranslationMinStableChars, 6, 80);
    settings.streamingTranslationMinStableWords =
        boundedIntSetting(m_settings, QStringLiteral("streamingTranslation/minStableWords"), settings.streamingTranslationMinStableWords, 1, 12);
    settings.streamingTranslationMinStableWords =
        envBoundedInt("LIVEGAME_STREAMING_TRANSLATION_MIN_STABLE_WORDS", settings.streamingTranslationMinStableWords, 1, 12);
    settings.streamingTranslationStabilityRepeats =
        boundedIntSetting(m_settings, QStringLiteral("streamingTranslation/stabilityRepeats"), settings.streamingTranslationStabilityRepeats, 1, 5);
    settings.streamingTranslationStabilityRepeats =
        envBoundedInt("LIVEGAME_STREAMING_TRANSLATION_STABILITY_REPEATS", settings.streamingTranslationStabilityRepeats, 1, 5);
    settings.streamingTranslationFinalTimeoutMs =
        boundedIntSetting(m_settings, QStringLiteral("streamingTranslation/finalTimeoutMs"), settings.streamingTranslationFinalTimeoutMs, 2000, 20000);
    settings.streamingTranslationModel =
        m_settings.value(QStringLiteral("streamingTranslation/model"), settings.translationModel).toString().trimmed();
    if (settings.streamingTranslationModel.isEmpty())
    {
        settings.streamingTranslationModel = settings.translationModel;
    }
    const QString envStreamingTranslationModel = envString("LIVEGAME_STREAMING_TRANSLATION_MODEL");
    if (!envStreamingTranslationModel.isEmpty())
    {
        settings.streamingTranslationModel = envStreamingTranslationModel;
    }
    settings.streamingOverlayEnabled =
        m_settings.value(QStringLiteral("streamingOverlay/enabled"), settings.streamingOverlayEnabled).toBool();
    settings.streamingOverlayMinPreviewDwellMs =
        boundedIntSetting(m_settings, QStringLiteral("streamingOverlay/minPreviewDwellMs"), settings.streamingOverlayMinPreviewDwellMs, 300, 2000);
    settings.streamingOverlayMinPreviewDwellMs =
        envBoundedInt("LIVEGAME_STREAMING_OVERLAY_MIN_PREVIEW_DWELL_MS", settings.streamingOverlayMinPreviewDwellMs, 300, 2000);
    settings.streamingOverlayMinFinalDwellMs =
        boundedIntSetting(m_settings, QStringLiteral("streamingOverlay/minFinalDwellMs"), settings.streamingOverlayMinFinalDwellMs, 800, 4000);
    settings.streamingOverlayMinFinalDwellMs =
        envBoundedInt("LIVEGAME_STREAMING_OVERLAY_MIN_FINAL_DWELL_MS", settings.streamingOverlayMinFinalDwellMs, 800, 4000);
    settings.streamingOverlayMaxFinalDwellMs =
        boundedIntSetting(m_settings, QStringLiteral("streamingOverlay/maxFinalDwellMs"), settings.streamingOverlayMaxFinalDwellMs, 2000, 8000);
    settings.streamingOverlayMaxFinalDwellMs =
        envBoundedInt("LIVEGAME_STREAMING_OVERLAY_MAX_FINAL_DWELL_MS", settings.streamingOverlayMaxFinalDwellMs, 2000, 8000);
    settings.streamingOverlayReplacePreviewWithFinal =
        m_settings.value(QStringLiteral("streamingOverlay/replacePreviewWithFinal"), settings.streamingOverlayReplacePreviewWithFinal).toBool();
    settings.visualTextEnabled =
        m_settings.value(QStringLiteral("visualText/enabled"), settings.visualTextEnabled).toBool();
    settings.overlayWidgetsBetaEnabled =
        m_settings.value(QStringLiteral("features/overlay_widgets_beta"), settings.overlayWidgetsBetaEnabled).toBool();
    settings.overlayWidgetsBetaEnabled =
        settings.overlayWidgetsBetaEnabled || envFlagEnabled("LIVEGAME_ENABLE_OVERLAY_WIDGETS_BETA");
    settings.overlayWidgetsBetaSubtitleEnabled =
        m_settings.value(QStringLiteral("features/overlay_widgets_beta_subtitle"), settings.overlayWidgetsBetaSubtitleEnabled).toBool();
    settings.overlayWidgetsBetaSubtitleEnabled =
        settings.overlayWidgetsBetaSubtitleEnabled || envFlagEnabled("LIVEGAME_ENABLE_OVERLAY_WIDGETS_BETA_SUBTITLE");
    settings.overlayWidgetsBetaFeedMiniEnabled =
        m_settings.value(QStringLiteral("features/overlay_widgets_beta_feed_mini"), settings.overlayWidgetsBetaFeedMiniEnabled).toBool();
    settings.overlayWidgetsBetaFeedMiniEnabled =
        settings.overlayWidgetsBetaFeedMiniEnabled || envFlagEnabled("LIVEGAME_ENABLE_OVERLAY_WIDGETS_BETA_FEED_MINI");
    settings.overlayWidgetsBetaQuestAssistEnabled =
        m_settings.value(QStringLiteral("features/overlay_widgets_beta_quest_assist"), settings.overlayWidgetsBetaQuestAssistEnabled).toBool();
    settings.overlayWidgetsBetaQuestAssistEnabled =
        settings.overlayWidgetsBetaQuestAssistEnabled || envFlagEnabled("LIVEGAME_ENABLE_OVERLAY_WIDGETS_BETA_QUEST_ASSIST");
    settings.subtitleWidgetPublisherEnvFlag = envFlagEnabled("LIVEGAME_ENABLE_SUBTITLE_WIDGET_PUBLISHER");
    settings.subtitleWidgetPublisherFeature =
        m_settings.value(QStringLiteral("features/subtitle_widget_publisher"), false).toBool();
    settings.subtitleWidgetProductionEnablementEnvFlag =
        envFlagEnabled("LIVEGAME_ENABLE_SUBTITLE_WIDGET_PRODUCTION_ENABLEMENT");
    settings.subtitleWidgetProductionEnablementFeature =
        m_settings.value(QStringLiteral("features/subtitle_widget_production_enablement"), false).toBool();
    for (const CompanionFeatureFlag flag : allCompanionFeatureFlags())
    {
        setCompanionFeatureFlagValue(&settings.companionFeatureFlags,
                                     flag,
                                     m_settings.value(companionFeatureFlagStorageKey(flag), false).toBool());
    }
    settings.runtimeMemoryBeta = loadRuntimeMemoryBetaConfig();
    if (settings.runtimeMemoryBeta.configValid && settings.runtimeMemoryBeta.betaEnabled)
    {
        settings.companionFeatureFlags.translationFeed = settings.runtimeMemoryBeta.enableTranslationFeed;
        settings.companionFeatureFlags.userCorrections = settings.runtimeMemoryBeta.enableUserCorrections;
        settings.companionFeatureFlags.gameMemory = settings.runtimeMemoryBeta.enableGameMemory;
        settings.companionFeatureFlags.gameMemoryPromptContext = settings.runtimeMemoryBeta.enablePromptContext;
        settings.companionFeatureFlags.gameMemoryRuntimePipeline = settings.runtimeMemoryBeta.enableRuntimePipeline;
    }
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    settings.sttProviderMode = sttProviderModeFromString(
        m_settings.value(QStringLiteral("stt/provider"), sttProviderModeStorageValue(settings.sttProviderMode)).toString());
    const QString envProvider = envString("LIVEGAME_STT_PROVIDER");
    if (!envProvider.isEmpty())
    {
        settings.sttProviderMode = sttProviderModeFromString(envProvider);
    }
    settings.sttAllowBatchFallback =
        m_settings.value(QStringLiteral("stt/allow_batch_fallback"), settings.sttAllowBatchFallback).toBool();
    if (qEnvironmentVariableIsSet("LIVEGAME_STT_ALLOW_BATCH_FALLBACK"))
    {
        settings.sttAllowBatchFallback = envFlagEnabled("LIVEGAME_STT_ALLOW_BATCH_FALLBACK");
    }
    settings.realtimeSttModel = normalizedRealtimeSttModel(
        m_settings.value(QStringLiteral("stt/realtime_model"), settings.realtimeSttModel).toString());
    const QString envLegacyRealtimeModel = envString("LIVEGAME_REALTIME_STT_MODEL");
    if (!envLegacyRealtimeModel.isEmpty())
    {
        settings.realtimeSttModel = normalizedRealtimeSttModel(envLegacyRealtimeModel);
    }
    settings.realtimeVadThreshold =
        qBound(0.05, m_settings.value(QStringLiteral("stt/realtime_vad_threshold"), settings.realtimeVadThreshold).toDouble(), 0.95);
    settings.realtimeVadPrefixPaddingMs = boundedIntSetting(m_settings,
                                                            QStringLiteral("stt/realtime_vad_prefix_padding_ms"),
                                                            settings.realtimeVadPrefixPaddingMs,
                                                            0,
                                                            1000);
    settings.realtimeVadSilenceMs = boundedIntSetting(m_settings,
                                                      QStringLiteral("stt/realtime_vad_silence_ms"),
                                                      settings.realtimeVadSilenceMs,
                                                      200,
                                                      1200);
    settings.realtimeNoiseReduction =
        m_settings.value(QStringLiteral("stt/realtime_noise_reduction"), settings.realtimeNoiseReduction).toString().trimmed();
    settings.realtimeAudioChunkMs = boundedIntSetting(m_settings,
                                                      QStringLiteral("stt/realtime_audio_chunk_ms"),
                                                      settings.realtimeAudioChunkMs,
                                                      20,
                                                      60);
#else
    settings.sttProviderMode = SttProviderMode::Batch;
#endif
    settings.sttModel = normalizedSttModel(m_settings.value(QStringLiteral("models/stt"), settings.sttModel).toString());
    settings.translationModel = normalizedTranslationModel(m_settings.value(QStringLiteral("models/translation"), settings.translationModel).toString());
    if (!m_settings.contains(QStringLiteral("streamingTranslation/model"))
        && !qEnvironmentVariableIsSet("LIVEGAME_STREAMING_TRANSLATION_MODEL"))
    {
        settings.streamingTranslationModel = settings.translationModel;
    }
    settings.arabicRefinementModel = normalizedRefinementModel(
        m_settings.value(QStringLiteral("models/arabic_refinement"), settings.arabicRefinementModel).toString());
    settings.enableDiarization = m_settings.value(QStringLiteral("stt/enable_diarization"), settings.enableDiarization).toBool();
    settings.enableDiarizedTranscription =
        m_settings.value(QStringLiteral("stt/enable_diarized_transcription"),
                         settings.enableDiarizedTranscription || settings.enableDiarization).toBool();
    settings.enableDiarization = settings.enableDiarization || settings.enableDiarizedTranscription;
    settings.diarizationModel = m_settings.value(QStringLiteral("stt/diarization_model"), settings.diarizationModel).toString();
    settings.diarizationResponseFormat = m_settings.value(QStringLiteral("stt/diarization_response_format"), settings.diarizationResponseFormat).toString();
    settings.enableKnownSpeakerReferences =
        m_settings.value(QStringLiteral("speaker/enable_known_speaker_references"), settings.enableKnownSpeakerReferences).toBool();
    settings.enableVisualSpeakerNameAnchor =
        m_settings.value(QStringLiteral("speaker/enable_visual_speaker_name_anchor"), settings.enableVisualSpeakerNameAnchor).toBool();
    settings.enableCharacterNameResolver =
        m_settings.value(QStringLiteral("speaker/enable_character_name_resolver"), settings.enableCharacterNameResolver).toBool();
    Q_UNUSED(m_settings.value(QStringLiteral("speaker/show_unknown_speaker_labels_in_overlay"), false));
    settings.showUnknownSpeakerLabelsInOverlay = false;
    settings.approvedFallbackMode =
        m_settings.value(QStringLiteral("models/approved_fallback_mode"), settings.approvedFallbackMode).toBool();
    settings.targetLanguage = m_settings.value(QStringLiteral("translation/target_language"), settings.targetLanguage).toString();
    settings.overlayFontSize = m_settings.value(QStringLiteral("overlay/font_size"), settings.overlayFontSize).toInt();
    settings.overlayWidth = m_settings.value(QStringLiteral("overlay/width"), settings.overlayWidth).toInt();
    settings.overlayPosition = m_settings.value(QStringLiteral("overlay/position"), settings.overlayPosition).toString();
    settings.overlayVisibleMs = m_settings.value(QStringLiteral("overlay/visible_ms"), settings.overlayVisibleMs).toInt();
    settings.overlayThemeId = m_settings.value(QStringLiteral("overlay/theme_id"), settings.overlayThemeId).toString();
    settings.overlaySizePreset = m_settings.value(QStringLiteral("overlay/size_preset"), settings.overlaySizePreset).toString();
    settings.overlayThemeBackgroundColor = readColorSetting(m_settings, QStringLiteral("overlay/theme_background_color"));
    settings.overlayThemeBorderColor = readColorSetting(m_settings, QStringLiteral("overlay/theme_border_color"));
    settings.overlayThemeTextColor = readColorSetting(m_settings, QStringLiteral("overlay/theme_text_color"));
    settings.overlayThemeOrnamentColor = readColorSetting(m_settings, QStringLiteral("overlay/theme_ornament_color"));
    settings.overlayThemeAccentColor = readColorSetting(m_settings, QStringLiteral("overlay/theme_accent_color"));
    settings.overlayThemeOpacity = m_settings.value(QStringLiteral("overlay/theme_opacity"), settings.overlayThemeOpacity).toDouble();
    settings.overlayThemeCornerRadius =
        m_settings.value(QStringLiteral("overlay/theme_corner_radius"), settings.overlayThemeCornerRadius).toInt();
    settings.overlayThemeBorderWidth =
        m_settings.value(QStringLiteral("overlay/theme_border_width"), settings.overlayThemeBorderWidth).toInt();
    settings.overlayThemeOrnamentDensity =
        m_settings.value(QStringLiteral("overlay/theme_ornament_density"), settings.overlayThemeOrnamentDensity).toInt();
    settings.overlayThemeShowDecorations =
        m_settings.value(QStringLiteral("overlay/theme_show_decorations"), settings.overlayThemeShowDecorations).toBool();
    settings.overlayThemeCompactPadding =
        m_settings.value(QStringLiteral("overlay/theme_compact_padding"), settings.overlayThemeCompactPadding).toBool();
    settings.progressivePreviewEnabled =
        m_settings.value(QStringLiteral("translation/progressive_preview_enabled"),
                         settings.progressivePreviewEnabled).toBool();
    settings.arabicRefinementEnabled = m_settings.value(QStringLiteral("translation/arabic_refinement_enabled"), settings.arabicRefinementEnabled).toBool();
    settings.arabicRefinementTimeoutMs = boundedIntSetting(m_settings,
                                                           QStringLiteral("translation/arabic_refinement_timeout_ms"),
                                                           settings.arabicRefinementTimeoutMs,
                                                           1200,
                                                           8000);
    settings.terminologyEnabled = m_settings.value(QStringLiteral("translation/terminology_enabled"), settings.terminologyEnabled).toBool();
    settings.terminologyPath = m_settings.value(QStringLiteral("translation/terminology_path"), settings.terminologyPath).toString();
    settings.voiceStartThreshold = m_settings.value(QStringLiteral("vad/start_threshold"), settings.voiceStartThreshold).toDouble();
    settings.voiceContinueThreshold = m_settings.value(QStringLiteral("vad/continue_threshold"), settings.voiceContinueThreshold).toDouble();
    settings.preRollMs = m_settings.value(QStringLiteral("vad/pre_roll_ms"), settings.preRollMs).toInt();
    settings.trailingSilenceMs = m_settings.value(QStringLiteral("vad/trailing_silence_ms"), settings.trailingSilenceMs).toInt();
    settings.minSpeechMs = m_settings.value(QStringLiteral("vad/min_speech_ms"), settings.minSpeechMs).toInt();
    settings.maxSegmentMs = m_settings.value(QStringLiteral("vad/max_segment_ms"), settings.maxSegmentMs).toInt();
    settings.minSegmentMs = m_settings.value(QStringLiteral("vad/min_segment_ms"), settings.minSegmentMs).toInt();
    settings.rollingWindowMs = boundedIntSetting(m_settings, QStringLiteral("rolling/window_ms"), settings.rollingWindowMs, 1600, 6000);
    settings.rollingInterimCadenceMs = boundedIntSetting(m_settings, QStringLiteral("rolling/interim_cadence_ms"), settings.rollingInterimCadenceMs, 500, 2000);
    settings.rollingStartupCadenceMs = boundedIntSetting(m_settings, QStringLiteral("rolling/startup_cadence_ms"), settings.rollingStartupCadenceMs, 350, 1500);
    settings.rollingFinalSilenceMs = boundedIntSetting(m_settings, QStringLiteral("rolling/final_silence_ms"), settings.rollingFinalSilenceMs, 350, 1200);
    settings.rollingSoftPauseExtensionMs = boundedIntSetting(m_settings, QStringLiteral("rolling/soft_pause_extension_ms"), settings.rollingSoftPauseExtensionMs, 0, 500);
    settings.rollingMinimumVoiceMs = boundedIntSetting(m_settings, QStringLiteral("rolling/minimum_voice_ms"), settings.rollingMinimumVoiceMs, 180, 900);
    settings.productPreferences.experienceMode = experienceModeFromString(
        m_settings.value(QStringLiteral("product/experience_mode"),
                         experienceModeStorageValue(settings.productPreferences.experienceMode)).toString());
    settings.productPreferences.dialoguePolish = dialoguePolishFromString(
        m_settings.value(QStringLiteral("product/dialogue_polish"),
                         dialoguePolishStorageValue(settings.productPreferences.dialoguePolish)).toString());
    settings.productPreferences.contextStrength = contextStrengthFromString(
        m_settings.value(QStringLiteral("product/context_strength"),
                         contextStrengthStorageValue(settings.productPreferences.contextStrength)).toString());
    settings.productPreferences.terminologyPriority = terminologyPriorityFromString(
        m_settings.value(QStringLiteral("product/terminology_priority"),
                         terminologyPriorityStorageValue(settings.productPreferences.terminologyPriority)).toString());
    settings.productPreferences.launchGuidanceSeen =
        m_settings.value(QStringLiteral("product/launch_guidance_seen"),
                         settings.productPreferences.launchGuidanceSeen).toBool();
    settings.productPreferences = normalizedProductPreferences(settings.productPreferences);

    return settings;
}

void ConfigManager::saveSettings(const AppSettings &settings)
{
    m_settings.remove(QStringLiteral("auth/gemini_api_key"));
    m_settings.setValue(QStringLiteral("pipeline/mode"), pipelineModeStorageValue(settings.pipelineMode));
    m_settings.setValue(QStringLiteral("audio/input_mode"), audioInputModeStorageValue(settings.audioInputMode));
    m_settings.setValue(QStringLiteral("openai/realtimeEndpointBase"),
                        settings.realtimeEndpointBase.trimmed().isEmpty()
                            ? QStringLiteral("wss://api.openai.com/v1/realtime")
                            : settings.realtimeEndpointBase.trimmed());
    m_settings.setValue(QStringLiteral("openai/realtimeConnectionModel"),
                        settings.realtimeConnectionModel.trimmed().isEmpty()
                            ? QStringLiteral("gpt-realtime")
                            : settings.realtimeConnectionModel.trimmed());
    m_settings.setValue(QStringLiteral("openai/realtimeTranscriptionModel"),
                        settings.realtimeTranscriptionModel.trimmed().isEmpty()
                            ? QStringLiteral("gpt-realtime-whisper")
                            : settings.realtimeTranscriptionModel.trimmed());
    m_settings.setValue(QStringLiteral("openai/realtimeTranscriptionLanguage"),
                        settings.realtimeTranscriptionLanguage.trimmed().isEmpty()
                            ? QStringLiteral("en")
                            : settings.realtimeTranscriptionLanguage.trimmed());
    m_settings.setValue(QStringLiteral("streaming/chunkMs"), qBound(40, settings.streamingChunkMs, 200));
    m_settings.setValue(QStringLiteral("streaming/serverVadThreshold"),
                        qBound(0.05, settings.streamingServerVadThreshold, 0.95));
    m_settings.setValue(QStringLiteral("streaming/serverVadPrefixPaddingMs"),
                        qBound(0, settings.streamingServerVadPrefixPaddingMs, 1000));
    m_settings.setValue(QStringLiteral("streaming/serverVadSilenceDurationMs"),
                        qBound(200, settings.streamingServerVadSilenceDurationMs, 1200));
    m_settings.setValue(QStringLiteral("streamingTranslation/enabled"), settings.streamingTranslationEnabled);
    m_settings.setValue(QStringLiteral("streamingTranslation/previewDebounceMs"),
                        qBound(80, settings.streamingTranslationPreviewDebounceMs, 500));
    m_settings.setValue(QStringLiteral("streamingTranslation/minStableChars"),
                        qBound(6, settings.streamingTranslationMinStableChars, 80));
    m_settings.setValue(QStringLiteral("streamingTranslation/minStableWords"),
                        qBound(1, settings.streamingTranslationMinStableWords, 12));
    m_settings.setValue(QStringLiteral("streamingTranslation/stabilityRepeats"),
                        qBound(1, settings.streamingTranslationStabilityRepeats, 5));
    m_settings.setValue(QStringLiteral("streamingTranslation/finalTimeoutMs"),
                        qBound(2000, settings.streamingTranslationFinalTimeoutMs, 20000));
    m_settings.setValue(QStringLiteral("streamingTranslation/model"),
                        settings.streamingTranslationModel.trimmed().isEmpty()
                            ? settings.translationModel
                            : settings.streamingTranslationModel.trimmed());
    m_settings.setValue(QStringLiteral("streamingOverlay/enabled"), settings.streamingOverlayEnabled);
    m_settings.setValue(QStringLiteral("streamingOverlay/minPreviewDwellMs"),
                        qBound(300, settings.streamingOverlayMinPreviewDwellMs, 2000));
    m_settings.setValue(QStringLiteral("streamingOverlay/minFinalDwellMs"),
                        qBound(800, settings.streamingOverlayMinFinalDwellMs, 4000));
    m_settings.setValue(QStringLiteral("streamingOverlay/maxFinalDwellMs"),
                        qBound(2000, settings.streamingOverlayMaxFinalDwellMs, 8000));
    m_settings.setValue(QStringLiteral("streamingOverlay/replacePreviewWithFinal"),
                        settings.streamingOverlayReplacePreviewWithFinal);
    m_settings.setValue(QStringLiteral("visualText/enabled"), settings.visualTextEnabled);
    m_settings.setValue(QStringLiteral("features/overlay_widgets_beta"), settings.overlayWidgetsBetaEnabled);
    m_settings.setValue(QStringLiteral("features/overlay_widgets_beta_subtitle"), settings.overlayWidgetsBetaSubtitleEnabled);
    m_settings.setValue(QStringLiteral("features/overlay_widgets_beta_feed_mini"), settings.overlayWidgetsBetaFeedMiniEnabled);
    m_settings.setValue(QStringLiteral("features/overlay_widgets_beta_quest_assist"), settings.overlayWidgetsBetaQuestAssistEnabled);
    for (const CompanionFeatureFlag flag : allCompanionFeatureFlags())
    {
        m_settings.setValue(companionFeatureFlagStorageKey(flag),
                            companionFeatureFlagValue(settings.companionFeatureFlags, flag));
    }
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    m_settings.setValue(QStringLiteral("stt/provider"), sttProviderModeStorageValue(settings.sttProviderMode));
    m_settings.setValue(QStringLiteral("stt/allow_batch_fallback"), settings.sttAllowBatchFallback);
    m_settings.setValue(QStringLiteral("stt/realtime_model"), normalizedRealtimeSttModel(settings.realtimeSttModel));
    m_settings.setValue(QStringLiteral("stt/realtime_vad_threshold"), qBound(0.05, settings.realtimeVadThreshold, 0.95));
    m_settings.setValue(QStringLiteral("stt/realtime_vad_prefix_padding_ms"),
                        qBound(0, settings.realtimeVadPrefixPaddingMs, 1000));
    m_settings.setValue(QStringLiteral("stt/realtime_vad_silence_ms"), qBound(200, settings.realtimeVadSilenceMs, 1200));
    m_settings.setValue(QStringLiteral("stt/realtime_noise_reduction"), settings.realtimeNoiseReduction);
    m_settings.setValue(QStringLiteral("stt/realtime_audio_chunk_ms"), qBound(20, settings.realtimeAudioChunkMs, 60));
#else
    m_settings.remove(QStringLiteral("stt/provider"));
    m_settings.remove(QStringLiteral("stt/allow_batch_fallback"));
    m_settings.remove(QStringLiteral("stt/realtime_model"));
    m_settings.remove(QStringLiteral("stt/realtime_vad_threshold"));
    m_settings.remove(QStringLiteral("stt/realtime_vad_prefix_padding_ms"));
    m_settings.remove(QStringLiteral("stt/realtime_vad_silence_ms"));
    m_settings.remove(QStringLiteral("stt/realtime_noise_reduction"));
    m_settings.remove(QStringLiteral("stt/realtime_audio_chunk_ms"));
#endif
    m_settings.setValue(QStringLiteral("models/stt"), normalizedSttModel(settings.sttModel));
    m_settings.setValue(QStringLiteral("models/translation"), normalizedTranslationModel(settings.translationModel));
    m_settings.setValue(QStringLiteral("models/arabic_refinement"), normalizedRefinementModel(settings.arabicRefinementModel));
    m_settings.setValue(QStringLiteral("stt/enable_diarization"), settings.enableDiarization);
    m_settings.setValue(QStringLiteral("stt/enable_diarized_transcription"),
                        settings.enableDiarizedTranscription || settings.enableDiarization);
    m_settings.setValue(QStringLiteral("stt/diarization_model"), settings.diarizationModel);
    m_settings.setValue(QStringLiteral("stt/diarization_response_format"), settings.diarizationResponseFormat);
    m_settings.setValue(QStringLiteral("speaker/enable_known_speaker_references"), settings.enableKnownSpeakerReferences);
    m_settings.setValue(QStringLiteral("speaker/enable_visual_speaker_name_anchor"), settings.enableVisualSpeakerNameAnchor);
    m_settings.setValue(QStringLiteral("speaker/enable_character_name_resolver"), settings.enableCharacterNameResolver);
    m_settings.setValue(QStringLiteral("speaker/show_unknown_speaker_labels_in_overlay"), false);
    m_settings.setValue(QStringLiteral("models/approved_fallback_mode"), settings.approvedFallbackMode);
    m_settings.setValue(QStringLiteral("translation/target_language"), settings.targetLanguage);
    m_settings.setValue(QStringLiteral("overlay/font_size"), settings.overlayFontSize);
    m_settings.setValue(QStringLiteral("overlay/width"), settings.overlayWidth);
    m_settings.setValue(QStringLiteral("overlay/position"), settings.overlayPosition);
    m_settings.setValue(QStringLiteral("overlay/visible_ms"), settings.overlayVisibleMs);
    m_settings.setValue(QStringLiteral("overlay/theme_id"), settings.overlayThemeId);
    m_settings.setValue(QStringLiteral("overlay/size_preset"), settings.overlaySizePreset);
    writeColorSetting(m_settings, QStringLiteral("overlay/theme_background_color"), settings.overlayThemeBackgroundColor);
    writeColorSetting(m_settings, QStringLiteral("overlay/theme_border_color"), settings.overlayThemeBorderColor);
    writeColorSetting(m_settings, QStringLiteral("overlay/theme_text_color"), settings.overlayThemeTextColor);
    writeColorSetting(m_settings, QStringLiteral("overlay/theme_ornament_color"), settings.overlayThemeOrnamentColor);
    writeColorSetting(m_settings, QStringLiteral("overlay/theme_accent_color"), settings.overlayThemeAccentColor);
    m_settings.setValue(QStringLiteral("overlay/theme_opacity"), settings.overlayThemeOpacity);
    m_settings.setValue(QStringLiteral("overlay/theme_corner_radius"), settings.overlayThemeCornerRadius);
    m_settings.setValue(QStringLiteral("overlay/theme_border_width"), settings.overlayThemeBorderWidth);
    m_settings.setValue(QStringLiteral("overlay/theme_ornament_density"), settings.overlayThemeOrnamentDensity);
    m_settings.setValue(QStringLiteral("overlay/theme_show_decorations"), settings.overlayThemeShowDecorations);
    m_settings.setValue(QStringLiteral("overlay/theme_compact_padding"), settings.overlayThemeCompactPadding);
    m_settings.setValue(QStringLiteral("translation/progressive_preview_enabled"), settings.progressivePreviewEnabled);
    m_settings.setValue(QStringLiteral("translation/arabic_refinement_enabled"), settings.arabicRefinementEnabled);
    m_settings.setValue(QStringLiteral("translation/arabic_refinement_timeout_ms"),
                        qBound(1200, settings.arabicRefinementTimeoutMs, 8000));
    m_settings.setValue(QStringLiteral("translation/terminology_enabled"), settings.terminologyEnabled);
    m_settings.setValue(QStringLiteral("translation/terminology_path"), settings.terminologyPath);
    m_settings.setValue(QStringLiteral("vad/start_threshold"), settings.voiceStartThreshold);
    m_settings.setValue(QStringLiteral("vad/continue_threshold"), settings.voiceContinueThreshold);
    m_settings.setValue(QStringLiteral("vad/pre_roll_ms"), settings.preRollMs);
    m_settings.setValue(QStringLiteral("vad/trailing_silence_ms"), settings.trailingSilenceMs);
    m_settings.setValue(QStringLiteral("vad/min_speech_ms"), settings.minSpeechMs);
    m_settings.setValue(QStringLiteral("vad/max_segment_ms"), settings.maxSegmentMs);
    m_settings.setValue(QStringLiteral("vad/min_segment_ms"), settings.minSegmentMs);
    m_settings.setValue(QStringLiteral("rolling/window_ms"), qBound(1600, settings.rollingWindowMs, 6000));
    m_settings.setValue(QStringLiteral("rolling/interim_cadence_ms"), qBound(500, settings.rollingInterimCadenceMs, 2000));
    m_settings.setValue(QStringLiteral("rolling/startup_cadence_ms"), qBound(350, settings.rollingStartupCadenceMs, 1500));
    m_settings.setValue(QStringLiteral("rolling/final_silence_ms"), qBound(350, settings.rollingFinalSilenceMs, 1200));
    m_settings.setValue(QStringLiteral("rolling/soft_pause_extension_ms"), qBound(0, settings.rollingSoftPauseExtensionMs, 500));
    m_settings.setValue(QStringLiteral("rolling/minimum_voice_ms"), qBound(180, settings.rollingMinimumVoiceMs, 900));
    m_settings.setValue(QStringLiteral("product/experience_mode"),
                        experienceModeStorageValue(settings.productPreferences.experienceMode));
    m_settings.setValue(QStringLiteral("product/dialogue_polish"),
                        dialoguePolishStorageValue(settings.productPreferences.dialoguePolish));
    m_settings.setValue(QStringLiteral("product/context_strength"),
                        contextStrengthStorageValue(settings.productPreferences.contextStrength));
    m_settings.setValue(QStringLiteral("product/terminology_priority"),
                        terminologyPriorityStorageValue(settings.productPreferences.terminologyPriority));
    m_settings.setValue(QStringLiteral("product/launch_guidance_seen"),
                        settings.productPreferences.launchGuidanceSeen);
    m_settings.sync();
}

QString ConfigManager::resolvedOpenAiApiKey() const
{
    return QString::fromUtf8(qgetenv("OPENAI_API_KEY")).trimmed();
}

QString ConfigManager::resolvedOpenAiRefineApiKey() const
{
    return QString::fromUtf8(qgetenv("OPENAI_REFINE_API_KEY")).trimmed();
}
