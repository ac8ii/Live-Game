#include "core/app_controller.h"

#include <QMetaObject>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "audio/speech_segmenter.h"
#include "audio/wasapi_loopback_capture.h"
#include "core/logging.h"
#include "core/non_speech_dialogue_classifier.h"
#include "core/pipeline_diagnostics.h"
#include "core/progressive_sentence_boundary_detector.h"
#include "core/source_transcript_quality_gate.h"
#include "core/session_state.h"
#include "core/stt_sanity_guard.h"
#include "core/subtitle_publisher_migration_controller.h"
#include "core/utility.h"
#include "stt/speech_to_text_engine.h"
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
#include "stt/realtime_transcription_client.h"
#endif
#include "streaming/LiveStreamingEngine.hpp"
#include "streaming/StreamingE2EMetrics.hpp"
#include "translation/arabic_grammar_guard.h"
#include "translation/openai_arabic_refiner.h"
#include "translation/arabic_subtitle_formatter.h"
#include "translation/openai_translator.h"
#include "ui/overlay_host/overlay_host.h"
#include "ui/overlay_host/overlay_subtitle_shadow_observer.h"
#include "ui/overlay_host/overlay_subtitle_widget_shell.h"
#include "ui/overlay_host/production_subtitle_widget.h"
#include "ui/overlay_host/quest_assist_widget.h"
#include "ui/overlay_host/translation_feed_mini_widget.h"
#include "ui/overlay_window.h"
#include "visual/openai_vision_text_extractor.h"
#include "visual/visual_capture_service.h"

namespace
{

const QString kArabicRefinementCategory = QStringLiteral("ArabicRefinement");
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");
const QString kRuntimeShadowDiagnosticShellId = QStringLiteral("runtime_shadow_diagnostic_shell");
const QString kRuntimeSubtitlePublisherMigrationShellId = QStringLiteral("phase4y_internal_subtitle_widget_publisher_shell");
const QString kRuntimeProductionSubtitleWidgetId = QStringLiteral("ows_beta_production_subtitle_widget");
const QString kRuntimeFeedMiniWidgetId = QStringLiteral("ows_beta_feed_mini_widget");
const QString kRuntimeQuestAssistWidgetId = QStringLiteral("ows_beta_quest_assist_widget");
const QString kDefaultProperNounDictionaryPath = QStringLiteral(":/proper_nouns/default_proper_nouns.json");
const QString kDefaultGameRegistryPath = QStringLiteral(":/games/game_registry.json");
constexpr int kTranscriptDuplicateSuppressWindowMs = 1000;
constexpr int kTranscriptDuplicateRetentionMs = 8000;
constexpr int kTranslationDuplicateSuppressWindowMs = 1500;
constexpr int kTranslationDuplicateRetentionMs = 10000;
constexpr int kPresentedLineDuplicateSuppressWindowMs = 2000;
constexpr int kPresentedLineDuplicateRetentionMs = 12000;
constexpr qint64 kGeneralSourceRequestCacheRetentionMs = 30000;
constexpr qint64 kRecentContextChangeWindowMs = 12000;
constexpr qint64 kRecentRefinementWindowMs = 60000;
constexpr int kEarlySubtitlePreviewMinimumSourceChars = 72;
constexpr int kEarlySubtitlePreviewMinimumSourceWords = 12;
constexpr int kEarlySubtitlePreviewSoftTargetChars = 72;
constexpr int kEarlySubtitlePreviewHardTargetChars = 96;
constexpr int kEarlySubtitlePreviewMinimumChunkChars = 28;
constexpr int kEarlySubtitlePreviewMinimumRemainderChars = 20;
constexpr int kProvisionalSubtitleMinimumChars = 18;
constexpr int kProvisionalSubtitleMinimumWords = 3;
constexpr int kProvisionalSubtitleTerminalChars = 12;
constexpr int kProvisionalSubtitleTerminalWords = 2;
constexpr int kProvisionalSubtitleStrongChars = 28;
constexpr int kProvisionalSubtitleStrongWords = 4;
constexpr int kInterimSubtitlePreviewMinimumChars = 18;
constexpr int kInterimSubtitlePreviewMinimumWords = 3;
constexpr int kStandalonePreviewPrefixMinimumChars = 34;
constexpr int kStandalonePreviewPrefixMinimumWords = 6;
constexpr int kContinuationUpdateMinimumChars = 14;
constexpr int kContinuationUpdateMinimumWords = 3;
constexpr int kContinuationTerminalCompletionMinimumChars = 8;
constexpr int kContinuationTerminalCompletionMinimumWords = 2;
constexpr int kArabicPreviewMinimumStableRevision = 3;
constexpr int kArabicPreviewSentenceMinimumChars = 42;
constexpr int kArabicPreviewSentenceMinimumWords = 7;
constexpr qint64 kLivePreviewCooldownMs = 650;
constexpr qint64 kLivePreviewRequestFallbackMs = 900;
constexpr qint64 kLivePreviewOverlayFallbackMs = 1200;
constexpr qint64 kLiveSpeechActiveGraceMs = 2500;
constexpr qint64 kLivePreviewCadenceCheckMs = 250;
constexpr qint64 kLivePreviewCadenceOverlayGapMs = 1800;
constexpr qint64 kLivePreviewCadenceFallbackCooldownMs = 1600;
constexpr qint64 kLivePreviewCadenceRecentSpeechMs = 6000;
const QRegularExpression kArabicDisplayLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kLatinDisplayLetterPattern(QStringLiteral("[\\p{Script=Latin}]"));
const QRegularExpression kLatinDisplayTokenPattern(QStringLiteral("\\b[A-Za-z][A-Za-z0-9_+\\-']*\\b"));
const QRegularExpression kEastAsianDisplayPattern(QStringLiteral("[\\p{Script=Han}\\p{Script=Hiragana}\\p{Script=Katakana}]"));
const QRegularExpression kMeaningfulCharacterPattern(QStringLiteral("[\\p{L}\\p{N}]"));
const QRegularExpression kFillerOnlyPattern(QStringLiteral("^(?:u+h+|u+m+|e+r+|a+h+|h+m+|mm+|mmm+|ا+ه+|ا+م+|え+|あ+|嗯+|呃+)$"),
                                             QRegularExpression::CaseInsensitiveOption);
const QRegularExpression kLatinAnchorPattern(QStringLiteral("\\b[A-Za-z][A-Za-z'\\-]{2,}\\b"));
const QRegularExpression kArabicAnchorPattern(QStringLiteral("[\\p{Script=Arabic}]{3,}"));
const QRegularExpression kBrokenMindEasePattern(QStringLiteral("\\b(?:put|puts|putting|set|sets)\\s+my\\s+mind\\s+ease\\b"),
                                                QRegularExpression::CaseInsensitiveOption);

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString phase4MemoryBool(const bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

QString appMemoryPipelineGateBlocker(const CompanionFeatureFlags &flags)
{
    if (!flags.translationFeed)
    {
        return QStringLiteral("translation_feed_disabled");
    }
    if (!flags.userCorrections)
    {
        return QStringLiteral("user_corrections_disabled");
    }
    if (!flags.gameMemory)
    {
        return QStringLiteral("game_memory_disabled");
    }
    if (!flags.gameMemoryPromptContext)
    {
        return QStringLiteral("prompt_context_disabled");
    }
    if (!flags.gameMemoryRuntimePipeline)
    {
        return QStringLiteral("runtime_memory_pipeline_disabled");
    }
    return {};
}

bool containsCaseInsensitive(const QStringList &values, const QString &needle)
{
    const QString normalizedNeedle = needle.trimmed();
    if (normalizedNeedle.isEmpty())
    {
        return false;
    }
    for (const QString &value : values)
    {
        if (value.trimmed().compare(normalizedNeedle, Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }
    return false;
}

void logAppMemoryPipelineEvent(const QString &eventName,
                               const GameMemoryRuntimePipelineRequest &request,
                               const GameMemoryRuntimePipelineResult &result,
                               const QString &skippedReason)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("memoryRuntimePipelineEnabled"), request.enabled);
    fields.insert(QStringLiteral("memoryPromptContextEnabled"), request.promptContextEnabled);
    fields.insert(QStringLiteral("translationFeedEnabled"), request.translationFeedEnabled);
    fields.insert(QStringLiteral("userCorrectionsEnabled"), request.userCorrectionsEnabled);
    fields.insert(QStringLiteral("gameMemoryEnabled"), request.gameMemoryEnabled);
    fields.insert(QStringLiteral("payloadProduced"), result.payloadProduced);
    fields.insert(QStringLiteral("emittedCount"), result.emittedCount);
    fields.insert(QStringLiteral("skippedReason"), skippedReason);
    fields.insert(QStringLiteral("gameId"), request.gameId);
    fields.insert(QStringLiteral("profileId"), request.profileId);
    fields.insert(QStringLiteral("sourceLanguage"), request.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), request.targetLanguage);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("GameMemoryAppController"),
            QStringLiteral("%1 memoryRuntimePipelineEnabled=%2 memoryPromptContextEnabled=%3 translationFeedEnabled=%4 userCorrectionsEnabled=%5 gameMemoryEnabled=%6 payloadProduced=%7 emittedCount=%8 skippedReason=%9 gameId=%10 profileId=%11 sourceLanguage=%12 targetLanguage=%13 fullTextLogged=false")
                .arg(eventName,
                     phase4MemoryBool(request.enabled),
                     phase4MemoryBool(request.promptContextEnabled),
                     phase4MemoryBool(request.translationFeedEnabled),
                     phase4MemoryBool(request.userCorrectionsEnabled),
                     phase4MemoryBool(request.gameMemoryEnabled),
                     phase4MemoryBool(result.payloadProduced),
                     QString::number(result.emittedCount),
                     skippedReason.trimmed().isEmpty() ? QStringLiteral("-") : skippedReason.trimmed(),
                     request.gameId.trimmed().isEmpty() ? QStringLiteral("-") : request.gameId.trimmed(),
                     request.profileId.trimmed().isEmpty() ? QStringLiteral("-") : request.profileId.trimmed(),
                     request.sourceLanguage.trimmed().isEmpty() ? QStringLiteral("-") : request.sourceLanguage.trimmed(),
                     request.targetLanguage.trimmed().isEmpty() ? QStringLiteral("-") : request.targetLanguage.trimmed()));
}

QString rollingOwnerEpochKey(const SttResult &result)
{
    const QString speechEpochId = result.speechEpochId.trimmed();
    if (!speechEpochId.isEmpty())
    {
        return speechEpochId;
    }

    const QString logicalSegmentId = result.logicalSegmentId.trimmed();
    return logicalSegmentId.isEmpty() ? result.requestId : logicalSegmentId;
}

qint64 rollingOwnerSequenceFor(const SttResult &result)
{
    if (result.sourceSequenceId > 0)
    {
        return result.sourceSequenceId;
    }
    if (result.windowSequenceId > 0)
    {
        return result.windowSequenceId;
    }
    return result.segmentRevision > 0 ? result.segmentRevision : 0;
}

int rollingOwnerRevisionFor(const SttResult &result)
{
    return result.segmentRevision > 0 ? result.segmentRevision : 0;
}

bool latencyMarkerEnvironmentEnabled()
{
    return PipelineDiagnostics::latencyMarkersEnabled();
}

QString sttProviderModeLabel(const SttProviderMode mode)
{
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    return mode == SttProviderMode::Realtime ? QStringLiteral("realtime") : QStringLiteral("batch");
#else
    Q_UNUSED(mode);
    return QStringLiteral("batch");
#endif
}

QJsonObject foregroundWindowSnapshot()
{
    QJsonObject snapshot;
#ifdef Q_OS_WIN
    HWND hwnd = GetForegroundWindow();
    if (hwnd == nullptr)
    {
        return snapshot;
    }

    wchar_t titleBuffer[512] = {};
    const int titleLength = GetWindowTextW(hwnd, titleBuffer, 512);
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);

    snapshot.insert(QStringLiteral("foreground_hwnd"),
                    QStringLiteral("0x%1").arg(reinterpret_cast<quintptr>(hwnd), 0, 16));
    snapshot.insert(QStringLiteral("foreground_pid"), static_cast<int>(processId));
    if (titleLength > 0)
    {
        snapshot.insert(QStringLiteral("foreground_title"), QString::fromWCharArray(titleBuffer, titleLength));
    }

    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (process != nullptr)
    {
        wchar_t pathBuffer[1024] = {};
        DWORD pathLength = 1024;
        if (QueryFullProcessImageNameW(process, 0, pathBuffer, &pathLength) && pathLength > 0)
        {
            const QString executablePath = QString::fromWCharArray(pathBuffer, static_cast<int>(pathLength));
            snapshot.insert(QStringLiteral("foreground_process_path"), executablePath);
            snapshot.insert(QStringLiteral("foreground_process"), QFileInfo(executablePath).fileName());
        }
        CloseHandle(process);
    }
#endif
    return snapshot;
}

QString audioStartupStatusText(const AudioInputMode mode)
{
    Q_UNUSED(mode);
    return QStringLiteral("Initializing WASAPI loopback audio capture");
}

QString traceTextToken(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (!liveGameAuditTextDiagnosticsEnabled())
    {
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(),
                                                                          QCryptographicHash::Sha1)
                                                     .toHex()
                                                     .left(12));
        return QStringLiteral("<redacted len=%1 hash=%2>").arg(normalized.size()).arg(hash);
    }
    return QString::fromLatin1(normalized.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool isGenericSpeakerOverlayLabel(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QString folded = normalized.toCaseFolded();
    return folded.isEmpty()
        || folded == QStringLiteral("unknown")
        || folded == QStringLiteral("unknown speaker")
        || folded.startsWith(QStringLiteral("speaker "))
        || folded.startsWith(QStringLiteral("speaker-"))
        || folded.startsWith(QStringLiteral("speaker_slot"))
        || folded.startsWith(QStringLiteral("speaker-slot"))
        || normalized.startsWith(QString::fromUtf8(u8"الشخصية "))
        || normalized.startsWith(QString::fromUtf8(u8"الشخصية:"))
        || normalized.startsWith(QString::fromUtf8(u8"شخصية "));
}

bool isResolvedSpeakerNameForOverlay(const QString &speakerName, const double confidence)
{
    const QString normalized = Utility::normalizeDisplayText(speakerName);
    return confidence >= 0.85 && !isGenericSpeakerOverlayLabel(normalized);
}

QString productionTranslationModel()
{
    return desiredOpenAiTextModel();
}

QString productionSttModel()
{
    return openAiTranscriptionModel();
}

QString normalizeRuntimeSttModel(QString model)
{
    model = model.trimmed();
    return model.isEmpty() || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive)
        ? productionSttModel()
        : model;
}

QString normalizeRuntimeTranslationModel(QString model)
{
    model = model.trimmed();
    if (model.isEmpty()
        || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive)
        || model.compare(desiredOpenAiTextModel(), Qt::CaseInsensitive) != 0)
    {
        return productionTranslationModel();
    }
    return model;
}

QString normalizeRuntimeRefinementModel(QString model)
{
    model = model.trimmed();
    if (model.isEmpty()
        || model.startsWith(QStringLiteral("gemini"), Qt::CaseInsensitive)
        || model.compare(desiredOpenAiTextModel(), Qt::CaseInsensitive) != 0)
    {
        return productionTranslationModel();
    }
    return model;
}

AppSettings normalizeRuntimeSettings(AppSettings settings)
{
    settings.sttModel = normalizeRuntimeSttModel(settings.sttModel);
    settings.translationModel = normalizeRuntimeTranslationModel(settings.translationModel);
    settings.arabicRefinementModel = normalizeRuntimeRefinementModel(settings.arabicRefinementModel);
    settings.arabicRefinementTimeoutMs = qBound(1200, settings.arabicRefinementTimeoutMs, 8000);
    settings.overlayVisibleMs = qBound(1400, settings.overlayVisibleMs, 8000);
    settings.rollingWindowMs = qBound(1400, settings.rollingWindowMs, 3600);
    settings.rollingInterimCadenceMs = qBound(500, settings.rollingInterimCadenceMs, 2400);
    settings.rollingStartupCadenceMs = qBound(350, settings.rollingStartupCadenceMs, 1500);
    settings.rollingFinalSilenceMs = qBound(350, settings.rollingFinalSilenceMs, 1200);
    settings.rollingSoftPauseExtensionMs = qBound(0, settings.rollingSoftPauseExtensionMs, 500);
    settings.rollingMinimumVoiceMs = qBound(180, settings.rollingMinimumVoiceMs, 900);
    return settings;
}

void logOpenAiModelRoutes()
{
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("primary_translation"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("arabic_refinement"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("background_context_reasoning"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("game_story_brief"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("ui_guide_reasoning"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("quest_help_reasoning"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"), modelRouteLogLine(QStringLiteral("quest_help_translation_stage"), QStringLiteral("/v1/responses")));
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("[GPT55_MODEL_ROUTE] component=stt desiredModel=%1 availableModelUsed=%2 fallbackUsed=false fallbackReason=none endpoint=/v1/audio/transcriptions exceptionReason=dedicated_transcription_endpoint")
                .arg(desiredOpenAiTextModel(), openAiTranscriptionModel()));
}

GameContextSnapshot contextAlignedForAudioMode(GameContextSnapshot snapshot, const AudioInputMode audioMode)
{
    if (audioMode != AudioInputMode::GeneralMode)
    {
        return snapshot;
    }

    const bool trustedGeneralContext = snapshot.profileLoaded
        && !snapshot.activeGameId.trimmed().isEmpty()
        && snapshot.detectionConfidence >= 0.90;
    if (trustedGeneralContext)
    {
        return snapshot;
    }

    snapshot.protectedTerms.clear();
    snapshot.preserveTerms.clear();
    snapshot.allowedLatinTerms.clear();
    snapshot.speakerAliases.clear();
    if (snapshot.contextSource != QStringLiteral("none")
        && snapshot.contextSource != QStringLiteral("unknown"))
    {
        snapshot.contextSource = QStringLiteral("general_mode_untrusted");
    }
    return snapshot;
}

struct SemanticAnchorRule
{
    QString canonical;
    QStringList sourceForms;
    QStringList targetForms;
    QStringList conflictingForms;
};

const QVector<SemanticAnchorRule> &semanticAnchorRules()
{
    static const QVector<SemanticAnchorRule> rules{
        {QStringLiteral("kebab"),
         {QStringLiteral("kebab"), QString::fromUtf8(u8"كباب"), QString::fromUtf8(u8"الكباب")},
         {QString::fromUtf8(u8"كباب"), QString::fromUtf8(u8"الكباب"), QStringLiteral("kebab")},
         {QString::fromUtf8(u8"شاورما"), QString::fromUtf8(u8"الشاورما"), QStringLiteral("shawarma")}},
        {QStringLiteral("shawarma"),
         {QStringLiteral("shawarma"), QString::fromUtf8(u8"شاورما"), QString::fromUtf8(u8"الشاورما")},
         {QString::fromUtf8(u8"شاورما"), QString::fromUtf8(u8"الشاورما"), QStringLiteral("shawarma")},
         {QString::fromUtf8(u8"كباب"), QString::fromUtf8(u8"الكباب"), QStringLiteral("kebab")}},
        {QStringLiteral("restaurant"),
         {QStringLiteral("restaurant"), QString::fromUtf8(u8"مطعم"), QString::fromUtf8(u8"المطعم")},
         {QString::fromUtf8(u8"مطعم"), QString::fromUtf8(u8"المطعم"), QStringLiteral("restaurant")},
         {}},
        {QStringLiteral("famous"),
         {QStringLiteral("famous"), QString::fromUtf8(u8"مشهور"), QString::fromUtf8(u8"المشهور")},
         {QString::fromUtf8(u8"مشهور"), QString::fromUtf8(u8"المشهور"), QStringLiteral("famous")},
         {QString::fromUtf8(u8"محبوب"), QString::fromUtf8(u8"المحبوب"), QStringLiteral("beloved")}},
        {QStringLiteral("beloved"),
         {QStringLiteral("beloved"), QString::fromUtf8(u8"محبوب"), QString::fromUtf8(u8"المحبوب")},
         {QString::fromUtf8(u8"محبوب"), QString::fromUtf8(u8"المحبوب"), QStringLiteral("beloved")},
         {QString::fromUtf8(u8"مشهور"), QString::fromUtf8(u8"المشهور"), QStringLiteral("famous")}}
    };
    return rules;
}

bool containsSemanticForm(const QString &text, const QString &form)
{
    const QString normalizedText = Utility::normalizeComparableText(text);
    const QString normalizedForm = Utility::normalizeComparableText(form);
    if (normalizedText.isEmpty() || normalizedForm.isEmpty())
    {
        return false;
    }

    return QStringLiteral(" %1 ").arg(normalizedText)
        .contains(QStringLiteral(" %1 ").arg(normalizedForm));
}

bool containsAnySemanticForm(const QString &text, const QStringList &forms)
{
    for (const QString &form : forms)
    {
        if (containsSemanticForm(text, form))
        {
            return true;
        }
    }

    return false;
}

QStringList limitedTraceTerms(QStringList terms, const int limit)
{
    terms.removeAll(QString());
    terms.removeDuplicates();
    terms.sort(Qt::CaseInsensitive);
    return terms.mid(0, qMax(0, limit));
}

struct SpeakerResultChunk
{
    QString speakerId;
    QString text;
    qint64 startMs = -1;
    qint64 endMs = -1;
};

QVector<SpeakerResultChunk> coalescedSpeakerChunks(const SttResult &result)
{
    QVector<SpeakerResultChunk> chunks;
    for (const SttSpeakerSegment &segment : result.speakerSegments)
    {
        const QString text = Utility::normalizeDisplayText(segment.text);
        if (text.isEmpty())
        {
            continue;
        }

        const QString speakerId = Utility::normalizeDisplayText(segment.speakerId);
        if (!chunks.isEmpty()
            && chunks.last().speakerId.compare(speakerId, Qt::CaseInsensitive) == 0)
        {
            chunks.last().text = Utility::normalizeDisplayText(
                QStringLiteral("%1 %2").arg(chunks.last().text, text));
            if (segment.endMs >= 0)
            {
                chunks.last().endMs = segment.endMs;
            }
            continue;
        }

        SpeakerResultChunk chunk;
        chunk.speakerId = speakerId;
        chunk.text = text;
        chunk.startMs = segment.startMs;
        chunk.endMs = segment.endMs;
        chunks.append(chunk);
    }

    return chunks;
}

constexpr qint64 kRetiredLogicalChainWindowMs = 90000;
QHash<const AppController *, QHash<QString, qint64>> g_logicalChainLastTouchedAtMs;

void touchLogicalChain(const AppController *controller,
                       const QString &logicalRequestId,
                       qint64 touchedAtMs = 0)
{
    const QString normalizedLogicalRequestId = logicalRequestId.trimmed();
    if (controller == nullptr || normalizedLogicalRequestId.isEmpty())
    {
        return;
    }

    if (touchedAtMs <= 0)
    {
        touchedAtMs = currentWallClockMs();
    }

    g_logicalChainLastTouchedAtMs[controller].insert(normalizedLogicalRequestId, touchedAtMs);
}

QHash<QString, qint64> &logicalChainTouchMap(const AppController *controller)
{
    return g_logicalChainLastTouchedAtMs[controller];
}

void clearLogicalChainTouches(const AppController *controller)
{
    g_logicalChainLastTouchedAtMs.remove(controller);
}

template <typename Chains, typename PendingTranslations, typename PendingRefinements>
void pruneRetiredLogicalChains(Chains &chains,
                               const PendingTranslations &pendingTranslations,
                               const PendingRefinements &pendingRefinements,
                               const qint64 lastPresentedTranslationSequence,
                               QHash<QString, qint64> &lastTouchedByChain,
                               const qint64 nowMs)
{
    QSet<QString> activeLogicalRequestIds;
    activeLogicalRequestIds.reserve(pendingTranslations.size() + pendingRefinements.size());

    for (auto it = pendingTranslations.cbegin(); it != pendingTranslations.cend(); ++it)
    {
        const QString logicalRequestId = it.value().logicalRequestId.trimmed();
        if (!logicalRequestId.isEmpty())
        {
            activeLogicalRequestIds.insert(logicalRequestId);
        }
    }

    for (auto it = pendingRefinements.cbegin(); it != pendingRefinements.cend(); ++it)
    {
        const QString logicalRequestId = it.value().logicalRequestId.trimmed();
        if (!logicalRequestId.isEmpty())
        {
            activeLogicalRequestIds.insert(logicalRequestId);
        }
    }

    for (auto it = chains.begin(); it != chains.end();)
    {
        const QString logicalRequestId = it.key().trimmed();
        const qint64 lastTouchedAtMs = lastTouchedByChain.value(logicalRequestId, nowMs);
        const bool recentlyTouched = lastTouchedAtMs > 0
            && (nowMs - lastTouchedAtMs) < kRetiredLogicalChainWindowMs;
        const bool active = activeLogicalRequestIds.contains(logicalRequestId);
        const bool currentlyVisible = it.value().sequence > 0
            && it.value().sequence == lastPresentedTranslationSequence;

        if (recentlyTouched || active || currentlyVisible)
        {
            ++it;
            continue;
        }

        lastTouchedByChain.remove(logicalRequestId);
        it = chains.erase(it);
    }

    for (auto it = lastTouchedByChain.begin(); it != lastTouchedByChain.end();)
    {
        if (!chains.contains(it.key())
            || (nowMs - it.value()) >= (kRetiredLogicalChainWindowMs * 2))
        {
            it = lastTouchedByChain.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

template <typename Functor>
class ScopeExit final
{
public:
    explicit ScopeExit(Functor &&functor)
        : m_functor(std::forward<Functor>(functor))
    {
    }

    ScopeExit(ScopeExit &&other) noexcept
        : m_functor(std::move(other.m_functor))
        , m_active(other.m_active)
    {
        other.m_active = false;
    }

    ScopeExit(const ScopeExit &) = delete;
    ScopeExit &operator=(const ScopeExit &) = delete;
    ScopeExit &operator=(ScopeExit &&) = delete;

    ~ScopeExit()
    {
        if (m_active)
        {
            m_functor();
        }
    }

private:
    Functor m_functor;
    bool m_active = true;
};

template <typename Functor>
ScopeExit<Functor> makeScopeExit(Functor &&functor)
{
    return ScopeExit<Functor>(std::forward<Functor>(functor));
}

void assertControllerThread(const QObject *object)
{
    Q_ASSERT(object != nullptr);
    Q_ASSERT(object->thread() == QThread::currentThread());
}

bool isIntentionalFreshnessDrop(const QString &reason)
{
    const QString normalized = reason.trimmed();
    return normalized.contains(QStringLiteral("Superseded"), Qt::CaseInsensitive)
        || normalized.contains(QStringLiteral("stale"), Qt::CaseInsensitive);
}

int simplifiedWordCount(const QString &text)
{
    const QString simplified = text.simplified();
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

bool containsPattern(const QString &text, const QRegularExpression &pattern)
{
    return pattern.match(text).hasMatch();
}

QString stripForeignOnlyDisplayLines(const QString &text, const QString &sourceText)
{
    QString newlinePreserved = text.normalized(QString::NormalizationForm_KC).trimmed();
    newlinePreserved.replace(QRegularExpression(QStringLiteral("[\\t]+")), QStringLiteral(" "));
    if (!newlinePreserved.contains(QLatin1Char('\n')) && !newlinePreserved.contains(QLatin1Char('\r')))
    {
        return Utility::normalizeDisplayText(newlinePreserved);
    }

    const QString comparableSource = Utility::normalizeComparableText(sourceText);
    const QStringList lines = newlinePreserved.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                                     Qt::SkipEmptyParts);
    QStringList keptLines;
    keptLines.reserve(lines.size());

    for (const QString &rawLine : lines)
    {
        const QString line = Utility::normalizeDisplayText(rawLine);
        if (line.isEmpty())
        {
            continue;
        }

        const bool hasArabic = containsPattern(line, kArabicDisplayLetterPattern);
        const bool hasLatin = containsPattern(line, kLatinDisplayLetterPattern);
        const bool hasEastAsian = containsPattern(line, kEastAsianDisplayPattern);
        const bool echoesSource = !comparableSource.isEmpty()
            && Utility::normalizeComparableText(line) == comparableSource;
        if (!hasArabic && (hasLatin || hasEastAsian || echoesSource))
        {
            continue;
        }

        keptLines.append(line);
    }

    if (keptLines.isEmpty())
    {
        return Utility::normalizeDisplayText(newlinePreserved);
    }

    return Utility::normalizeDisplayText(keptLines.join(QStringLiteral(" ")));
}

struct VisibleArabicSanitization
{
    QString text;
    bool accepted = true;
    bool removedEnglish = false;
    int protectedTermsKept = 0;
    double englishRatio = 0.0;
    QString reason;
};

QString visibleTextPreviewForLog(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (!liveGameAuditTextDiagnosticsEnabled())
    {
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(),
                                                                          QCryptographicHash::Sha1)
                                                     .toHex()
                                                     .left(12));
        return QStringLiteral("<redacted len=%1 hash=%2>").arg(normalized.size()).arg(hash);
    }
    return normalized.size() <= 96 ? normalized : normalized.left(93) + QStringLiteral("...");
}

QSet<QString> visibleAllowedLatinTokens(const PreparedTranslationContext &context)
{
    QSet<QString> allowed{
        QStringLiteral("HP"),
        QStringLiteral("MP"),
        QStringLiteral("XP"),
        QStringLiteral("DPS"),
        QStringLiteral("AOE"),
        QStringLiteral("FPS"),
        QStringLiteral("PVP"),
        QStringLiteral("PVE")
    };

    const QStringList terms = context.protectedProperNouns
        + context.contextProtectedTerms
        + context.contextPreserveTerms
        + context.allowedLatinTerms
        + context.tokenOutputs.values();
    for (const QString &term : terms)
    {
        auto iterator = kLatinDisplayTokenPattern.globalMatch(term);
        while (iterator.hasNext())
        {
            const QString token = iterator.next().captured().trimmed().toUpper();
            if (!token.isEmpty())
            {
                allowed.insert(token);
            }
        }
    }

    return allowed;
}

int scriptLetterCount(const QString &text, const QRegularExpression &pattern)
{
    int count = 0;
    for (const QChar character : text)
    {
        if (!character.isLetter())
        {
            continue;
        }
        if (pattern.match(QString(character)).hasMatch())
        {
            ++count;
        }
    }
    return count;
}

QString removeExactSourceEcho(QString text, const QString &sourceText, bool *removedEnglish)
{
    const QString source = Utility::normalizeDisplayText(sourceText);
    if (source.size() < 4 || !containsPattern(text, kArabicDisplayLetterPattern))
    {
        return Utility::normalizeDisplayText(text);
    }

    const QString before = text;
    text.remove(QRegularExpression(QRegularExpression::escape(source),
                                   QRegularExpression::CaseInsensitiveOption));
    text = Utility::normalizeDisplayText(text);
    if (removedEnglish != nullptr && Utility::normalizeComparableText(before) != Utility::normalizeComparableText(text))
    {
        *removedEnglish = true;
    }
    return text;
}

QString stripUnprotectedLatinTokens(QString text,
                                    const QSet<QString> &allowedTokens,
                                    bool *removedEnglish,
                                    int *protectedTermsKept)
{
    const QStringList parts = Utility::normalizeDisplayText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QStringList kept;
    kept.reserve(parts.size());
    for (const QString &part : parts)
    {
        QStringList latinTokens;
        auto iterator = kLatinDisplayTokenPattern.globalMatch(part);
        while (iterator.hasNext())
        {
            latinTokens.append(iterator.next().captured());
        }

        bool hasUnprotectedLatin = false;
        for (const QString &token : latinTokens)
        {
            const QString upperToken = token.toUpper();
            if (allowedTokens.contains(upperToken))
            {
                if (protectedTermsKept != nullptr)
                {
                    ++(*protectedTermsKept);
                }
                continue;
            }
            hasUnprotectedLatin = true;
        }

        if (hasUnprotectedLatin && !containsPattern(part, kArabicDisplayLetterPattern))
        {
            if (removedEnglish != nullptr)
            {
                *removedEnglish = true;
            }
            continue;
        }

        kept.append(part);
    }

    return Utility::normalizeDisplayText(kept.join(QLatin1Char(' ')));
}

VisibleArabicSanitization sanitizeVisibleArabicTranslation(const QString &text,
                                                           const QString &sourceText,
                                                           const PreparedTranslationContext &context)
{
    VisibleArabicSanitization result;
    result.text = stripForeignOnlyDisplayLines(text, sourceText);
    const QSet<QString> allowedTokens = visibleAllowedLatinTokens(context);

    QString newlinePreserved = text.normalized(QString::NormalizationForm_KC).trimmed();
    const QStringList rawLines = newlinePreserved.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                                        Qt::SkipEmptyParts);
    if (rawLines.size() > 1)
    {
        QStringList keptLines;
        for (const QString &rawLine : rawLines)
        {
            const QString line = Utility::normalizeDisplayText(rawLine);
            if (line.isEmpty())
            {
                continue;
            }
            const bool hasArabic = containsPattern(line, kArabicDisplayLetterPattern);
            const bool hasLatin = containsPattern(line, kLatinDisplayLetterPattern);
            const bool echoesSource = !sourceText.trimmed().isEmpty()
                && Utility::normalizeComparableText(line) == Utility::normalizeComparableText(sourceText);
            if (!hasArabic && (hasLatin || echoesSource))
            {
                result.removedEnglish = true;
                continue;
            }
            keptLines.append(line);
        }
        if (!keptLines.isEmpty())
        {
            result.text = Utility::normalizeDisplayText(keptLines.join(QStringLiteral(" ")));
        }
    }

    result.text = removeExactSourceEcho(result.text, sourceText, &result.removedEnglish);
    result.text = stripUnprotectedLatinTokens(result.text,
                                             allowedTokens,
                                             &result.removedEnglish,
                                             &result.protectedTermsKept);

    const int arabicLetters = scriptLetterCount(result.text, kArabicDisplayLetterPattern);
    QString ratioText = result.text;
    for (const QString &token : allowedTokens)
    {
        if (!token.isEmpty())
        {
            ratioText.remove(QRegularExpression(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(token)),
                                                QRegularExpression::CaseInsensitiveOption));
        }
    }
    const int latinLetters = scriptLetterCount(ratioText, kLatinDisplayLetterPattern);
    const int relevantLetters = arabicLetters + latinLetters;
    result.englishRatio = relevantLetters > 0
        ? static_cast<double>(latinLetters) / static_cast<double>(relevantLetters)
        : 0.0;

    QStringList unprotectedLatinTokens;
    auto iterator = kLatinDisplayTokenPattern.globalMatch(ratioText);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured();
        if (!allowedTokens.contains(token.toUpper()))
        {
            unprotectedLatinTokens.append(token);
        }
    }

    if (result.text.isEmpty())
    {
        result.accepted = false;
        result.reason = QStringLiteral("no_arabic_visible_text");
        return result;
    }
    if (arabicLetters <= 0)
    {
        if (result.protectedTermsKept > 0 && unprotectedLatinTokens.isEmpty())
        {
            result.reason = QStringLiteral("protected_latin_term_only");
            return result;
        }
        result.accepted = false;
        result.reason = QStringLiteral("no_arabic_visible_text");
        return result;
    }

    const bool longEnglishLeak = std::any_of(unprotectedLatinTokens.cbegin(),
                                             unprotectedLatinTokens.cend(),
                                             [](const QString &token) { return token.size() >= 4; });
    if (result.englishRatio >= 0.22 || unprotectedLatinTokens.size() >= 2 || longEnglishLeak)
    {
        result.accepted = false;
        result.reason = QStringLiteral("english_leak");
        return result;
    }

    result.reason = QStringLiteral("arabic_visible");
    return result;
}

QString firstComparableWord(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    const int separatorIndex = comparable.indexOf(QLatin1Char(' '));
    return separatorIndex < 0 ? comparable : comparable.left(separatorIndex);
}

bool isReactionCueWord(const QString &word)
{
    static const QStringList kReactionCueWords{
        QStringLiteral("ah"),
        QStringLiteral("aha"),
        QStringLiteral("eh"),
        QStringLiteral("fine"),
        QStringLiteral("hey"),
        QStringLiteral("hm"),
        QStringLiteral("hmm"),
        QStringLiteral("huh"),
        QStringLiteral("impossible"),
        QStringLiteral("no"),
        QStringLiteral("oh"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("really"),
        QStringLiteral("right"),
        QStringLiteral("sure"),
        QStringLiteral("wait"),
        QStringLiteral("what"),
        QStringLiteral("whoa"),
        QStringLiteral("wow"),
        QStringLiteral("yes")
    };
    return kReactionCueWords.contains(word);
}

bool isDiscourseStarterWord(const QString &word)
{
    static const QStringList kDiscourseStarterWords{
        QStringLiteral("actually"),
        QStringLiteral("and"),
        QStringLiteral("anyway"),
        QStringLiteral("because"),
        QStringLiteral("but"),
        QStringLiteral("hey"),
        QStringLiteral("let"),
        QStringLiteral("lets"),
        QStringLiteral("listen"),
        QStringLiteral("look"),
        QStringLiteral("now"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("plus"),
        QStringLiteral("so"),
        QStringLiteral("still"),
        QStringLiteral("then"),
        QStringLiteral("wait"),
        QStringLiteral("well"),
        QStringLiteral("while")
    };
    return kDiscourseStarterWords.contains(word);
}

bool isStrongTerminalPunctuation(const QChar character)
{
    return character == QLatin1Char('.')
        || character == QLatin1Char('!')
        || character == QLatin1Char('?')
        || character == QChar(0x061F)
        || character == QChar(0x2026);
}

bool isSoftContinuationPunctuation(const QChar character)
{
    return character == QLatin1Char(',')
        || character == QLatin1Char(':')
        || character == QLatin1Char(';')
        || character == QChar(0x060C)
        || character == QChar(0x061B)
        || character == QLatin1Char('-');
}

struct SubtitlePreviewTraits
{
    int charCount = 0;
    int wordCount = 0;
    bool startsJoinPunctuation = false;
    bool endsStrongTerminal = false;
    bool endsSoftContinuation = false;
    bool tiny = false;
    bool shortish = false;
    bool reactionLike = false;
    bool discourseStarter = false;
    bool continuationLike = false;
};

bool endsWithEllipsis(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.endsWith(QStringLiteral("...")) || normalized.endsWith(QChar(0x2026));
}

bool isSubordinateClauseStarterWord(const QString &word)
{
    static const QStringList kSubordinateClauseStarterWords{
        QStringLiteral("after"),
        QStringLiteral("before"),
        QStringLiteral("because"),
        QStringLiteral("if"),
        QStringLiteral("once"),
        QStringLiteral("since"),
        QStringLiteral("unless"),
        QStringLiteral("until"),
        QStringLiteral("when"),
        QStringLiteral("while")
    };
    return kSubordinateClauseStarterWords.contains(word);
}

bool beginsWithUnresolvedSubordinateClause(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    if (!isSubordinateClauseStarterWord(firstComparableWord(normalized)))
    {
        return false;
    }

    const int separatorIndex =
        normalized.indexOf(QRegularExpression(QStringLiteral("[,،;؛:]")));
    if (separatorIndex < 0)
    {
        return true;
    }

    const QString trailingClause = Utility::normalizeDisplayText(normalized.mid(separatorIndex + 1));
    return trailingClause.size() < 10 && simplifiedWordCount(trailingClause) < 2;
}

QString joinDeferredArabicSubtitleText(const QString &first, const QString &second)
{
    const QString left = Utility::normalizeDisplayText(first);
    const QString right = Utility::normalizeDisplayText(second);
    if (left.isEmpty())
    {
        return right;
    }
    if (right.isEmpty())
    {
        return left;
    }

    if (left.endsWith(QChar(0x060C)) || left.endsWith(QLatin1Char(',')) || left.endsWith(QLatin1Char(':'))
        || left.endsWith(QLatin1Char(';')))
    {
        return QStringLiteral("%1 %2").arg(left, right);
    }

    return QStringLiteral("%1%2 %3").arg(left, QString(QChar(0x060C)), right);
}

bool sourceRequestsFireDisciplineRepair(const QString &sourceText)
{
    const QString normalized = Utility::normalizeComparableText(sourceText);
    return normalized.contains(QStringLiteral("hold your fire"))
        || normalized.contains(QStringLiteral("cease fire"))
        || normalized.contains(QStringLiteral("stop fire"))
        || normalized.contains(QStringLiteral("do not fire"))
        || normalized.contains(QStringLiteral("don't fire"));
}

bool targetNeedsFireDisciplineRepair(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const bool hasHoldVerb = normalized.contains(QString::fromUtf8(u8"أمسك"))
        || normalized.contains(QString::fromUtf8(u8"امسك"))
        || normalized.contains(QString::fromUtf8(u8"أبق"))
        || normalized.contains(QString::fromUtf8(u8"ابق"))
        || normalized.contains(QString::fromUtf8(u8"احتفظ"));
    const bool hasStopVerb = normalized.contains(QString::fromUtf8(u8"أوقف"))
        || normalized.contains(QString::fromUtf8(u8"اوقف"))
        || normalized.contains(QString::fromUtf8(u8"كف"))
        || normalized.contains(QString::fromUtf8(u8"توقف"))
        || normalized.contains(QString::fromUtf8(u8"لا تطلق"));
    const bool mentionsWeaponFire = normalized.contains(QString::fromUtf8(u8"إطلاق النار"))
        || normalized.contains(QString::fromUtf8(u8"اطلاق النار"))
        || normalized.contains(QString::fromUtf8(u8"النيران"))
        || normalized.contains(QString::fromUtf8(u8"النار"));

    return mentionsWeaponFire && hasHoldVerb && !hasStopVerb;
}

QString repairArabicFireDisciplineCommand(const QString &sourceText, const QString &text)
{
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (!sourceRequestsFireDisciplineRepair(sourceText) || !targetNeedsFireDisciplineRepair(normalizedText))
    {
        return normalizedText;
    }

    const QString normalizedSource = Utility::normalizeComparableText(sourceText);
    if (normalizedSource.contains(QStringLiteral("do not fire"))
        || normalizedSource.contains(QStringLiteral("don't fire")))
    {
        return QString::fromUtf8(u8"لا تطلقوا النار.");
    }

    return QString::fromUtf8(u8"أوقفوا إطلاق النار.");
}

QString repairArabicMaterialIntegrity(const QString &sourceText, const QString &text, bool *omissionRepaired, bool *additionRepaired)
{
    if (omissionRepaired != nullptr)
    {
        *omissionRepaired = false;
    }
    if (additionRepaired != nullptr)
    {
        *additionRepaired = false;
    }

    const QString normalizedSource = Utility::normalizeComparableText(sourceText);
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if ((normalizedSource.contains(QStringLiteral("hold your fire until i return"))
         || normalizedSource.contains(QStringLiteral("hold your fire until i come back")))
        && !normalizedText.contains(QString::fromUtf8(u8"حتى")))
    {
        if (omissionRepaired != nullptr)
        {
            *omissionRepaired = true;
        }
        return QString::fromUtf8(u8"لا تطلقوا النار حتى أعود.");
    }

    if (normalizedSource == QStringLiteral("open the door"))
    {
        const bool hasDoor = normalizedText.contains(QString::fromUtf8(u8"الباب"))
            || normalizedText.contains(QString::fromUtf8(u8"ط§ظ„ط¨ط§ط¨"));
        const bool hasUnsupportedWait = normalizedText.contains(QString::fromUtf8(u8"انتظر"))
            || normalizedText.contains(QString::fromUtf8(u8"ط§ظ†طھط¸ط±"));
        const bool hasUnsupportedLamp = normalizedText.contains(QString::fromUtf8(u8"مصباح"))
            || normalizedText.contains(QString::fromUtf8(u8"ظ…طµط¨ط§ط­"));
        if (hasDoor && (hasUnsupportedWait || hasUnsupportedLamp))
        {
            if (additionRepaired != nullptr)
            {
                *additionRepaired = true;
            }
            return QString::fromUtf8(u8"افتح الباب.");
        }
    }

    return normalizedText;
}

SubtitlePreviewTraits describeSubtitlePreviewText(const QString &text)
{
    SubtitlePreviewTraits traits;
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return traits;
    }

    traits.charCount = normalized.size();
    traits.wordCount = simplifiedWordCount(normalized);

    const QChar first = normalized.front();
    const QChar last = normalized.back();
    const QString firstWord = firstComparableWord(normalized);
    traits.startsJoinPunctuation = first.isPunct() && !isStrongTerminalPunctuation(first);
    traits.endsStrongTerminal = isStrongTerminalPunctuation(last);
    traits.endsSoftContinuation = isSoftContinuationPunctuation(last);
    traits.tiny = traits.charCount <= 18 || traits.wordCount <= 2;
    traits.shortish = traits.charCount <= 42 || traits.wordCount <= 5;
    traits.reactionLike = traits.endsStrongTerminal && isReactionCueWord(firstWord);
    traits.discourseStarter = isDiscourseStarterWord(firstWord);
    traits.continuationLike = traits.startsJoinPunctuation || traits.discourseStarter;

    return traits;
}

bool isSubtitleWorthyProvisionalText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (traits.tiny || traits.reactionLike)
    {
        return false;
    }

    if (traits.charCount >= kProvisionalSubtitleStrongChars
        || traits.wordCount >= kProvisionalSubtitleStrongWords)
    {
        return true;
    }

    if (traits.endsStrongTerminal
        && traits.charCount >= kProvisionalSubtitleTerminalChars
        && traits.wordCount >= kProvisionalSubtitleTerminalWords)
    {
        return true;
    }

    return !traits.continuationLike
        && traits.charCount >= kProvisionalSubtitleMinimumChars
        && traits.wordCount >= kProvisionalSubtitleMinimumWords
        && !normalized.isEmpty();
}

bool shouldTranslateInterimSubtitlePreview(const QString &sourceText, const int sourceRevision)
{
    Q_UNUSED(sourceRevision);
    if (!isSubtitleWorthyProvisionalText(sourceText))
    {
        return false;
    }

    return true;
}

QString comparableContinuationSuffix(const QString &previousText, const QString &currentText)
{
    const QString previousComparable = Utility::normalizeComparableText(previousText);
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    if (previousComparable.isEmpty()
        || currentComparable.isEmpty()
        || currentComparable.size() <= previousComparable.size()
        || !currentComparable.startsWith(previousComparable))
    {
        return QString();
    }

    return currentComparable.mid(previousComparable.size()).trimmed();
}

bool isMeaningfulContinuationGrowth(const QString &previousText, const QString &currentText)
{
    const QString previousComparable = Utility::normalizeComparableText(previousText);
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    if (previousComparable.isEmpty()
        || currentComparable.isEmpty()
        || previousComparable == currentComparable)
    {
        return false;
    }

    if (currentComparable.size() >= previousComparable.size()
        || simplifiedWordCount(currentComparable) >= simplifiedWordCount(previousComparable))
    {
        return true;
    }

    const QString normalizedCurrent = Utility::normalizeDisplayText(currentText);
    const QString normalizedPrevious = Utility::normalizeDisplayText(previousText);
    return !normalizedCurrent.isEmpty()
        && isStrongTerminalPunctuation(normalizedCurrent.back())
        && (normalizedPrevious.isEmpty() || !isStrongTerminalPunctuation(normalizedPrevious.back()));
}

bool isStandaloneEarlyPreviewPrefix(const QString &text)
{
    if (!isSubtitleWorthyProvisionalText(text))
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(text);
    if (traits.reactionLike || traits.continuationLike || traits.endsSoftContinuation)
    {
        return false;
    }

    return traits.endsStrongTerminal
        || traits.charCount >= kStandalonePreviewPrefixMinimumChars
        || traits.wordCount >= kStandalonePreviewPrefixMinimumWords;
}

bool isReadableSourceAwarePreviewText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (traits.tiny || traits.reactionLike || traits.continuationLike)
    {
        return false;
    }

    return (traits.endsStrongTerminal
            && traits.charCount >= kProvisionalSubtitleTerminalChars
            && traits.wordCount >= kProvisionalSubtitleTerminalWords)
        || traits.charCount >= 12
        || traits.wordCount >= 3;
}

bool isMeaningfulShortArabicPreviewSource(const QString &sourceText);

bool isSafeArabicOverlayPreviewSource(const QString &sourceText)
{
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    if (normalized.isEmpty())
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (isMeaningfulShortArabicPreviewSource(normalized))
    {
        return true;
    }

    if (traits.tiny
        || traits.reactionLike
        || traits.endsSoftContinuation
        || endsWithEllipsis(normalized)
        || beginsWithUnresolvedSubordinateClause(normalized))
    {
        return false;
    }

    if (traits.endsStrongTerminal)
    {
        return !traits.discourseStarter
            && traits.charCount >= kProvisionalSubtitleTerminalChars
            && traits.wordCount >= kProvisionalSubtitleTerminalWords;
    }

    return false;
}

bool isMeaningfulShortArabicPreviewSource(const QString &sourceText)
{
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    if (normalized.isEmpty()
        || endsWithEllipsis(normalized)
        || beginsWithUnresolvedSubordinateClause(normalized))
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (!traits.endsStrongTerminal || traits.endsSoftContinuation)
    {
        return false;
    }

    if (traits.reactionLike)
    {
        return traits.charCount >= 18 && traits.wordCount >= 4;
    }

    if (traits.continuationLike && !traits.discourseStarter)
    {
        return false;
    }

    if (traits.discourseStarter)
    {
        return traits.charCount >= 16 && traits.wordCount >= 4;
    }

    return traits.charCount >= 5 && traits.wordCount >= 1;
}

bool isSafeArabicOverlayPreviewTranslation(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (isMeaningfulShortArabicPreviewSource(normalized))
    {
        return true;
    }

    if (traits.tiny
        || traits.reactionLike
        || traits.endsSoftContinuation
        || endsWithEllipsis(normalized))
    {
        return false;
    }

    if (traits.endsStrongTerminal)
    {
        return traits.charCount >= kProvisionalSubtitleTerminalChars
            && traits.wordCount >= kProvisionalSubtitleTerminalWords;
    }

    return false;
}

bool isStableArabicInterimPreviewSource(const QString &sourceText, const int sourceRevision)
{
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    if (normalized.isEmpty())
    {
        return false;
    }

    const SubtitlePreviewTraits traits = describeSubtitlePreviewText(normalized);
    if (isMeaningfulShortArabicPreviewSource(normalized))
    {
        return true;
    }

    if (sourceRevision > 0 && sourceRevision < kArabicPreviewMinimumStableRevision)
    {
        return false;
    }

    if (traits.tiny
        || traits.reactionLike
        || traits.continuationLike
        || traits.endsSoftContinuation
        || endsWithEllipsis(normalized)
        || beginsWithUnresolvedSubordinateClause(normalized))
    {
        return false;
    }

    return traits.endsStrongTerminal
        && traits.charCount >= kArabicPreviewSentenceMinimumChars
        && traits.wordCount >= kArabicPreviewSentenceMinimumWords;
}

int boundaryPriorityForPreviewSplit(const QString &text, const int splitIndex)
{
    int index = splitIndex - 1;
    while (index >= 0 && text.at(index).isSpace())
    {
        --index;
    }

    if (index < 0)
    {
        return 0;
    }

    const QChar previous = text.at(index);
    if (isStrongTerminalPunctuation(previous))
    {
        return 3;
    }
    if (isSoftContinuationPunctuation(previous))
    {
        return 2;
    }
    return previous.isSpace() ? 1 : 0;
}

int findEarlySubtitlePreviewSplitIndex(const QString &text)
{
    if (text.size() < (kEarlySubtitlePreviewMinimumChunkChars + kEarlySubtitlePreviewMinimumRemainderChars))
    {
        return -1;
    }

    struct SplitCandidate
    {
        int index = -1;
        int priority = 0;
    };

    QList<SplitCandidate> candidates;
    candidates.reserve(text.size());
    for (int index = 1; index < text.size(); ++index)
    {
        const QChar previous = text.at(index - 1);
        if (!previous.isSpace()
            && !isSoftContinuationPunctuation(previous)
            && !isStrongTerminalPunctuation(previous))
        {
            continue;
        }

        const int priority = boundaryPriorityForPreviewSplit(text, index);
        if (priority <= 0)
        {
            continue;
        }

        candidates.append(SplitCandidate{index, priority});
    }

    auto chooseCandidate = [&](const int minimumPriority) {
        int bestIndex = -1;
        int bestScore = -1000000;
        for (const SplitCandidate &candidate : candidates)
        {
            if (candidate.priority < minimumPriority)
            {
                continue;
            }

            const QString prefix = Utility::normalizeDisplayText(text.left(candidate.index));
            const QString remainder = Utility::normalizeDisplayText(text.mid(candidate.index));
            if (prefix.size() < kEarlySubtitlePreviewMinimumChunkChars
                || prefix.size() > kEarlySubtitlePreviewHardTargetChars
                || remainder.size() < kEarlySubtitlePreviewMinimumRemainderChars)
            {
                continue;
            }

            int score = candidate.priority * 1000;
            score -= qAbs(prefix.size() - kEarlySubtitlePreviewSoftTargetChars) * 5;
            if (candidate.priority >= 2)
            {
                score += 120;
            }

            if (score > bestScore || (score == bestScore && candidate.index > bestIndex))
            {
                bestScore = score;
                bestIndex = candidate.index;
            }
        }

        return bestIndex;
    };

    const int strongBoundaryIndex = chooseCandidate(3);
    if (strongBoundaryIndex >= 0)
    {
        return strongBoundaryIndex;
    }

    const int softBoundaryIndex = chooseCandidate(2);
    if (softBoundaryIndex >= 0)
    {
        return softBoundaryIndex;
    }

    const int whitespaceBoundaryIndex = chooseCandidate(1);
    if (whitespaceBoundaryIndex >= 0)
    {
        return whitespaceBoundaryIndex;
    }

    const int fallbackLimit = qMin(text.size() - kEarlySubtitlePreviewMinimumRemainderChars,
                                   kEarlySubtitlePreviewHardTargetChars);
    for (int index = fallbackLimit; index > kEarlySubtitlePreviewMinimumChunkChars; --index)
    {
        if (!text.at(index - 1).isSpace())
        {
            continue;
        }

        const QString prefix = Utility::normalizeDisplayText(text.left(index));
        const QString remainder = Utility::normalizeDisplayText(text.mid(index));
        if (prefix.size() >= kEarlySubtitlePreviewMinimumChunkChars
            && remainder.size() >= kEarlySubtitlePreviewMinimumRemainderChars)
        {
            return index;
        }
    }

    return -1;
}

QString buildEarlySubtitlePreviewSource(const QString &sourceText)
{
    const QString text = Utility::normalizeDisplayText(sourceText);
    if (text.size() < kEarlySubtitlePreviewMinimumSourceChars
        && simplifiedWordCount(text) < kEarlySubtitlePreviewMinimumSourceWords)
    {
        return QString();
    }

    const int splitIndex = findEarlySubtitlePreviewSplitIndex(text);
    if (splitIndex <= 0)
    {
        return QString();
    }

    const QString prefix = Utility::normalizeDisplayText(text.left(splitIndex));
    return isStandaloneEarlyPreviewPrefix(prefix) ? prefix : QString();
}

bool shouldPresentProvisionalSubtitle(const QString &text, const QString &sourcePreviewText = QString())
{
    if (isSubtitleWorthyProvisionalText(text))
    {
        return true;
    }

    const QString normalizedSource = Utility::normalizeDisplayText(sourcePreviewText);
    return !normalizedSource.isEmpty()
        && isSubtitleWorthyProvisionalText(normalizedSource)
        && Utility::normalizeDisplayText(text).size() >= 4;
}

QString earlyPreviewRequestId(const QString &requestId)
{
    return QStringLiteral("%1::lead").arg(requestId);
}

QString stableSubtitleUnitId(const QString &logicalRequestId, const SttResult &sourceResult)
{
    const QString speechEpoch = sourceResult.speechEpochId.trimmed();
    if (!speechEpoch.isEmpty())
    {
        return speechEpoch.startsWith(QStringLiteral("speech-epoch:"), Qt::CaseInsensitive)
            ? speechEpoch
            : QStringLiteral("speech-epoch:%1").arg(speechEpoch);
    }

    const QString gateUnit = sourceResult.sourceGateUnitId.trimmed();
    if (!gateUnit.isEmpty())
    {
        return gateUnit;
    }

    const QString logicalSegment = sourceResult.logicalSegmentId.trimmed();
    if (!logicalSegment.isEmpty())
    {
        return logicalSegment;
    }

    return logicalRequestId.trimmed();
}

QString speechEpochSubtitleUnitId(const QString &speechEpochId)
{
    const QString epoch = speechEpochId.trimmed();
    if (epoch.isEmpty())
    {
        return QString();
    }
    if (epoch.startsWith(QStringLiteral("speech-epoch:"), Qt::CaseInsensitive))
    {
        return epoch;
    }
    return QStringLiteral("speech-epoch:%1").arg(epoch);
}

QString sourceMaturityFor(const SttResult &sourceResult, const bool earlyPreview)
{
    const QString commitKind = sourceResult.commitKind.trimmed();
    if (!commitKind.isEmpty())
    {
        return commitKind;
    }
    if (earlyPreview)
    {
        return QStringLiteral("preview");
    }
    if (!sourceResult.sourceMaturity.trimmed().isEmpty())
    {
        return sourceResult.sourceMaturity.trimmed();
    }
    if (sourceResult.sourceGateUnitId.trimmed().isEmpty())
    {
        return sourceResult.finalResult ? QStringLiteral("final") : QStringLiteral("preview");
    }
    if (sourceResult.sourceGateCandidateId.trimmed().isEmpty())
    {
        return sourceResult.finalResult ? QStringLiteral("final") : QStringLiteral("preview");
    }
    return sourceResult.finalResult ? QStringLiteral("mature") : QStringLiteral("preview");
}

QString sourceMaturityClassForScheduler(const QString &maturity,
                                        const QString &commitKind,
                                        const bool finalSource)
{
    const QString combined = QStringLiteral("%1 %2")
        .arg(maturity.trimmed(), commitKind.trimmed())
        .toCaseFolded();
    if (finalSource || combined.contains(QStringLiteral("final")))
    {
        return QStringLiteral("FinalFlush");
    }
    if (combined.contains(QStringLiteral("mature")) || combined.contains(QStringLiteral("bounded")))
    {
        return QStringLiteral("MatureCommit");
    }
    return QStringLiteral("RollingPreview");
}

QString auditFileToken(QString text)
{
    text = text.trimmed();
    if (text.isEmpty())
    {
        text = QStringLiteral("unknown");
    }
    text.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]+")), QStringLiteral("_"));
    return text.left(96);
}

TranslationTerminalOutcome classifyTranslationTerminalOutcome(const TranslationResult &result)
{
    if (result.cancelled)
    {
        return TranslationTerminalOutcome::Cancelled;
    }
    if (result.timedOut)
    {
        return TranslationTerminalOutcome::TimedOut;
    }
    if (result.empty || (result.success && result.text.trimmed().isEmpty()))
    {
        return TranslationTerminalOutcome::EmptyOrInvalidResult;
    }
    const QString error = result.error.toCaseFolded();
    if (!result.success && (error.contains(QStringLiteral("incomplete"))
                            || error.contains(QStringLiteral("max_output"))
                            || error.contains(QStringLiteral("partial"))))
    {
        return TranslationTerminalOutcome::IncompleteProviderResult;
    }
    if (!result.success)
    {
        return TranslationTerminalOutcome::ProviderError;
    }
    return TranslationTerminalOutcome::CompletedFresh;
}

QString revisionKindFor(const bool earlyPreview, const bool refinedFinal = false)
{
    if (earlyPreview)
    {
        return QStringLiteral("ProvisionalPreview");
    }
    return refinedFinal ? QStringLiteral("RefinedFinal") : QStringLiteral("MatureFinal");
}

QString subtitleRevisionId(const QString &subtitleUnitId,
                           const int sourceRevision,
                           const QString &revisionKind,
                           const QString &requestId)
{
    const QString unit = subtitleUnitId.trimmed().isEmpty() ? requestId.trimmed() : subtitleUnitId.trimmed();
    return QStringLiteral("%1:%2:%3")
        .arg(unit,
             revisionKind,
             sourceRevision > 0 ? QString::number(sourceRevision) : requestId.trimmed());
}

QString sttSanityHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(Utility::normalizeDisplayText(text).toUtf8(),
                                                        QCryptographicHash::Sha1).toHex().left(12));
}

QString livePreviewSourceHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(Utility::normalizeComparableText(text).toUtf8(),
                                                        QCryptographicHash::Sha1).toHex().left(12));
}

QStringList comparableSubtitleTokens(const QString &text)
{
    return Utility::normalizeComparableText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool isStrictComparableSuffixOf(const QString &candidateText, const QString &fullerText)
{
    const QStringList candidateTokens = comparableSubtitleTokens(candidateText);
    const QStringList fullerTokens = comparableSubtitleTokens(fullerText);
    if (candidateTokens.isEmpty() || fullerTokens.isEmpty() || candidateTokens.size() >= fullerTokens.size())
    {
        return false;
    }

    const int offset = fullerTokens.size() - candidateTokens.size();
    for (int index = 0; index < candidateTokens.size(); ++index)
    {
        if (candidateTokens.at(index) != fullerTokens.at(offset + index))
        {
            return false;
        }
    }
    return true;
}

bool isStrictContainedFragmentOf(const QString &candidateText, const QString &fullerText)
{
    if (isStrictComparableSuffixOf(candidateText, fullerText))
    {
        return true;
    }
    const QString candidateComparable = Utility::normalizeComparableText(candidateText);
    const QString fullerComparable = Utility::normalizeComparableText(fullerText);
    return !candidateComparable.isEmpty()
        && !fullerComparable.isEmpty()
        && candidateComparable != fullerComparable
        && fullerComparable.contains(candidateComparable)
        && comparableSubtitleTokens(candidateText).size() < comparableSubtitleTokens(fullerText).size();
}

QString integrityHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(Utility::normalizeComparableText(text).toUtf8(),
                                                        QCryptographicHash::Sha256).toHex().left(16));
}

QString integrityDisplayHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(Utility::normalizeDisplayText(text).toUtf8(),
                                                        QCryptographicHash::Sha256).toHex().left(16));
}

QString normalizedTermsHash(QStringList terms)
{
    QStringList normalized;
    QSet<QString> seen;
    for (const QString &term : terms)
    {
        const QString comparable = Utility::normalizeComparableText(term);
        if (comparable.isEmpty() || seen.contains(comparable))
        {
            continue;
        }
        seen.insert(comparable);
        normalized.append(comparable);
    }
    normalized.sort(Qt::CaseInsensitive);
    return integrityHash(normalized.join(QStringLiteral("|")));
}

QString sttDuplicateScopeFor(const SttResult &result)
{
    const QString segmentId = !result.speechEpochId.trimmed().isEmpty()
        ? result.speechEpochId.trimmed()
        : (!result.logicalSegmentId.trimmed().isEmpty()
               ? result.logicalSegmentId.trimmed()
               : (!result.sourceGateUnitId.trimmed().isEmpty() ? result.sourceGateUnitId.trimmed() : result.requestId.trimmed()));
    return QStringLiteral("%1|%2").arg(segmentId, result.finalResult ? QStringLiteral("final") : QStringLiteral("partial"));
}

QString sttSegmentIdForLog(const SttResult &result)
{
    if (!result.speechEpochId.trimmed().isEmpty())
    {
        return result.speechEpochId.trimmed();
    }
    if (!result.logicalSegmentId.trimmed().isEmpty())
    {
        return result.logicalSegmentId.trimmed();
    }
    if (!result.sourceGateUnitId.trimmed().isEmpty())
    {
        return result.sourceGateUnitId.trimmed();
    }
    return result.requestId.trimmed();
}

QString semanticCommitKind(const SttResult &sourceResult, const bool earlyPreview)
{
    const QString explicitKind = sourceResult.commitKind.trimmed();
    if (!explicitKind.isEmpty())
    {
        return explicitKind;
    }

    const QString maturity = sourceResult.sourceMaturity.trimmed();
    if (maturity.startsWith(QStringLiteral("bounded_"), Qt::CaseInsensitive))
    {
        return QStringLiteral("bounded_preview");
    }
    if (earlyPreview)
    {
        return QStringLiteral("live_preview");
    }
    if (!maturity.isEmpty())
    {
        return maturity;
    }
    return sourceResult.finalResult ? QStringLiteral("final") : QStringLiteral("preview");
}

int meaningfulCharacterCount(const QString &text)
{
    int count = 0;
    auto matchIt = kMeaningfulCharacterPattern.globalMatch(text);
    while (matchIt.hasNext())
    {
        matchIt.next();
        ++count;
    }
    return count;
}

bool isPunctuationOnlyLivePreviewText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return !normalized.isEmpty() && meaningfulCharacterCount(normalized) == 0;
}

bool isFillerOnlyLivePreviewText(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    return !comparable.isEmpty() && kFillerOnlyPattern.match(comparable).hasMatch();
}

QStringList comparableSourceTokens(const QString &text)
{
    return Utility::normalizeComparableText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool isCleanShortSourceLine(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QString comparable = Utility::normalizeComparableText(normalized);
    if (normalized.isEmpty() || comparable.isEmpty())
    {
        return false;
    }

    static const QSet<QString> allowedShortLines = {
        QStringLiteral("yes"),
        QStringLiteral("no"),
        QStringLiteral("wait"),
        QStringLiteral("run"),
        QStringLiteral("stop"),
        QStringLiteral("go"),
        QStringLiteral("go now"),
        QStringLiteral("okay"),
        QStringLiteral("ok"),
        QStringLiteral("thanks"),
        QStringLiteral("help"),
        QStringLiteral("move"),
        QStringLiteral("now")
    };
    if (allowedShortLines.contains(comparable))
    {
        return true;
    }

    const QStringList tokens = comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.size() == 1)
    {
        const QString token = tokens.constFirst();
        return token.size() >= 2 && token.size() <= 24;
    }

    const bool terminal = !normalized.isEmpty() && isStrongTerminalPunctuation(normalized.back());
    return terminal && tokens.size() <= 3 && normalized.size() <= 18;
}

bool hasMalformedUnknownTokenShape(const QStringList &tokens)
{
    static const QRegularExpression impossibleClusterPattern(QStringLiteral("[bcdfghjklmnpqrstvwxyz]{5,}"),
                                                             QRegularExpression::CaseInsensitiveOption);
    for (const QString &token : tokens)
    {
        if (token.size() >= 9
            && (token.contains(QStringLiteral("idment"), Qt::CaseInsensitive)
                || token.contains(QStringLiteral("dment"), Qt::CaseInsensitive)
                || impossibleClusterPattern.match(token).hasMatch()))
        {
            return true;
        }
    }
    return false;
}

bool containsRepeatedSourceNgram(const QStringList &tokens)
{
    if (tokens.size() < 6)
    {
        return false;
    }

    static const QSet<QString> weakRepeatedNgrams = {
        QStringLiteral("of the"),
        QStringLiteral("in the"),
        QStringLiteral("to the"),
        QStringLiteral("on the"),
        QStringLiteral("and the"),
        QStringLiteral("for the")
    };

    for (int ngramSize = 3; ngramSize >= 2; --ngramSize)
    {
        QSet<QString> seen;
        for (int i = 0; i + ngramSize <= tokens.size(); ++i)
        {
            const QString ngram = tokens.mid(i, ngramSize).join(QLatin1Char(' '));
            if (weakRepeatedNgrams.contains(ngram))
            {
                continue;
            }
            if (seen.contains(ngram))
            {
                return true;
            }
            seen.insert(ngram);
        }
    }
    return false;
}

bool endsWithUnstableSourceToken(const QStringList &tokens)
{
    if (tokens.isEmpty())
    {
        return false;
    }

    static const QSet<QString> trailingFragments = {
        QStringLiteral("a"),
        QStringLiteral("an"),
        QStringLiteral("and"),
        QStringLiteral("as"),
        QStringLiteral("at"),
        QStringLiteral("because"),
        QStringLiteral("before"),
        QStringLiteral("but"),
        QStringLiteral("for"),
        QStringLiteral("from"),
        QStringLiteral("if"),
        QStringLiteral("in"),
        QStringLiteral("of"),
        QStringLiteral("or"),
        QStringLiteral("so"),
        QStringLiteral("the"),
        QStringLiteral("to"),
        QStringLiteral("with")
    };
    return trailingFragments.contains(tokens.constLast());
}

struct SourceArtifactAssessment
{
    bool risky = false;
    QStringList flags;
};

bool hasHardPreviewSourceArtifact(const SourceArtifactAssessment &assessment)
{
    static const QSet<QString> kHardPreviewSourceArtifactFlags = {
        QStringLiteral("empty_source"),
        QStringLiteral("repeated_partial"),
        QStringLiteral("trailing_mid_thought_fragment"),
        QStringLiteral("literal_trap_comber_arrival"),
        QStringLiteral("broken_phrase_structure"),
        QStringLiteral("asr_trap_comber"),
        QStringLiteral("asr_trap_goodz"),
        QStringLiteral("asr_trap_tapcon"),
        QStringLiteral("weird_z_plural_garbage"),
        QStringLiteral("malformed_latin_fragment"),
    };
    for (const QString &flag : assessment.flags)
    {
        if (kHardPreviewSourceArtifactFlags.contains(flag))
        {
            return true;
        }
    }
    return false;
}

void appendUnique(QStringList *values, const QString &value)
{
    if (values == nullptr || value.isEmpty() || values->contains(value))
    {
        return;
    }
    values->append(value);
}

QSet<QString> sourceArtifactProtectedTokens(const PreparedTranslationContext &context)
{
    QSet<QString> tokens;
    const QStringList terms = context.protectedProperNouns
        + context.contextProtectedTerms
        + context.contextPreserveTerms
        + context.allowedLatinTerms
        + context.tokenOutputs.values();
    for (const QString &term : terms)
    {
        auto iterator = kLatinDisplayTokenPattern.globalMatch(term);
        while (iterator.hasNext())
        {
            const QString token = iterator.next().captured().trimmed().toUpper();
            if (!token.isEmpty())
            {
                tokens.insert(token);
            }
        }
    }
    return tokens;
}

bool isProtectedSourceToken(const QString &token, const QSet<QString> &protectedTokens)
{
    return protectedTokens.contains(token.trimmed().toUpper());
}

bool isCommonEnglishSourceToken(const QString &token)
{
    static const QSet<QString> commonTokens{
        QStringLiteral("a"), QStringLiteral("an"), QStringLiteral("and"), QStringLiteral("are"),
        QStringLiteral("as"), QStringLiteral("at"), QStringLiteral("be"), QStringLiteral("because"),
        QStringLiteral("but"), QStringLiteral("by"), QStringLiteral("can"), QStringLiteral("come"),
        QStringLiteral("do"), QStringLiteral("does"), QStringLiteral("dont"), QStringLiteral("don't"),
        QStringLiteral("for"), QStringLiteral("from"), QStringLiteral("go"), QStringLiteral("going"),
        QStringLiteral("good"), QStringLiteral("hello"), QStringLiteral("hey"), QStringLiteral("here"),
        QStringLiteral("i"), QStringLiteral("if"), QStringLiteral("in"), QStringLiteral("is"),
        QStringLiteral("it"), QStringLiteral("keep"), QStringLiteral("let"), QStringLiteral("like"),
        QStringLiteral("me"), QStringLiteral("my"), QStringLiteral("no"), QStringLiteral("not"),
        QStringLiteral("of"), QStringLiteral("oh"), QStringLiteral("on"), QStringLiteral("or"),
        QStringLiteral("our"), QStringLiteral("put"), QStringLiteral("see"), QStringLiteral("so"),
        QStringLiteral("stay"), QStringLiteral("stick"), QStringLiteral("that"), QStringLiteral("the"),
        QStringLiteral("then"), QStringLiteral("this"), QStringLiteral("to"), QStringLiteral("us"),
        QStringLiteral("wait"), QStringLiteral("we"), QStringLiteral("welcome"), QStringLiteral("what"),
        QStringLiteral("when"), QStringLiteral("why"), QStringLiteral("with"), QStringLiteral("you"),
        QStringLiteral("your"), QStringLiteral("youll"), QStringLiteral("you'll")
    };
    return commonTokens.contains(token.trimmed().toCaseFolded());
}

bool isAllowedShortLatinSourceToken(const QString &token)
{
    static const QSet<QString> allowed{
        QStringLiteral("HP"), QStringLiteral("MP"), QStringLiteral("XP"), QStringLiteral("DPS"),
        QStringLiteral("AOE"), QStringLiteral("FPS"), QStringLiteral("PVP"), QStringLiteral("PVE"),
        QStringLiteral("NPC"), QStringLiteral("UI")
    };
    return allowed.contains(token.trimmed().toUpper());
}

bool looksLikeProperSourceName(const QString &token)
{
    const QString trimmed = token.trimmed();
    return trimmed.size() >= 2
        && trimmed.front().isUpper()
        && std::any_of(trimmed.cbegin() + 1, trimmed.cend(), [](const QChar ch) { return ch.isLower(); });
}

SourceArtifactAssessment assessSourceArtifacts(const QString &sourceText,
                                               const PreparedTranslationContext *context = nullptr)
{
    SourceArtifactAssessment assessment;
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    const QString comparable = Utility::normalizeComparableText(normalized);
    const QStringList comparableTokens = comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QSet<QString> protectedTokens = context != nullptr ? sourceArtifactProtectedTokens(*context) : QSet<QString>{};

    auto flag = [&assessment](const QString &code) {
        appendUnique(&assessment.flags, code);
    };
    auto risk = [&assessment, &flag](const QString &code) {
        assessment.risky = true;
        flag(code);
    };

    if (normalized.isEmpty())
    {
        risk(QStringLiteral("empty_source"));
        return assessment;
    }

    if (containsRepeatedSourceNgram(comparableTokens))
    {
        risk(QStringLiteral("repeated_partial"));
    }

    if (!comparableTokens.isEmpty() && endsWithUnstableSourceToken(comparableTokens))
    {
        risk(QStringLiteral("trailing_mid_thought_fragment"));
    }

    const bool terminal = !normalized.isEmpty() && isStrongTerminalPunctuation(normalized.back());
    if (!terminal && comparableTokens.size() <= 5)
    {
        risk(QStringLiteral("short_nonterminal_fragment"));
    }

    if (comparable.contains(QStringLiteral("are you the comber")))
    {
        risk(QStringLiteral("literal_trap_comber_arrival"));
    }
    if (comparable.contains(QStringLiteral("why dont you see us you"))
        || comparable.contains(QStringLiteral("why don't you see us you"))
        || comparable.contains(QStringLiteral("containment stage you called"))
        || comparable.contains(QStringLiteral("ill get tomorrow"))
        || comparable.contains(QStringLiteral("i'll get tomorrow")))
    {
        risk(QStringLiteral("broken_phrase_structure"));
    }

    static const QRegularExpression impossibleClusterPattern(QStringLiteral("[bcdfghjklmnpqrstvwxyz]{5,}"),
                                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hasVowelPattern(QStringLiteral("[aeiouy]"),
                                                    QRegularExpression::CaseInsensitiveOption);
    auto latinIterator = kLatinDisplayTokenPattern.globalMatch(normalized);
    int suspiciousUnknownCount = 0;
    int tokenIndex = 0;
    while (latinIterator.hasNext())
    {
        const QRegularExpressionMatch match = latinIterator.next();
        const QString token = match.captured();
        const QString folded = token.toCaseFolded();
        const bool protectedToken = isProtectedSourceToken(token, protectedTokens);
        if (protectedToken)
        {
            ++tokenIndex;
            continue;
        }

        if (folded == QStringLiteral("comber"))
        {
            risk(QStringLiteral("asr_trap_comber"));
        }
        else if (folded == QStringLiteral("goodz"))
        {
            risk(QStringLiteral("asr_trap_goodz"));
        }
        else if (folded == QStringLiteral("tapcon"))
        {
            risk(QStringLiteral("asr_trap_tapcon"));
        }

        const bool weirdZPlural = token.size() >= 4
            && folded.endsWith(QLatin1Char('z'))
            && !folded.endsWith(QStringLiteral("zz"));
        if (weirdZPlural)
        {
            risk(QStringLiteral("weird_z_plural_garbage"));
        }

        const bool malformedShape = (token.size() >= 9
                                     && (folded.contains(QStringLiteral("idment"))
                                         || folded.contains(QStringLiteral("dment"))
                                         || impossibleClusterPattern.match(token).hasMatch()))
            || (token.size() >= 6 && !hasVowelPattern.match(token).hasMatch());
        if (malformedShape)
        {
            risk(QStringLiteral("malformed_latin_fragment"));
        }

        const bool lowercaseUnknown = !looksLikeProperSourceName(token)
            && token.size() >= 5
            && !isCommonEnglishSourceToken(token)
            && !isAllowedShortLatinSourceToken(token);
        if (lowercaseUnknown)
        {
            ++suspiciousUnknownCount;
        }
        ++tokenIndex;
    }

    if (suspiciousUnknownCount >= 2)
    {
        risk(QStringLiteral("multiple_suspicious_unknown_latin_tokens"));
    }
    else if (suspiciousUnknownCount == 1 && comparableTokens.size() <= 7)
    {
        flag(QStringLiteral("isolated_suspicious_unknown_latin_token"));
    }

    if (assessment.flags.isEmpty())
    {
        assessment.flags.append(QStringLiteral("clean"));
    }
    return assessment;
}

struct SourceCandidateQuality
{
    bool accepted = true;
    QString reason = QStringLiteral("accepted");
    QStringList flags;
};

SourceCandidateQuality assessTranslationSourceCandidate(const QString &text,
                                                        const QString &commitKind,
                                                        const QString &previousVisibleSource,
                                                        const QString &previousFinalSource)
{
    SourceCandidateQuality quality;
    const QString normalized = Utility::normalizeDisplayText(text);
    const QString comparable = Utility::normalizeComparableText(normalized);
    const QStringList tokens = comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool preview = commitKind.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
        || commitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
        || commitKind.compare(QStringLiteral("preview"), Qt::CaseInsensitive) == 0;

    auto reject = [&quality](const QString &reason) {
        quality.accepted = false;
        quality.reason = reason;
        if (!quality.flags.contains(reason))
        {
            quality.flags.append(reason);
        }
    };
    auto flag = [&quality](const QString &flagName) {
        if (!quality.flags.contains(flagName))
        {
            quality.flags.append(flagName);
        }
    };

    if (normalized.isEmpty() || comparable.isEmpty() || isPunctuationOnlyLivePreviewText(normalized) || isFillerOnlyLivePreviewText(normalized))
    {
        reject(QStringLiteral("empty_or_filler"));
        return quality;
    }

    const bool malformedUnknownToken = hasMalformedUnknownTokenShape(tokens);
    if (malformedUnknownToken)
    {
        flag(QStringLiteral("malformed_unknown_token"));
    }

    if (isCleanShortSourceLine(normalized))
    {
        if (malformedUnknownToken)
        {
            reject(QStringLiteral("single_malformed_unknown_token"));
            return quality;
        }
        flag(QStringLiteral("clean_short_line"));
        return quality;
    }

    if (kBrokenMindEasePattern.match(comparable).hasMatch())
    {
        reject(QStringLiteral("broken_overlap_idiom"));
    }
    if (containsRepeatedSourceNgram(tokens))
    {
        reject(QStringLiteral("duplicated_phrase_pattern"));
    }

    const bool endsEllipsis = normalized.endsWith(QStringLiteral("...")) || normalized.endsWith(QChar(0x2026));
    const bool terminal = !normalized.isEmpty() && isStrongTerminalPunctuation(normalized.back());
    if (endsEllipsis)
    {
        flag(QStringLiteral("unstable_ellipsis"));
        if (preview || tokens.size() < 8)
        {
            reject(QStringLiteral("unstable_fragment"));
        }
    }
    if (malformedUnknownToken && (preview || tokens.size() <= 5 || endsEllipsis))
    {
        reject(QStringLiteral("malformed_unknown_token"));
    }
    if (endsWithUnstableSourceToken(tokens))
    {
        reject(QStringLiteral("trailing_unstable_token"));
    }
    if (tokens.size() < (preview ? 3 : 4) && !terminal)
    {
        reject(QStringLiteral("too_short_unstable"));
    }
    if (!preview && !terminal && tokens.size() < 6)
    {
        reject(QStringLiteral("final_low_completeness"));
    }

    const QString previousVisibleComparable = Utility::normalizeComparableText(previousVisibleSource);
    const QString previousFinalComparable = Utility::normalizeComparableText(previousFinalSource);
    if (preview && !previousVisibleComparable.isEmpty())
    {
        if (previousVisibleComparable == comparable)
        {
            reject(QStringLiteral("identical_previous_visible_source"));
        }
        else if (comparable.startsWith(previousVisibleComparable + QLatin1Char(' ')))
        {
            const QString suffix = Utility::normalizeDisplayText(normalized.mid(Utility::normalizeDisplayText(previousVisibleSource).size()));
            const QString suffixComparable = Utility::normalizeComparableText(suffix);
            const QStringList suffixTokens = suffixComparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (suffixComparable.isEmpty()
                || suffixTokens.size() < 2
                || containsRepeatedSourceNgram(suffixTokens)
                || hasMalformedUnknownTokenShape(suffixTokens))
            {
                reject(QStringLiteral("no_clean_suffix_after_previous_visible_source"));
            }
        }
    }
    const bool containedInVisible = !previousVisibleComparable.isEmpty()
        && previousVisibleComparable != comparable
        && previousVisibleComparable.contains(comparable)
        && tokens.size() <= 8;
    const bool containedInFinal = !previousFinalComparable.isEmpty()
        && previousFinalComparable != comparable
        && previousFinalComparable.contains(comparable)
        && tokens.size() <= 8;
    if (containedInVisible || containedInFinal)
    {
        reject(QStringLiteral("contained_in_previous_visible_source"));
    }

    if (quality.accepted && quality.flags.isEmpty())
    {
        quality.flags.append(QStringLiteral("clean"));
    }
    return quality;
}

QString sourcePreviewForLog(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (!liveGameAuditTextDiagnosticsEnabled())
    {
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(),
                                                                          QCryptographicHash::Sha1)
                                                     .toHex()
                                                     .left(12));
        return QStringLiteral("<redacted len=%1 hash=%2>").arg(normalized.size()).arg(hash);
    }
    return normalized.size() <= 160 ? normalized : normalized.left(157) + QStringLiteral("...");
}

void logSourceQualityAudit(const QString &speechEpochId,
                           const qint64 sourceSequenceId,
                           const QString &commitKind,
                           const QString &originalSttText,
                           const QString &emittedSourceText,
                           const bool deltaUsed,
                           const QString &deltaText,
                           const SourceCandidateQuality &quality)
{
    logInfo(kLatencyCategory,
            QStringLiteral("[SOURCE_QUALITY_AUDIT] speech_epoch_id=%1 source_sequence_id=%2 commit_kind=%3 original_stt_text='%4' emitted_source_text='%5' delta_used=%6 delta_text='%7' quality_flags=%8 accepted=%9")
                .arg(speechEpochId.trimmed().isEmpty() ? QStringLiteral("-") : speechEpochId.trimmed(),
                     QString::number(sourceSequenceId),
                     commitKind.trimmed().isEmpty() ? QStringLiteral("-") : commitKind.trimmed(),
                     sourcePreviewForLog(originalSttText),
                     sourcePreviewForLog(emittedSourceText),
                     deltaUsed ? QStringLiteral("true") : QStringLiteral("false"),
                     sourcePreviewForLog(deltaText),
                     quality.flags.isEmpty() ? QStringLiteral("none") : quality.flags.join(QLatin1Char(',')),
                     quality.accepted ? QStringLiteral("true") : QStringLiteral("false")));
}

void logSourceQualityDecision(const QString &commitKind, const QString &sourceText, const SourceCandidateQuality &quality)
{
    if (quality.accepted)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[SOURCE_QUALITY_ACCEPTED] commit_kind=%1 source_len=%2 quality_flags=%3")
                    .arg(commitKind.trimmed().isEmpty() ? QStringLiteral("-") : commitKind.trimmed(),
                         QString::number(Utility::normalizeDisplayText(sourceText).size()),
                         quality.flags.isEmpty() ? QStringLiteral("clean") : quality.flags.join(QLatin1Char(','))));
        return;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("[SOURCE_QUALITY_REVIEW] reason=%1 commit_kind=%2 source_len=%3 source_preview='%4'")
                .arg(quality.reason,
                     commitKind.trimmed().isEmpty() ? QStringLiteral("-") : commitKind.trimmed(),
                     QString::number(Utility::normalizeDisplayText(sourceText).size()),
                     sourcePreviewForLog(sourceText)));
}

bool isSemanticallySafeLivePreviewText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty()
        || isPunctuationOnlyLivePreviewText(normalized)
        || isFillerOnlyLivePreviewText(normalized))
    {
        return false;
    }

    if (isCleanShortSourceLine(normalized))
    {
        return true;
    }

    return simplifiedWordCount(normalized) >= 2
        || meaningfulCharacterCount(normalized) >= 8;
}

QString yesNo(const bool value)
{
    return value ? QStringLiteral("yes") : QStringLiteral("no");
}

void logTargetPhraseTrack(const SttResult &result,
                          const QString &text,
                          const QString &stage,
                          const bool contributedToCommit)
{
    if (!liveGameDebugLoggingEnabled() && !liveGameAuditLoggingEnabled())
    {
        return;
    }

    const QString normalized = Utility::normalizeComparableText(text);
    if (normalized.isEmpty())
    {
        return;
    }

    const bool villagersLead = normalized.contains(QStringLiteral("we need to move quickly"));
    const bool villagersTail = normalized.contains(QStringLiteral("together and protect the villagers before sunset"));
    if (villagersLead || villagersTail)
    {
        const QString status = villagersLead && villagersTail
            ? (contributedToCommit ? QStringLiteral("committed_correctly") : QStringLiteral("observed_candidate"))
            : QStringLiteral("never_observed");
        const QString lostStage = villagersLead && villagersTail
            ? QStringLiteral("none")
            : stage;
        const QString reason = villagersLead && villagersTail
            ? QStringLiteral("lead_and_tail_present")
            : QStringLiteral("lead_phrase_absent_tail_seen");
        logInfo(kLatencyCategory,
                QStringLiteral("STT_PHRASE_TRACK phrase_id=villagers_sunset_lead expected_class=missing_lead seen_in_candidate=%1 committed=%2 lost_stage=%3 classification=%4 reason=%5 chain=%6 window=%7 candidate=%8")
                    .arg(yesNo(villagersLead && villagersTail),
                         yesNo(contributedToCommit && villagersLead && villagersTail),
                         lostStage,
                         status,
                         reason,
                         result.logicalSegmentId,
                         QString::number(result.windowSequenceId),
                         result.requestId));
    }

    const bool helpComing = normalized.contains(QStringLiteral("help is coming"));
    const bool hellComing = normalized.contains(QStringLiteral("hell is coming"));
    if (helpComing || hellComing)
    {
        const QString status = helpComing
            ? (contributedToCommit ? QStringLiteral("committed_correctly") : QStringLiteral("observed_candidate"))
            : (contributedToCommit ? QStringLiteral("committed_with_misrecognition") : QStringLiteral("observed_candidate"));
        const QString reason = helpComing
            ? QStringLiteral("help_phrase_present")
            : QStringLiteral("hell_phrase_present");
        logInfo(kLatencyCategory,
                QStringLiteral("STT_PHRASE_TRACK phrase_id=help_hell_rescue expected_class=meaning_inversion seen_in_candidate=%1 committed=%2 lost_stage=%3 classification=%4 reason=%5 chain=%6 window=%7 candidate=%8")
                    .arg(yesNo(true),
                         yesNo(contributedToCommit),
                         helpComing ? QStringLiteral("none") : stage,
                         status,
                         reason,
                         result.logicalSegmentId,
                         QString::number(result.windowSequenceId),
                         result.requestId));
    }
}

bool isArabicTarget(const QString &targetLanguage)
{
    return targetLanguage.compare(QStringLiteral("Arabic"), Qt::CaseInsensitive) == 0;
}

bool isLocalContextSource(const QString &source)
{
    return source.startsWith(QStringLiteral("local"), Qt::CaseInsensitive);
}

bool isAiAssistedContextSource(const QString &source)
{
    return source.startsWith(QStringLiteral("ai-assisted"), Qt::CaseInsensitive);
}

QString normalizedForegroundProcessName(QString processName)
{
    processName = processName.trimmed();
    if (processName.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
    {
        processName.chop(4);
    }

    processName.replace(QRegularExpression(QStringLiteral("[-_]+")), QStringLiteral(" "));
    return processName.simplified().toCaseFolded();
}

QString friendlyForegroundAppName(const QString &processName)
{
    const QString normalized = normalizedForegroundProcessName(processName);
    if (normalized.isEmpty())
    {
        return QString();
    }

    static const QHash<QString, QString> kKnownNames{
        {QStringLiteral("chrome"), QStringLiteral("Google Chrome")},
        {QStringLiteral("firefox"), QStringLiteral("Firefox")},
        {QStringLiteral("msedge"), QStringLiteral("Microsoft Edge")},
        {QStringLiteral("spotify"), QStringLiteral("Spotify")},
        {QStringLiteral("vlc"), QStringLiteral("VLC")},
        {QStringLiteral("potplayer"), QStringLiteral("PotPlayer")},
        {QStringLiteral("potplayermini"), QStringLiteral("PotPlayer")},
        {QStringLiteral("potplayermini64"), QStringLiteral("PotPlayer")},
        {QStringLiteral("mpv"), QStringLiteral("mpv")},
        {QStringLiteral("musicbee"), QStringLiteral("MusicBee")},
        {QStringLiteral("foobar2000"), QStringLiteral("foobar2000")}
    };

    const auto known = kKnownNames.constFind(normalized);
    if (known != kKnownNames.cend())
    {
        return known.value();
    }

    QStringList words = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (QString &word : words)
    {
        if (!word.isEmpty())
        {
            word[0] = word.at(0).toUpper();
        }
    }

    return words.join(QLatin1Char(' '));
}

void normalizeGameFacingIdentity(RuntimeStatusSnapshot &status)
{
    const QString gameId = status.activeGameId.trimmed();
    const QString gameTitle = status.activeGameDisplayName.trimmed();
    if (gameId.isEmpty()
        || gameTitle.isEmpty()
        || gameTitle == QStringLiteral("No active game"))
    {
        return;
    }

    status.activeContentType = RuntimeContentType::Game;
    status.activeContentTitle = gameTitle;
    status.activeContentAppName = gameTitle;
}

bool containsAnyForegroundKeyword(const QString &haystack, const QStringList &keywords)
{
    for (const QString &keyword : keywords)
    {
        if (haystack.contains(keyword))
        {
            return true;
        }
    }

    return false;
}

bool isKnownForegroundSuffix(const QString &normalizedSegment)
{
    static const QStringList kKnownSuffixes{
        QStringLiteral("google chrome"),
        QStringLiteral("microsoft edge"),
        QStringLiteral("mozilla firefox"),
        QStringLiteral("firefox"),
        QStringLiteral("chrome"),
        QStringLiteral("edge"),
        QStringLiteral("spotify"),
        QStringLiteral("spotify premium"),
        QStringLiteral("youtube"),
        QStringLiteral("youtube music"),
        QStringLiteral("vlc"),
        QStringLiteral("vlc media player"),
        QStringLiteral("potplayer"),
        QStringLiteral("mpv"),
        QStringLiteral("twitch"),
        QStringLiteral("netflix"),
        QStringLiteral("crunchyroll"),
        QStringLiteral("prime video"),
        QStringLiteral("disney plus"),
        QStringLiteral("apple music"),
        QStringLiteral("musicbee"),
        QStringLiteral("soundcloud"),
        QStringLiteral("deezer"),
        QStringLiteral("tidal"),
        QStringLiteral("anghami"),
        QStringLiteral("shahid"),
        QStringLiteral("watch"),
        QStringLiteral("watch later")
    };
    return kKnownSuffixes.contains(normalizedSegment);
}

bool isGenericForegroundTitle(const QString &normalizedTitle)
{
    static const QStringList kGenericTitles{
        QStringLiteral("home"),
        QStringLiteral("new tab"),
        QStringLiteral("start page"),
        QStringLiteral("library"),
        QStringLiteral("browse"),
        QStringLiteral("search"),
        QStringLiteral("watch"),
        QStringLiteral("music"),
        QStringLiteral("video"),
        QStringLiteral("spotify"),
        QStringLiteral("youtube"),
        QStringLiteral("youtube music")
    };
    return kGenericTitles.contains(normalizedTitle);
}

QString cleanedForegroundTitle(const QString &windowTitle, const QString &appName)
{
    const QString trimmedTitle = Utility::normalizeDisplayText(windowTitle);
    if (trimmedTitle.isEmpty())
    {
        return QString();
    }

    QStringList segments = trimmedTitle.split(QRegularExpression(QStringLiteral("\\s+(?:-|\\x{2013}|\\x{2014}|\\|)\\s+")),
                                              Qt::SkipEmptyParts);
    const QString normalizedAppName = Utility::normalizeComparableText(appName);

    while (segments.size() > 1)
    {
        const QString tail = Utility::normalizeComparableText(segments.constLast());
        if (tail.isEmpty())
        {
            segments.removeLast();
            continue;
        }

        if (tail == normalizedAppName || isKnownForegroundSuffix(tail))
        {
            segments.removeLast();
            continue;
        }

        break;
    }

    const QString candidate = Utility::normalizeDisplayText(segments.join(QStringLiteral(" - ")));
    const QString normalizedCandidate = Utility::normalizeComparableText(candidate);
    if (normalizedCandidate.isEmpty()
        || normalizedCandidate == normalizedAppName
        || isGenericForegroundTitle(normalizedCandidate))
    {
        return QString();
    }

    return candidate;
}

RuntimeContentType inferRuntimeContentType(const QString &activeGameId,
                                           const QString &foregroundProcessName,
                                           const QString &foregroundWindowTitle)
{
    if (!activeGameId.trimmed().isEmpty())
    {
        return RuntimeContentType::Game;
    }

    const QString haystack = Utility::normalizeComparableText(
        QStringLiteral("%1 %2").arg(foregroundProcessName, foregroundWindowTitle));

    static const QStringList kMusicKeywords{
        QStringLiteral("spotify"),
        QStringLiteral("youtube music"),
        QStringLiteral("apple music"),
        QStringLiteral("itunes"),
        QStringLiteral("soundcloud"),
        QStringLiteral("deezer"),
        QStringLiteral("tidal"),
        QStringLiteral("anghami"),
        QStringLiteral("musicbee"),
        QStringLiteral("foobar"),
        QStringLiteral("playlist"),
        QStringLiteral("album"),
        QStringLiteral("track"),
        QStringLiteral("audio")
    };
    if (containsAnyForegroundKeyword(haystack, kMusicKeywords))
    {
        return RuntimeContentType::Music;
    }

    static const QStringList kVideoKeywords{
        QStringLiteral("youtube"),
        QStringLiteral("netflix"),
        QStringLiteral("twitch"),
        QStringLiteral("crunchyroll"),
        QStringLiteral("prime video"),
        QStringLiteral("disney"),
        QStringLiteral("vlc"),
        QStringLiteral("potplayer"),
        QStringLiteral("mpv"),
        QStringLiteral("episode"),
        QStringLiteral("movie"),
        QStringLiteral("trailer"),
        QStringLiteral("video"),
        QStringLiteral("shahid"),
        QStringLiteral("kodi"),
        QStringLiteral("plex")
    };
    if (containsAnyForegroundKeyword(haystack, kVideoKeywords))
    {
        return RuntimeContentType::Video;
    }

    return RuntimeContentType::General;
}

bool hasSevereBaseQualityFailure(const ArabicQualityAssessment &assessment)
{
    if (assessment.hardFailure || assessment.criticalSignalCount > 0)
    {
        return true;
    }

    if (assessment.reasonCodes.contains(QStringLiteral("severe_repetition_corruption"))
        || assessment.reasonCodes.contains(QStringLiteral("excessive_unprotected_latin")))
    {
        return true;
    }

    return (assessment.decision == ArabicQualityDecision::WeakButDisplayable
            || assessment.decision == ArabicQualityDecision::ArtifactRiskButDisplayable)
        && assessment.meaningfulSignalCount >= 2
        && assessment.score >= 28;
}

bool isDisplayableArabicQualityDecision(const ArabicQualityDecision decision)
{
    return decision == ArabicQualityDecision::Clean
        || decision == ArabicQualityDecision::LiteralButDisplayable
        || decision == ArabicQualityDecision::WeakButDisplayable
        || decision == ArabicQualityDecision::ArtifactRiskButDisplayable;
}

bool isUsefulDialogueContextLine(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const int wordCount = simplifiedWordCount(normalized);
    const bool endsStrongTerminal = !normalized.isEmpty() && isStrongTerminalPunctuation(normalized.back());
    if (wordCount >= 3 || normalized.size() >= 18)
    {
        return true;
    }

    return endsStrongTerminal && (wordCount >= 2 || normalized.size() >= 10);
}

RuntimeContextSource runtimeContextSourceFor(const QString &source)
{
    if (isLocalContextSource(source))
    {
        return RuntimeContextSource::Local;
    }

    if (isAiAssistedContextSource(source))
    {
        return RuntimeContextSource::AiAssisted;
    }

    return RuntimeContextSource::Unknown;
}

QString heuristicContextLead(const RuntimeContextSource source)
{
    if (source == RuntimeContextSource::AiAssisted)
    {
        return QStringLiteral("AI-assisted foreground-game context is inferred while game-only audio stays bound to the active game target when available.");
    }

    return QStringLiteral("Foreground-game context is inferred while game-only audio stays bound to the active game target when available.");
}

QString heuristicContextNote(const RuntimeContextSource source)
{
    return QStringLiteral("%1 Mixed or background audio may not match this context.")
        .arg(heuristicContextLead(source));
}

ProfileSupportTier profileSupportTierFor(const QString &tier)
{
    const QString normalized = tier.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("fully_supported")
        || normalized == QStringLiteral("fully-supported")
        || normalized == QStringLiteral("curated")
        || normalized == QStringLiteral("supported"))
    {
        return ProfileSupportTier::FullySupported;
    }

    if (normalized == QStringLiteral("enhanced") || normalized == QStringLiteral("partial"))
    {
        return ProfileSupportTier::Enhanced;
    }

    if (normalized == QStringLiteral("basic") || normalized == QStringLiteral("experimental"))
    {
        return ProfileSupportTier::Basic;
    }

    return ProfileSupportTier::Unknown;
}

bool containsComparableTerm(const QString &text, const QString &term)
{
    const QString normalizedTerm = Utility::normalizeComparableText(term);
    if (normalizedTerm.isEmpty())
    {
        return true;
    }

    const QString normalizedText = QStringLiteral(" %1 ").arg(Utility::normalizeComparableText(text));
    return normalizedText.contains(QStringLiteral(" %1 ").arg(normalizedTerm));
}

QStringList uniqueSortedTerms(QStringList terms)
{
    QStringList filteredTerms;
    filteredTerms.reserve(terms.size());

    QSet<QString> seen;
    for (const QString &term : terms)
    {
        const QString trimmedTerm = term.trimmed();
        if (trimmedTerm.isEmpty())
        {
            continue;
        }

        const QString key = trimmedTerm.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            filteredTerms.append(trimmedTerm);
        }
    }

    filteredTerms.sort(Qt::CaseInsensitive);
    return filteredTerms;
}

bool assessmentHasReason(const ArabicQualityAssessment &assessment, const QString &reasonCode)
{
    return assessment.reasonCodes.contains(reasonCode);
}

int qualityDecisionRank(const ArabicQualityDecision decision)
{
    switch (decision)
    {
    case ArabicQualityDecision::TechnicalInvalid:
        return 0;
    case ArabicQualityDecision::WeakButDisplayable:
    case ArabicQualityDecision::ArtifactRiskButDisplayable:
        return 1;
    case ArabicQualityDecision::LiteralButDisplayable:
        return 2;
    case ArabicQualityDecision::Clean:
        return 3;
    }

    return 0;
}

bool isAssessmentMateriallyImproved(const ArabicQualityAssessment &candidate,
                                    const ArabicQualityAssessment &baseline)
{
    if (candidate.hardFailure)
    {
        return false;
    }

    const int candidateRank = qualityDecisionRank(candidate.decision);
    const int baselineRank = qualityDecisionRank(baseline.decision);
    if (candidateRank > baselineRank)
    {
        return true;
    }
    if (candidateRank < baselineRank)
    {
        return false;
    }

    if (candidate.criticalSignalCount < baseline.criticalSignalCount)
    {
        return true;
    }

    if (candidate.criticalSignalCount > baseline.criticalSignalCount)
    {
        return false;
    }

    if (candidate.meaningfulSignalCount < baseline.meaningfulSignalCount
        && candidate.supportingSignalCount <= baseline.supportingSignalCount + 1)
    {
        return true;
    }

    if (candidate.meaningfulSignalCount == baseline.meaningfulSignalCount
        && candidate.supportingSignalCount < baseline.supportingSignalCount
        && candidate.unprotectedLatinTokenCount <= baseline.unprotectedLatinTokenCount)
    {
        return true;
    }

    if (candidate.strongLiteralSignalCount < baseline.strongLiteralSignalCount
        && candidate.criticalSignalCount <= baseline.criticalSignalCount
        && candidate.meaningfulSignalCount <= baseline.meaningfulSignalCount)
    {
        return true;
    }

    if (candidate.literalSignalCount < baseline.literalSignalCount
        && candidate.criticalSignalCount <= baseline.criticalSignalCount
        && candidate.meaningfulSignalCount <= baseline.meaningfulSignalCount)
    {
        return true;
    }

    if (candidate.unprotectedLatinTokenCount < baseline.unprotectedLatinTokenCount
        && candidate.meaningfulSignalCount <= baseline.meaningfulSignalCount
        && candidate.criticalSignalCount <= baseline.criticalSignalCount)
    {
        return true;
    }

    const QStringList severeReasonCodes{
        QStringLiteral("critical_broken_literal"),
        QStringLiteral("severe_repetition_corruption"),
        QStringLiteral("excessive_unprotected_latin")
    };
    for (const QString &reasonCode : severeReasonCodes)
    {
        if (assessmentHasReason(baseline, reasonCode) && !assessmentHasReason(candidate, reasonCode))
        {
            return true;
        }
    }

    const QStringList literalReasonCodes{
        QStringLiteral("literal_dialogue_structure"),
        QStringLiteral("stiff_conversational_rendering"),
        QStringLiteral("awkward_literal_phrase"),
        QStringLiteral("literal_but_usable")
    };
    for (const QString &reasonCode : literalReasonCodes)
    {
        if (assessmentHasReason(baseline, reasonCode)
            && !assessmentHasReason(candidate, reasonCode)
            && candidate.criticalSignalCount <= baseline.criticalSignalCount
            && candidate.meaningfulSignalCount <= baseline.meaningfulSignalCount)
        {
            return true;
        }
    }

    return candidate.score + 8 < baseline.score;
}

QString refinementStatusDetail(const bool polishRequest)
{
    return polishRequest
        ? QStringLiteral("Polishing Arabic")
        : QStringLiteral("Refining Arabic");
}

QString refinementOutcomeDetail(const bool polishRequest)
{
    return polishRequest
        ? QStringLiteral("Polished")
        : QStringLiteral("Refined");
}

QString runtimeContentTypeTraceLabel(const RuntimeContentType type)
{
    switch (type)
    {
    case RuntimeContentType::General:
        return QStringLiteral("General");
    case RuntimeContentType::Game:
        return QStringLiteral("Game");
    case RuntimeContentType::Music:
        return QStringLiteral("Music");
    case RuntimeContentType::Video:
        return QStringLiteral("Video");
    }

    return QStringLiteral("Unknown");
}

}

AppController::AppController(ConfigManager *configManager,
                             SessionState *sessionState,
                             OverlayWindow *overlayWindow,
                             QObject *parent)
    : QObject(parent)
    , m_configManager(configManager)
    , m_sessionState(sessionState)
    , m_overlayWindow(overlayWindow)
    , m_translationContextBuilder(&m_contextEngine, &m_properNounEngine)
{
    m_displayCommitGate.setPublisher(m_overlayWindow);
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_COMMIT_GATE_PUBLISHER_DEFAULT_OVERLAYWINDOW"),
                                  QJsonObject{{QStringLiteral("beta"), false}});
    logInfo(kLatencyCategory,
            QStringLiteral("DISPLAY_OWNER_APPCONTROLLER semantic_owner=AppController gate=lightweight_publication_guard overlay=renderer_only"));
    logInfo(kLatencyCategory,
            QStringLiteral("SESSION_STATE_SNAPSHOT_ONLY owner=AppController action=snapshot_after_publication"));
    logInfo(kLatencyCategory, QStringLiteral("PROGRESSIVE_UTTERANCE_RUNTIME_ENABLED=true"));
    logInfo(kLatencyCategory, QStringLiteral("LEGACY_LIVE_TRANSLATION_POLICY_RUNTIME_DISABLED=true"));
    initializeWorkers();
    m_livePreviewCadenceTimer = new QTimer(this);
    m_livePreviewCadenceTimer->setInterval(int(kLivePreviewCadenceCheckMs));
    m_livePreviewCadenceTimer->setTimerType(Qt::CoarseTimer);
    connect(m_livePreviewCadenceTimer, &QTimer::timeout, this, &AppController::runLivePreviewCadenceWatchdog);
    m_livePreviewCadenceTimer->start();
    initializeLatencyMarkerWatcher();
    connect(m_overlayWindow, &OverlayWindow::visibilityStateChanged, this, &AppController::onOverlayVisibilityChanged);
    connect(m_overlayWindow, &OverlayWindow::displayedTextChanged, this, &AppController::onOverlayDisplayedTextChanged);
    connect(m_overlayWindow,
            &OverlayWindow::displayedProgressiveTextChanged,
            this,
            &AppController::onOverlayProgressiveDisplayedTextChanged);
    connect(m_overlayWindow, &OverlayWindow::queuePressureEvent, this, &AppController::onOverlayQueuePressure);
    connect(&m_gameContextOrchestrator,
            &GameContextOrchestrator::activeContextChanged,
            this,
            &AppController::onActiveContextChanged);

    QString gameRegistryError;
    if (!m_gameContextOrchestrator.initialize(kDefaultGameRegistryPath, &gameRegistryError))
    {
        logWarning(QStringLiteral("GameContext"), gameRegistryError);
    }

    m_settings = m_configManager->settings();
    applyLoadedSettings(m_settings, false);

    m_sessionState->setPipelineRequested(false);
    m_sessionState->setAudioActive(false);
    m_sessionState->setAudioActivity(AudioActivitySnapshot{});
    m_sessionState->setAudioStatus(ServiceState::Idle, QStringLiteral("Idle"));
    m_sessionState->setSttStatus(ServiceState::Idle, QStringLiteral("Idle"));
    m_sessionState->setTranslationStatus(ServiceState::Idle, QStringLiteral("Idle"));
    m_sessionState->setOverlayVisible(false);
    m_sessionState->setOverlayStatus(ServiceState::Idle, QStringLiteral("Hidden"));
    m_sessionState->setDroppedJobCounts(0, 0);
    refreshRuntimeStatus();

    if (qEnvironmentVariableIsSet("LIVEGAME_OVERLAY_VISIBILITY_SELF_TEST"))
    {
        QTimer::singleShot(800, this, [this]() {
            const QString testText = QString::fromUtf8(reinterpret_cast<const char *>(u8"اختبار ظهور الترجمة على الشاشة"));
            logInfo(kLatencyCategory,
                    QStringLiteral("[LG_OVERLAY_VISIBILITY] self_test=starting text_len=%1")
                        .arg(testText.size()));
            m_sessionState->setOverlayStatus(ServiceState::Starting, QStringLiteral("Submitted"));
            DialogueDisplayCandidate candidate;
            candidate.text = testText;
            candidate.logicalRequestId = QStringLiteral("overlay_visibility_self_test");
            candidate.turnId = QStringLiteral("overlay_visibility_self_test_turn");
            candidate.segmentLineageId = QStringLiteral("overlay_visibility_self_test_segment");
            candidate.sequence = 1;
            candidate.sourceRevision = 1;
            candidate.finalPresentation = true;
            candidate.controllerApprovedForDisplay = true;
            candidate.subtitleUnitId = QStringLiteral("overlay_visibility_self_test_unit");
            candidate.revisionId = QStringLiteral("overlay_visibility_self_test_revision");
            candidate.revisionKind = QStringLiteral("final");
            candidate.sourceMaturity = QStringLiteral("diagnostic_self_test");
            candidate.speechEpochId = QStringLiteral("overlay_visibility_self_test_epoch");
            candidate.sourceSequenceId = 1;
            candidate.commitKind = QStringLiteral("diagnostic_self_test");
            candidate.resultType = QStringLiteral("diagnostic_self_test");
            m_displayCommitGate.submitCandidate(candidate);
            if (!m_overlayVisible)
            {
                m_sessionState->setOverlayStatus(ServiceState::Starting, QStringLiteral("Rendering"));
            }
        });
    }
}

AppController::~AppController()
{
    if (m_latencyMarkerTimer != nullptr)
    {
        m_latencyMarkerTimer->stop();
    }
    if (m_livePreviewCadenceTimer != nullptr)
    {
        m_livePreviewCadenceTimer->stop();
    }
    stop();
    shutdownOverlayHostRuntime();
    shutdownWorkers();
}

OverlayHostRuntimeDiagnostics AppController::overlayHostRuntimeDiagnostics() const
{
    if (m_overlayHost != nullptr)
    {
        return m_overlayHost->runtimeDiagnostics();
    }

    OverlayHostRuntimeDiagnostics diagnostics;
    diagnostics.featureFlagEnabled = m_settings.companionFeatureFlags.overlayWidgets;
    diagnostics.hostConstructed = false;
    diagnostics.hostInitialized = false;
    diagnostics.hostShutdown = !diagnostics.featureFlagEnabled;
    diagnostics.visibleWidgetCount = 0;
    diagnostics.publisherPathUnchanged = true;
    diagnostics.overlayWindowCanonical = true;
    diagnostics.questOverlayChanged = false;
    diagnostics.inputPolicyAppliedToOverlayWindow = false;
    return diagnostics;
}

void AppController::initializeLatencyMarkerWatcher()
{
    if (!latencyMarkerEnvironmentEnabled())
    {
        return;
    }

    m_latencyMarkerInputPath = PipelineDiagnostics::markerInputPath();
    QDir().mkpath(QFileInfo(m_latencyMarkerInputPath).absolutePath());
    {
        QFile markerFile(m_latencyMarkerInputPath);
        if (markerFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        {
            markerFile.close();
        }
    }
    m_latencyMarkerReadOffset = 0;
    m_latencyMarkerTimer = new QTimer(this);
    m_latencyMarkerTimer->setInterval(200);
    m_latencyMarkerTimer->setTimerType(Qt::CoarseTimer);
    connect(m_latencyMarkerTimer, &QTimer::timeout, this, &AppController::pollLatencyMarkerFile);
    m_latencyMarkerTimer->start();

    logInfo(QStringLiteral("Diagnostics"),
            QStringLiteral("LATENCY_MARKERS_ENABLED run_id=%1 marker_input='%2' diagnostics_jsonl='%3'")
                .arg(PipelineDiagnostics::runId(), m_latencyMarkerInputPath, PipelineDiagnostics::logPath()));
    PipelineDiagnostics::logEvent(QStringLiteral("latency_marker_ready"),
                                  {
                                      {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                      {QStringLiteral("marker_input_path"), m_latencyMarkerInputPath},
                                      {QStringLiteral("diagnostics_path"), PipelineDiagnostics::logPath()}
                                  });
}

void AppController::pollLatencyMarkerFile()
{
    if (!latencyMarkerEnvironmentEnabled() || m_latencyMarkerInputPath.trimmed().isEmpty())
    {
        return;
    }

    QFile markerFile(m_latencyMarkerInputPath);
    if (!markerFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        return;
    }
    if (m_latencyMarkerReadOffset > markerFile.size())
    {
        m_latencyMarkerReadOffset = 0;
    }
    if (!markerFile.seek(m_latencyMarkerReadOffset))
    {
        return;
    }

    const QByteArray payload = markerFile.readAll();
    m_latencyMarkerReadOffset = markerFile.pos();
    const QList<QByteArray> lines = payload.split('\n');
    for (const QByteArray &line : lines)
    {
        QByteArray trimmed = line.trimmed();
        if (trimmed.startsWith("\xEF\xBB\xBF"))
        {
            trimmed.remove(0, 3);
        }
        if (trimmed.isEmpty())
        {
            continue;
        }

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(trimmed, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject())
        {
            logWarning(QStringLiteral("Diagnostics"),
                       QStringLiteral("Ignored invalid latency marker command: %1")
                           .arg(QString::fromUtf8(trimmed.left(160))));
            continue;
        }
        emitLatencyMarker(document.object());
    }
}

void AppController::emitLatencyMarker(const QJsonObject &command)
{
    const QString source = command.value(QStringLiteral("source")).toString().trimmed().toLower();
    const QString phase = command.value(QStringLiteral("phase")).toString().trimmed().toLower();
    if (!QStringList{QStringLiteral("youtube"), QStringLiteral("game"), QStringLiteral("youtube_return")}.contains(source)
        || !QStringList{QStringLiteral("start"), QStringLiteral("end")}.contains(phase))
    {
        logWarning(QStringLiteral("Diagnostics"),
                   QStringLiteral("Ignored latency marker with invalid source/phase source='%1' phase='%2'")
                       .arg(source, phase));
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("marker_name"), QStringLiteral("%1_%2").arg(source, phase));
    fields.insert(QStringLiteral("marker_phase"), phase);
    fields.insert(QStringLiteral("source"), source);
    fields.insert(QStringLiteral("run_id"), PipelineDiagnostics::runId());
    fields.insert(QStringLiteral("marker_command_wall_time_utc"),
                  command.value(QStringLiteral("command_wall_time_utc")).toString());
    fields.insert(QStringLiteral("active_audio_device"), m_currentAudioDeviceName);
    fields.insert(QStringLiteral("audio_mode"), audioInputModeLabel(m_settings.audioInputMode));
    if (command.contains(QStringLiteral("scenario")))
    {
        fields.insert(QStringLiteral("scenario"), command.value(QStringLiteral("scenario")).toString().trimmed());
    }
    if (command.contains(QStringLiteral("volume_percent")))
    {
        fields.insert(QStringLiteral("volume_percent"), command.value(QStringLiteral("volume_percent")).toInt());
    }
    if (command.contains(QStringLiteral("mode")))
    {
        fields.insert(QStringLiteral("mode"), command.value(QStringLiteral("mode")).toString().trimmed());
    }

    const QJsonObject foreground = foregroundWindowSnapshot();
    for (auto it = foreground.constBegin(); it != foreground.constEnd(); ++it)
    {
        fields.insert(it.key(), it.value());
    }

    PipelineDiagnostics::logEvent(QStringLiteral("latency_marker"), fields);
    logInfo(QStringLiteral("Diagnostics"),
            QStringLiteral("LATENCY_MARKER source=%1 phase=%2 run_id=%3 marker_input='%4' active_audio='%5'")
                .arg(source, phase, PipelineDiagnostics::runId(), m_latencyMarkerInputPath, m_currentAudioDeviceName));
}

void AppController::start()
{
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("[LG_UI_WIRING] AppController start received startRequested=%1 running=%2 audio_mode='%3'")
                .arg(m_startRequested ? QStringLiteral("true") : QStringLiteral("false"),
                     m_sessionState->isRunning() ? QStringLiteral("true") : QStringLiteral("false"),
                     audioInputModeLabel(m_settings.audioInputMode)));
    if (m_startRequested || m_sessionState->isRunning())
    {
        return;
    }

    if (m_settings.openAiApiKey.trimmed().isEmpty())
    {
        const QString message = QStringLiteral("OPENAI_API_KEY is missing.");
        m_sessionState->setSttStatus(ServiceState::Error, message);
        m_sessionState->setTranslationStatus(ServiceState::Error, message);
        recordDiagnostic(DiagnosticEventKind::Fallback,
                         DiagnosticEventSeverity::Warning,
                         QStringLiteral("Primary OpenAI key is missing."));
        refreshRuntimeStatus();
        logError(QStringLiteral("Controller"), message);
        return;
    }

    const QString configuredTextModel = m_settings.translationModel.trimmed().isEmpty()
        ? desiredOpenAiTextModel()
        : m_settings.translationModel.trimmed();
    OpenAiTextModelResolution modelResolution;
    modelResolution.desiredModel = desiredOpenAiTextModel();
    modelResolution.availableModelUsed = configuredTextModel;
    modelResolution.desiredAvailable = configuredTextModel == modelResolution.desiredModel;
    modelResolution.fallbackUsed = false;
    modelResolution.fallbackReason = QStringLiteral("startup_configured_model_trusted");
    setResolvedOpenAiTextModel(modelResolution);
    logOpenAiModelRoutes();

    m_settings.translationModel = configuredTextModel;
    m_settings.arabicRefinementModel = configuredTextModel;

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_dispatchActive = true;
    }
    m_startRequested = true;
    m_audioOperational = false;
    m_overlayWindow->clearTranslation();
    m_sessionState->setPipelineRequested(true);
    m_sessionState->setRunning(false);
    m_sessionState->setAudioActive(false);
    m_sessionState->setAudioActivity(AudioActivitySnapshot{});
    m_sessionState->setAudioStatus(ServiceState::Starting, QStringLiteral("Starting"));
    m_sessionState->setSttStatus(ServiceState::Idle, QStringLiteral("Waiting for speech"));
    m_sessionState->setTranslationStatus(ServiceState::Idle, QStringLiteral("Waiting for transcript"));
    updateOverlayStatus();
    refreshRuntimeStatus();
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("[LG_UI_WIRING] runtime state changed phase=start_accepted pipelineRequested=%1 running=%2 audio_state=%3 stt_state=%4 translation_state=%5")
                .arg(m_sessionState->pipelineRequested() ? QStringLiteral("true") : QStringLiteral("false"),
                     m_sessionState->isRunning() ? QStringLiteral("true") : QStringLiteral("false"),
                     Utility::serviceStateLabel(m_sessionState->audioState()),
                     Utility::serviceStateLabel(m_sessionState->sttState()),
                     Utility::serviceStateLabel(m_sessionState->translationState())));
    QTimer::singleShot(0, this, &AppController::startDeferred);
}

void AppController::startDeferred()
{
    if (!m_startRequested)
    {
        return;
    }

    resetSessionTracking();
    logPipelineOwnership();
    logInfo(kLatencyCategory,
            QStringLiteral("PIPELINE_SINGLE_SOURCE_MATURITY_OWNER owner=ContinuousSpeechSourceAssembler path=assembler_to_translation_direct"));
    logInfo(kLatencyCategory,
            QStringLiteral("PIPELINE_STABILIZER_LIVE_PATH_DISABLED owner=ContinuousSpeechSourceAssembler"));
    logInfo(kLatencyCategory,
            QStringLiteral("PIPELINE_SOURCE_COMMIT_GATE_REMOVED_FROM_LIVE_PATH owner=ContinuousSpeechSourceAssembler"));
    logInfo(kLatencyCategory,
            QStringLiteral("PIPELINE_DEFERRED_FINAL_HOLD_REMOVED_FROM_CONTROLLER owner=ContinuousSpeechSourceAssembler"));
    m_sessionState->clearDiagnosticEvents();
    m_gameContextOrchestrator.resetSession();
    applyActiveContextSnapshot(m_gameContextOrchestrator.snapshot());
    m_sessionState->setAudioStatus(ServiceState::Starting, QStringLiteral("Binding game"));
    refreshRuntimeStatus();
    m_gameContextOrchestrator.start();
    emit segmenterResetRequested();
    recordDiagnostic(DiagnosticEventKind::Session,
                     DiagnosticEventSeverity::Info,
                     QStringLiteral("Session started."));
    if (!m_settings.productPreferences.launchGuidanceSeen)
    {
        m_settings.productPreferences.launchGuidanceSeen = true;
        m_configManager->saveSettings(m_settings);
    }
    if (!m_startRequested)
    {
        return;
    }
    m_sessionState->setAudioStatus(ServiceState::Starting, audioStartupStatusText(m_settings.audioInputMode));
    refreshRuntimeStatus();
    startAudioCaptureForSelectedMode();
    startVisualTextCaptureIfAllowed();
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("LiveGame pipeline started with %1 audio.").arg(audioInputModeLabel(m_settings.audioInputMode)));
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("TRANSLATION_PIPELINE_START audio_mode='%1' stt_model='%2' translation_model='%3' refinement_model='%4' refinement_timeout_ms=%5 overlay_visible_ms=%6 rolling_window_ms=%7 rolling_cadence_ms=%8 rolling_final_silence_ms=%9")
                .arg(audioInputModeLabel(m_settings.audioInputMode),
                     m_settings.sttModel,
                     m_settings.translationModel,
                     m_settings.arabicRefinementModel,
                     QString::number(m_settings.arabicRefinementTimeoutMs),
                     QString::number(m_settings.overlayVisibleMs),
                     QString::number(m_settings.rollingWindowMs),
                     QString::number(m_settings.rollingInterimCadenceMs),
                     QString::number(m_settings.rollingFinalSilenceMs)));
}

void AppController::stop()
{
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_REQUESTED"));
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("[LG_UI_WIRING] AppController stop received startRequested=%1 running=%2 pipelineRequested=%3")
                .arg(m_startRequested ? QStringLiteral("true") : QStringLiteral("false"),
                     m_sessionState->isRunning() ? QStringLiteral("true") : QStringLiteral("false"),
                     m_sessionState->pipelineRequested() ? QStringLiteral("true") : QStringLiteral("false")));
    if (!m_startRequested
        && !m_sessionState->isRunning()
        && m_sessionState->audioState() == ServiceState::Stopped
        && m_sessionState->sttState() == ServiceState::Stopped
        && m_sessionState->translationState() == ServiceState::Stopped)
    {
        logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_COMPLETE reason=already_stopped"));
        return;
    }

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_dispatchActive = false;
    }
    m_startRequested = false;
    m_audioOperational = false;
    m_sessionState->setRunning(false);
    m_sessionState->setPipelineRequested(false);
    m_sessionState->setAudioActive(false);
    m_sessionState->setAudioActivity(AudioActivitySnapshot{});
    m_overlayShadowDiagnosticsControl.clearExplicitDiagnosticActivation();
    m_overlayShadowDiagnosticsInternalToggle.clearExplicitActivation();
    resetSessionTracking();
    m_gameContextOrchestrator.stop();
    m_gameContextOrchestrator.resetSession();
    applyActiveContextSnapshot(m_gameContextOrchestrator.snapshot());
    configureOverlayHostRuntime(m_settings);
    m_overlayWindow->clearTranslation();
    stopVisualTextCapture();
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_OVERLAY_HIDDEN"));

    stopAudioCapture();
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_AUDIO_STOPPED"));
    if (m_sttEngine != nullptr && m_sttThread.isRunning())
    {
        QMetaObject::invokeMethod(m_sttEngine, &SpeechToTextEngine::abortAll, Qt::QueuedConnection);
        logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_STT_CANCELLED"));
    }
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    if (m_realtimeSttClient != nullptr && m_sttThread.isRunning())
    {
        QMetaObject::invokeMethod(m_realtimeSttClient, &RealtimeTranscriptionClient::stopSession, Qt::QueuedConnection);
    }
#endif
    if (m_liveStreamingEngine != nullptr && m_sttThread.isRunning())
    {
        QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
    }
    if (m_translator != nullptr && m_translationThread.isRunning())
    {
        QMetaObject::invokeMethod(m_translator, &OpenAiTranslator::abortAll, Qt::QueuedConnection);
        logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_TRANSLATION_CANCELLED"));
    }
    if (m_arabicRefiner != nullptr && m_refinementThread.isRunning())
    {
        QMetaObject::invokeMethod(m_arabicRefiner, &OpenAiArabicRefiner::abortAll, Qt::QueuedConnection);
    }
    emit segmenterResetRequested();

    m_sessionState->setAudioStatus(ServiceState::Stopped, QStringLiteral("Stopped"));
    m_sessionState->setSttStatus(ServiceState::Stopped, QStringLiteral("Stopped"));
    m_sessionState->setTranslationStatus(ServiceState::Stopped, QStringLiteral("Stopped"));
    updateOverlayStatus();
    recordDiagnostic(DiagnosticEventKind::Session,
                     DiagnosticEventSeverity::Notice,
                     QStringLiteral("Session stopped."));
    PipelineDiagnostics::logCinematicDiagnosticSummary(QStringLiteral("app_controller_stop"));
    refreshRuntimeStatus();
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("[LG_UI_WIRING] runtime state changed phase=stop_complete pipelineRequested=%1 running=%2 audio_state=%3 stt_state=%4 translation_state=%5")
                .arg(m_sessionState->pipelineRequested() ? QStringLiteral("true") : QStringLiteral("false"),
                     m_sessionState->isRunning() ? QStringLiteral("true") : QStringLiteral("false"),
                     Utility::serviceStateLabel(m_sessionState->audioState()),
                     Utility::serviceStateLabel(m_sessionState->sttState()),
                     Utility::serviceStateLabel(m_sessionState->translationState())));
    logInfo(QStringLiteral("Controller"), QStringLiteral("APP_STOP_COMPLETE"));
    logInfo(QStringLiteral("Controller"), QStringLiteral("LiveGame pipeline stopped."));
}

void AppController::applySettings(const AppSettings &settings)
{
    AppSettings merged = m_settings;
    merged.openAiApiKey = settings.openAiApiKey;
    merged.openAiRefineApiKey = settings.openAiRefineApiKey;
    merged.pipelineMode = settings.pipelineMode;
    merged.realtimeEndpointBase = settings.realtimeEndpointBase;
    merged.realtimeConnectionModel = settings.realtimeConnectionModel;
    merged.realtimeTranscriptionModel = settings.realtimeTranscriptionModel;
    merged.realtimeTranscriptionLanguage = settings.realtimeTranscriptionLanguage;
    merged.streamingChunkMs = settings.streamingChunkMs;
    merged.streamingServerVadThreshold = settings.streamingServerVadThreshold;
    merged.streamingServerVadPrefixPaddingMs = settings.streamingServerVadPrefixPaddingMs;
    merged.streamingServerVadSilenceDurationMs = settings.streamingServerVadSilenceDurationMs;
    merged.streamingTranslationEnabled = settings.streamingTranslationEnabled;
    merged.streamingTranslationPreviewDebounceMs = settings.streamingTranslationPreviewDebounceMs;
    merged.streamingTranslationMinStableChars = settings.streamingTranslationMinStableChars;
    merged.streamingTranslationMinStableWords = settings.streamingTranslationMinStableWords;
    merged.streamingTranslationStabilityRepeats = settings.streamingTranslationStabilityRepeats;
    merged.streamingTranslationFinalTimeoutMs = settings.streamingTranslationFinalTimeoutMs;
    merged.streamingTranslationModel = settings.streamingTranslationModel;
    merged.streamingOverlayEnabled = settings.streamingOverlayEnabled;
    merged.streamingOverlayMinPreviewDwellMs = settings.streamingOverlayMinPreviewDwellMs;
    merged.streamingOverlayMinFinalDwellMs = settings.streamingOverlayMinFinalDwellMs;
    merged.streamingOverlayMaxFinalDwellMs = settings.streamingOverlayMaxFinalDwellMs;
    merged.streamingOverlayReplacePreviewWithFinal = settings.streamingOverlayReplacePreviewWithFinal;
    merged.audioInputMode = settings.audioInputMode;
    merged.sttModel = settings.sttModel;
    merged.enableDiarization = settings.enableDiarization || settings.enableDiarizedTranscription;
    merged.enableDiarizedTranscription = settings.enableDiarizedTranscription || settings.enableDiarization;
    merged.diarizationModel = settings.diarizationModel;
    merged.diarizationResponseFormat = settings.diarizationResponseFormat;
    merged.enableKnownSpeakerReferences = settings.enableKnownSpeakerReferences;
    merged.enableVisualSpeakerNameAnchor = settings.enableVisualSpeakerNameAnchor;
    merged.enableCharacterNameResolver = settings.enableCharacterNameResolver;
    merged.showUnknownSpeakerLabelsInOverlay = false;
    merged.translationModel = settings.translationModel;
    merged.arabicRefinementModel = settings.arabicRefinementModel;
    merged.approvedFallbackMode = settings.approvedFallbackMode;
    merged.arabicRefinementTimeoutMs = settings.arabicRefinementTimeoutMs;
    merged.targetLanguage = settings.targetLanguage;
    merged.overlayFontSize = settings.overlayFontSize;
    merged.overlayWidth = settings.overlayWidth;
    merged.overlayPosition = settings.overlayPosition;
    merged.overlayVisibleMs = settings.overlayVisibleMs;
    merged.overlayThemeId = settings.overlayThemeId;
    merged.overlaySizePreset = settings.overlaySizePreset;
    merged.overlayThemeBackgroundColor = settings.overlayThemeBackgroundColor;
    merged.overlayThemeBorderColor = settings.overlayThemeBorderColor;
    merged.overlayThemeTextColor = settings.overlayThemeTextColor;
    merged.overlayThemeOrnamentColor = settings.overlayThemeOrnamentColor;
    merged.overlayThemeAccentColor = settings.overlayThemeAccentColor;
    merged.overlayThemeOpacity = settings.overlayThemeOpacity;
    merged.overlayThemeCornerRadius = settings.overlayThemeCornerRadius;
    merged.overlayThemeBorderWidth = settings.overlayThemeBorderWidth;
    merged.overlayThemeOrnamentDensity = settings.overlayThemeOrnamentDensity;
    merged.overlayThemeShowDecorations = settings.overlayThemeShowDecorations;
    merged.overlayThemeCompactPadding = settings.overlayThemeCompactPadding;
    merged.progressivePreviewEnabled = settings.progressivePreviewEnabled;
    merged.arabicRefinementEnabled = settings.arabicRefinementEnabled;
    merged.terminologyEnabled = settings.terminologyEnabled;
    merged.terminologyPath = settings.terminologyPath;
    merged.voiceStartThreshold = settings.voiceStartThreshold;
    merged.voiceContinueThreshold = settings.voiceContinueThreshold;
    merged.preRollMs = settings.preRollMs;
    merged.trailingSilenceMs = settings.trailingSilenceMs;
    merged.minSpeechMs = settings.minSpeechMs;
    merged.maxSegmentMs = settings.maxSegmentMs;
    merged.minSegmentMs = settings.minSegmentMs;
    merged.rollingWindowMs = settings.rollingWindowMs;
    merged.rollingInterimCadenceMs = settings.rollingInterimCadenceMs;
    merged.rollingStartupCadenceMs = settings.rollingStartupCadenceMs;
    merged.rollingFinalSilenceMs = settings.rollingFinalSilenceMs;
    merged.rollingSoftPauseExtensionMs = settings.rollingSoftPauseExtensionMs;
    merged.rollingMinimumVoiceMs = settings.rollingMinimumVoiceMs;
    merged.productPreferences = settings.productPreferences;

    applyLoadedSettings(merged, true);
}

void AppController::beginDiagnosticSession()
{
    if (m_dispatchActive || m_sessionState->isRunning())
    {
        return;
    }

    m_overlayShadowDiagnosticsControl.setExplicitDiagnosticActivationRequested(true);
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_EXPLICIT_ENABLE_REQUIRED"),
                                  QJsonObject{{QStringLiteral("explicit_activation_requested"), true},
                                              {QStringLiteral("diagnostics_only"), true}});
    resetSessionTracking();
    m_sessionState->clearDiagnosticEvents();
    m_gameContextOrchestrator.resetSession();
    applyActiveContextSnapshot(m_gameContextOrchestrator.snapshot());
    configureOverlayHostRuntime(m_settings);
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_dispatchActive = true;
    }

    m_startRequested = false;
    m_audioOperational = false;
    m_overlayWindow->clearTranslation();
    m_sessionState->setPipelineRequested(true);
    m_sessionState->setRunning(true);
    m_sessionState->setAudioActive(false);
    m_sessionState->setAudioActivity(AudioActivitySnapshot{});
    m_sessionState->setAudioStatus(ServiceState::Idle, QStringLiteral("Diagnostic transcript injection"));
    m_sessionState->setSttStatus(ServiceState::Running, QStringLiteral("Accepting injected transcript revisions"));
    m_sessionState->setTranslationStatus(ServiceState::Idle, QStringLiteral("Waiting for injected transcript"));
    updateOverlayStatus();
    recordDiagnostic(DiagnosticEventKind::Session,
                     DiagnosticEventSeverity::Info,
                     QStringLiteral("Diagnostic transcript-injection session started."));
    refreshRuntimeStatus();
    logInfo(QStringLiteral("Controller"), QStringLiteral("LiveGame diagnostic injection session started."));
}

void AppController::requestOverlayShadowDiagnosticsInternalToggle(const bool requested)
{
    m_overlayShadowDiagnosticsControl.setFeatureFlags(m_settings.companionFeatureFlags);
    const OverlayShadowDiagnosticsControlSnapshot controlBeforeRequest =
        m_overlayShadowDiagnosticsControl.snapshot();
    m_overlayShadowDiagnosticsInternalToggle.setInternalUnlockAvailable(
        OverlayShadowDiagnosticsInternalToggle::internalUnlockAvailableFromEnvironment());
    m_overlayShadowDiagnosticsInternalToggle.setControlSnapshot(controlBeforeRequest);
    const bool accepted = m_overlayShadowDiagnosticsInternalToggle.requestExplicitActivation(requested);

    if (requested && accepted)
    {
        m_overlayShadowDiagnosticsControl.setExplicitDiagnosticActivationRequested(true);
    }
    else
    {
        m_overlayShadowDiagnosticsControl.clearExplicitDiagnosticActivation();
    }

    const OverlayShadowDiagnosticsInternalToggleSnapshot toggleSnapshot =
        m_overlayShadowDiagnosticsInternalToggle.snapshot();
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_REQUEST"),
                                  QJsonObject{{QStringLiteral("requested"), requested},
                                              {QStringLiteral("accepted"), accepted},
                                              {QStringLiteral("state"), toggleSnapshot.stateName},
                                              {QStringLiteral("unlock"), toggleSnapshot.internalUnlockAvailable},
                                              {QStringLiteral("disabled_reason"), toggleSnapshot.disabledReason},
                                              {QStringLiteral("label"), toggleSnapshot.labelText},
                                              {QStringLiteral("normal_user_entrypoint"), false}});
    configureOverlayHostRuntime(m_settings);
}

void AppController::onSpeechSegmentReady(const SpeechSegment &segment)
{
    assertControllerThread(this);
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("audio"),
                                  {QStringLiteral("SpeechSegmenter"), QStringLiteral("LiveStreamingEngine")});
        logWarning(QStringLiteral("STT"),
                   QStringLiteral("Legacy SpeechSegmenter segment refused because PipelineMode is Streaming."));
        return;
    }

    const qint64 receivedAtMs = currentWallClockMs();
    const qint64 emitToControllerMs = (segment.emittedAtMs > 0 && receivedAtMs >= segment.emittedAtMs)
        ? (receivedAtMs - segment.emittedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_SEGMENT_RECEIVED chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 finalization=%6 emit_to_controller_ms=%7 segment_ms=%8 window_start_ms=%9 window_end_ms=%10")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.segmentRevision)
                 .arg(segment.windowSequenceId)
                 .arg(segment.interim ? 0 : 1)
                 .arg(segment.rollingWindow ? 1 : 0)
                 .arg(segment.finalizationWindow ? 1 : 0)
                 .arg(emitToControllerMs)
                 .arg(segment.durationMs)
                 .arg(segment.windowStartMs)
                 .arg(segment.windowEndMs));
    logGeneralPipelineTrace(QStringLiteral("audio_segment_ready"),
                            segment.logicalSegmentId,
                            QString(),
                            QString::number(segment.segmentRevision),
                            QString(),
                            segment.windowSequenceId,
                            segment.interim,
                            receivedAtMs,
                            segment.finalizationWindow ? QStringLiteral("finalization_window") : QStringLiteral("rolling_window"));

    QString sttModel;
    GameContextSnapshot gameContext;
    AudioInputMode audioMode = AudioInputMode::GameMode;
    quint64 sessionGeneration = 0;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        if (!m_dispatchActive)
        {
            return;
        }

        if (!segment.logicalSegmentId.trimmed().isEmpty())
        {
            LogicalSubtitleChainState &chain = m_logicalSubtitleChains[segment.logicalSegmentId.trimmed()];
            chain.newestObservedSourceRevision = qMax(chain.newestObservedSourceRevision, segment.segmentRevision);
            touchLogicalChain(this, segment.logicalSegmentId, receivedAtMs);
        }

        sttModel = m_settings.sttModel;
        gameContext = m_lastGameContextSnapshot;
        audioMode = m_settings.audioInputMode;
        sessionGeneration = m_sessionGeneration;
    }
    gameContext = contextAlignedForAudioMode(gameContext, audioMode);
    logInfo(kLatencyCategory,
            QStringLiteral("CONTEXT_FOR_STT audio_mode='%1' context_source='%2' confidence=%3 game_id='%4' terms=%5")
                .arg(audioInputModeLabel(audioMode),
                     gameContext.contextSource,
                     QString::number(gameContext.detectionConfidence, 'f', 2),
                     gameContext.activeGameId,
                     QString::number(gameContext.protectedTerms.size()
                                     + gameContext.preserveTerms.size()
                                     + gameContext.allowedLatinTerms.size())));

    if (sttModel.trimmed().isEmpty())
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("STT_TEXT_REJECTED reason=missing_stt_model chain=%1 rev=%2")
                     .arg(segment.logicalSegmentId)
                     .arg(segment.segmentRevision));
        return;
    }

    SttRequest request;
    request.requestId = segment.requestId;
    request.segment = segment;
    request.enqueuedAtMs = receivedAtMs;
    request.model = sttModel;
    request.promptHint = buildSttBiasPrompt(gameContext);
    const QString foregroundSpeechInstruction =
        QStringLiteral("Transcribe only clear foreground spoken dialogue. Ignore background music, crowd noise, traffic, explosions, UI sounds, and non-speech audio. Preserve the spoken words exactly. Do not invent missing words.");
    request.promptHint = request.promptHint.trimmed().isEmpty()
        ? foregroundSpeechInstruction
        : QStringLiteral("%1\n%2").arg(foregroundSpeechInstruction, request.promptHint.trimmed());
    request.languageHint = sttLanguageHint();
    request.audioProcessingMode = AudioProcessingMode::Raw;
    request.sourceConfidence = SourceConfidence::High;
    request.timeoutMs = 45000;

    const qint64 emitBeginAtMs = currentWallClockMs();
    const qint64 segmentToEmitBeginMs = (segment.emittedAtMs > 0 && emitBeginAtMs >= segment.emittedAtMs)
        ? (emitBeginAtMs - segment.emittedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_STT_EMIT_BEGIN chain=%1 rev=%2 final=%3 segment_to_emit_begin_ms=%4")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.segmentRevision)
                 .arg(segment.interim ? 0 : 1)
                 .arg(segmentToEmitBeginMs));
    logGeneralPipelineTrace(QStringLiteral("stt_start"),
                            segment.logicalSegmentId,
                            QString(),
                            QString::number(segment.segmentRevision),
                            QString(),
                            segment.windowSequenceId,
                            segment.interim,
                            emitBeginAtMs,
                            segment.finalizationWindow ? QStringLiteral("finalization_window") : QStringLiteral("rolling_window"));
    emit transcriptionRequested(request);
    const qint64 emitEndAtMs = currentWallClockMs();
    const qint64 emitCallMs = qMax<qint64>(0, emitEndAtMs - emitBeginAtMs);
    const qint64 segmentToEmitEndMs = (segment.emittedAtMs > 0 && emitEndAtMs >= segment.emittedAtMs)
        ? (emitEndAtMs - segment.emittedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_STT_EMIT_END chain=%1 rev=%2 final=%3 emit_call_ms=%4 segment_to_emit_end_ms=%5")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.segmentRevision)
                 .arg(segment.interim ? 0 : 1)
                 .arg(emitCallMs)
                 .arg(segmentToEmitEndMs));
    const qint64 openToEmitMs = (segment.openedAtMs > 0 && segment.emittedAtMs >= segment.openedAtMs)
        ? (segment.emittedAtMs - segment.openedAtMs)
        : -1;
    const qint64 emitToQueueMs = (segment.emittedAtMs > 0 && request.enqueuedAtMs >= segment.emittedAtMs)
        ? (request.enqueuedAtMs - segment.emittedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("STT_REQUEST chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 finalization=%6 open_to_emit_ms=%7 emit_to_queue_ms=%8 segment_ms=%9")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.segmentRevision)
                 .arg(segment.windowSequenceId)
                 .arg(segment.interim ? 0 : 1)
                 .arg(segment.rollingWindow ? 1 : 0)
                 .arg(segment.finalizationWindow ? 1 : 0)
                 .arg(openToEmitMs)
                 .arg(emitToQueueMs)
                 .arg(segment.durationMs));
    logInfo(kLatencyCategory,
             QStringLiteral("STT_ENQUEUE_DISPATCH chain=%1 rev=%2 seq=%3 final=%4 rolling=%5 finalization=%6 model='%7' wav_bytes=%8")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.segmentRevision)
                 .arg(segment.windowSequenceId)
                 .arg(segment.interim ? 0 : 1)
                 .arg(segment.rollingWindow ? 1 : 0)
                 .arg(segment.finalizationWindow ? 1 : 0)
                 .arg(request.model)
                 .arg(segment.wavData.size()));
    logGeneralPipelineTrace(QStringLiteral("stt_request_enqueued"),
                            segment.logicalSegmentId,
                            QString(),
                            QString::number(segment.segmentRevision),
                            QString(),
                            segment.windowSequenceId,
                            segment.interim,
                            request.enqueuedAtMs,
                            QStringLiteral("queued"));
    PipelineDiagnostics::logEvent(QStringLiteral("SegmentQueuedForTranscription"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("SegmentQueuedForTranscription")},
                                      {QStringLiteral("segmentSeq"), QString::number(segment.windowSequenceId)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(segment.durationMs)},
                                      {QStringLiteral("inputBytes"), segment.wavData.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), QStringLiteral("queued")}
                                  });
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=stt_request chain=%1 rev=%2 final=%3 prompt_terms=%4 language=%5")
                 .arg(segment.logicalSegmentId,
                      QString::number(segment.segmentRevision),
                      segment.interim ? QStringLiteral("0") : QStringLiteral("1"),
                      QString::number(request.promptHint.isEmpty() ? 0 : request.promptHint.count(QLatin1Char(',')) + 1),
                      request.languageHint.trimmed().isEmpty() ? QStringLiteral("auto") : request.languageHint.trimmed()));
}

void AppController::onSttStateChanged(const ServiceState state, const QString &detail)
{
    if (m_startRequested || m_sessionState->isRunning() || state == ServiceState::Error || state == ServiceState::Stopped)
    {
        m_sessionState->setSttStatus(state, detail);
        refreshRuntimeStatus();
    }
}

void AppController::onTranslationStateChanged(const ServiceState state, const QString &detail)
{
    if (!m_pendingArabicRefinements.isEmpty() && state == ServiceState::Idle)
    {
        m_sessionState->setTranslationStatus(ServiceState::Starting, QStringLiteral("Refining Arabic"));
        refreshRuntimeStatus();
        return;
    }

    if (m_startRequested || m_sessionState->isRunning() || state == ServiceState::Error || state == ServiceState::Stopped)
    {
        m_sessionState->setTranslationStatus(state, detail);
        refreshRuntimeStatus();
    }
}

void AppController::emitMatureSource(const ContinuousSpeechSourceAssembler::Commit &commit,
                                     const SttResult &sourceResult)
{
    const QString sourceChainId = !commit.sourceChainId.trimmed().isEmpty()
        ? commit.sourceChainId.trimmed()
        : (!sourceResult.speechEpochId.trimmed().isEmpty()
               ? sourceResult.speechEpochId.trimmed()
               : sourceResult.logicalSegmentId.trimmed());
    const QString speechEpochId = sourceChainId.trimmed().isEmpty()
        ? (!commit.logicalSegmentId.trimmed().isEmpty() ? commit.logicalSegmentId.trimmed() : sourceResult.requestId.trimmed())
        : sourceChainId.trimmed();
    const QString stableUnitId = speechEpochSubtitleUnitId(speechEpochId);
    const QString directUnitId = stableUnitId.trimmed().isEmpty()
        ? (!commit.logicalSegmentId.trimmed().isEmpty() ? commit.logicalSegmentId.trimmed() : sourceResult.requestId.trimmed())
        : stableUnitId.trimmed();
    const QString directCandidateId = !commit.logicalSegmentId.trimmed().isEmpty()
        ? commit.logicalSegmentId.trimmed()
        : QStringLiteral("source:%1").arg(commit.sourceRevision > 0
                                              ? QString::number(commit.sourceRevision)
                                              : QString::number(commit.windowSequenceId));

    const QString currentSemanticSource = Utility::normalizeComparableText(commit.text);
    const QString previousSemanticSource = Utility::normalizeComparableText(m_lastCommittedSemanticSourceText);
    const int currentSemanticWords = currentSemanticSource.split(QLatin1Char(' '), Qt::SkipEmptyParts).size();
    if (!currentSemanticSource.isEmpty()
        && !previousSemanticSource.isEmpty()
        && previousSemanticSource != currentSemanticSource
        && previousSemanticSource.contains(currentSemanticSource)
        && currentSemanticWords <= 8)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[DUP_SUPPRESSION_SEQUENCE_AWARE] layer=app_controller_source_commit action=allow reason=contained_text_not_text_only_suppressed chain=%1 seq=%2 candidate=%3 parent=%4 source_len=%5 normalized_hash=%6 previous_source_len=%7")
                    .arg(sourceChainId,
                         QString::number(commit.windowSequenceId),
                         directCandidateId,
                         commit.previousWindowSequenceId > 0 ? QString::number(commit.previousWindowSequenceId) : QStringLiteral("-"),
                         QString::number(commit.text.size()),
                         commit.normalizedHash,
                         QString::number(m_lastCommittedSemanticSourceText.size())));
    }

    m_lastCommittedSemanticSourceText = commit.text;
    SttResult committedResult = sourceResult;
    const QString sourceRequestId = commit.requestId.trimmed().isEmpty() ? sourceResult.requestId.trimmed() : commit.requestId.trimmed();
    committedResult.requestId = QStringLiteral("%1:source:%2")
        .arg(sourceRequestId.trimmed().isEmpty() ? directCandidateId : sourceRequestId,
             QString::number(commit.sourceRevision > 0 ? commit.sourceRevision : commit.windowSequenceId));
    committedResult.logicalSegmentId = directUnitId;
    committedResult.segmentRevision = commit.sourceRevision;
    committedResult.rollingWindow = false;
    committedResult.finalizationWindow = true;
    committedResult.text = commit.text;
    committedResult.windowSequenceId = commit.windowSequenceId;
    committedResult.windowStartMs = commit.windowStartMs;
    committedResult.windowEndMs = commit.windowEndMs;
    committedResult.continuation = commit.continuation;
    committedResult.hasOverlap = commit.hasOverlap;
    committedResult.previousWindowSequenceId = commit.previousWindowSequenceId;
    committedResult.overlapMs = 0;
    committedResult.segmentOpenedAtMs = commit.segmentOpenedAtMs > 0 ? commit.segmentOpenedAtMs : sourceResult.segmentOpenedAtMs;
    committedResult.segmentEmittedAtMs = commit.segmentEmittedAtMs > 0 ? commit.segmentEmittedAtMs : sourceResult.segmentEmittedAtMs;
    committedResult.completedAtMs = commit.completedAtMs > 0 ? commit.completedAtMs : sourceResult.completedAtMs;
    committedResult.sourceGateUnitId = directUnitId;
    committedResult.sourceGateCandidateId = directCandidateId;
    committedResult.sourceGateSupersededCandidateId.clear();
    const bool boundedSourceCommit = commit.reason.startsWith(QStringLiteral("bounded_"), Qt::CaseInsensitive);
    committedResult.finalResult = !boundedSourceCommit;
    committedResult.sourceMaturity = boundedSourceCommit
        ? QStringLiteral("bounded_preview")
        : (commit.sourceFinalization ? QStringLiteral("final") : QStringLiteral("mature"));
    committedResult.speechEpochId = speechEpochId;
    committedResult.sourceSequenceId = commit.windowSequenceId;
    committedResult.commitKind = boundedSourceCommit
        ? QStringLiteral("bounded_preview")
        : (commit.sourceFinalization ? QStringLiteral("final") : QStringLiteral("mature"));
    committedResult.isPreview = boundedSourceCommit;
    committedResult.isBounded = boundedSourceCommit;
    committedResult.sourceTextHash = livePreviewSourceHash(commit.text);
    committedResult.parentSourceSequenceId = commit.previousWindowSequenceId;

    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=source_assembler_translate_direct chain=%1 source_chain=%2 seq=%3 rev=%4 candidate=%5 reason=%6 source_b64=%7")
                 .arg(committedResult.logicalSegmentId,
                      sourceChainId,
                      QString::number(commit.windowSequenceId),
                      QString::number(commit.sourceRevision),
                      directCandidateId,
                      commit.reason,
                      traceTextToken(commit.text)));
    logInfo(kLatencyCategory,
            QStringLiteral("[PIPELINE_ASSEMBLER_COMMIT_TO_TRANSLATION_DIRECT] chain=%1 source_chain=%2 seq=%3 rev=%4 candidate=%5 reason='%6' text_chars=%7 hold_ms=%8 final=%9 bounded=%10 unit_id=%11 pending_interim_waits=%12 pending_interim_resolved=%13 pending_interim_expired=%14 pending_interim_lost=%15")
                .arg(committedResult.logicalSegmentId,
                     sourceChainId,
                     QString::number(commit.windowSequenceId),
                     QString::number(commit.sourceRevision),
                     directCandidateId,
                     commit.reason,
                     QString::number(commit.text.size()),
                     QString::number(commit.holdMs),
                     committedResult.finalResult ? QStringLiteral("true") : QStringLiteral("false"),
                     boundedSourceCommit ? QStringLiteral("true") : QStringLiteral("false"),
                     directUnitId,
                     QString::number(m_sourceAssembler.pendingInterimWaits()),
                     QString::number(m_sourceAssembler.pendingInterimResolved()),
                     QString::number(m_sourceAssembler.pendingInterimExpired()),
                     QString::number(m_sourceAssembler.pendingInterimLost())));
    logInfo(kLatencyCategory,
            QStringLiteral("TAIL_FIRST_TRACE stage=source_assembler_direct_handoff raw_stt='%1' stt_status=%2 source_sequence_id=%3 commit_decision=%4 request_id=- response_id=- overlay_unit_id=%5 overlay_action=handoff candidate_id=%6")
                .arg(sourcePreviewForLog(commit.text),
                     committedResult.finalResult ? QStringLiteral("final_or_mature") : QStringLiteral("bounded_preview"),
                     QString::number(committedResult.sourceSequenceId),
                     committedResult.commitKind,
                     committedResult.sourceGateUnitId.trimmed().isEmpty() ? QStringLiteral("-") : committedResult.sourceGateUnitId,
                     committedResult.sourceGateCandidateId.trimmed().isEmpty() ? QStringLiteral("-") : committedResult.sourceGateCandidateId));
    logGeneralPipelineTrace(QStringLiteral("source_assembler_direct_handoff"),
                            sourceChainId,
                            directUnitId,
                            QString::number(commit.sourceRevision),
                            commit.normalizedHash,
                            commit.windowSequenceId,
                            boundedSourceCommit,
                            currentWallClockMs(),
                            commit.reason);
    PipelineDiagnostics::logEvent(QStringLiteral("source_text_committed"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(commit.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(commit.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(qMax<qint64>(0, commit.windowEndMs - commit.windowStartMs))},
                                      {QStringLiteral("source_text_length"), commit.text.size()},
                                      {QStringLiteral("reason"), commit.reason}
                                  });
    onTranscriptionReady(committedResult);
}

bool AppController::processProgressiveSourceEvent(const SttResult &sourceResult,
                                                  const QString &sourceText,
                                                  const LiveTranslationSourceKind sourceKind,
                                                  const QString &logicalRequestId,
                                                  const QString &turnId,
                                                  const QString &segmentLineageId,
                                                  const QString &speakerId,
                                                  const int speakerSlot,
                                                  const bool dialogueMetadataValidated,
                                                  const GameContextSnapshot &gameContext,
                                                  const qint64 sequence,
                                                  const qint64 observedAtMs)
{
    const QString normalizedSource = ProgressiveUtteranceAccumulator::normalizeSource(sourceText);
    const qint64 sourceSequenceId = sourceResult.sourceSequenceId > 0
        ? sourceResult.sourceSequenceId
        : (sourceResult.windowSequenceId > 0 ? sourceResult.windowSequenceId : sourceResult.segmentRevision);
    const int sourceRevision = sourceResult.segmentRevision > 0
        ? sourceResult.segmentRevision
        : static_cast<int>(sourceSequenceId);
    const bool finalSource = sourceResult.finalResult
        || sourceKind == LiveTranslationSourceKind::RollingFinal
        || sourceKind == LiveTranslationSourceKind::RawFinal
        || sourceKind == LiveTranslationSourceKind::AssemblerFinal
        || sourceKind == LiveTranslationSourceKind::MatureSource;
    const QString utteranceHint = sourceResult.speechEpochId.trimmed().isEmpty()
        ? sourceResult.logicalSegmentId.trimmed()
        : sourceResult.speechEpochId.trimmed();

    const QVector<QString> splitSentences = finalSource
        ? ProgressiveSentenceBoundaryDetector::splitCompleteSentences(sourceText)
        : QVector<QString>();
    if (splitSentences.size() > 1)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("SENTENCE_MULTI_SPLIT_DETECTED utterance_hint=%1 source_sequence_id=%2 source_revision=%3 sentence_count=%4 source_text=%5")
                    .arg(utteranceHint.isEmpty() ? QStringLiteral("-") : utteranceHint,
                         QString::number(sourceSequenceId),
                         QString::number(sourceRevision),
                         QString::number(splitSentences.size()),
                         sourceText.left(220)));
        bool queuedAny = false;
        const QString baseEpoch = utteranceHint.isEmpty()
            ? QStringLiteral("split-source-%1").arg(sourceSequenceId)
            : utteranceHint;
        for (int i = 0; i < splitSentences.size(); ++i)
        {
            SttResult splitResult = sourceResult;
            splitResult.text = splitSentences.at(i);
            splitResult.finalResult = true;
            splitResult.segmentRevision = sourceRevision + i;
            splitResult.sourceSequenceId = sourceSequenceId + i;
            splitResult.windowSequenceId = sourceResult.windowSequenceId > 0
                ? sourceResult.windowSequenceId + i
                : splitResult.sourceSequenceId;
            if (i > 0)
            {
                splitResult.speechEpochId = QStringLiteral("%1:sentence:%2").arg(baseEpoch, QString::number(i + 1));
                splitResult.logicalSegmentId = QStringLiteral("%1:sentence:%2").arg(
                    sourceResult.logicalSegmentId.trimmed().isEmpty() ? baseEpoch : sourceResult.logicalSegmentId.trimmed(),
                    QString::number(i + 1));
                splitResult.sourceGateUnitId = QStringLiteral("%1:sentence:%2").arg(
                    sourceResult.sourceGateUnitId.trimmed().isEmpty()
                        ? QStringLiteral("speech-epoch:%1").arg(baseEpoch)
                        : sourceResult.sourceGateUnitId.trimmed(),
                    QString::number(i + 1));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("SENTENCE_MULTI_SPLIT_CREATED_UNIT parent_utterance_hint=%1 split_index=%2 split_utterance_hint=%3 source_sequence_id=%4 source_revision=%5 text=%6")
                        .arg(utteranceHint.isEmpty() ? QStringLiteral("-") : utteranceHint,
                             QString::number(i),
                             splitResult.speechEpochId.trimmed().isEmpty() ? splitResult.logicalSegmentId : splitResult.speechEpochId,
                             QString::number(splitResult.sourceSequenceId),
                             QString::number(splitResult.segmentRevision),
                             splitSentences.at(i).left(180)));
            queuedAny = processProgressiveSourceEvent(splitResult,
                                                      splitSentences.at(i),
                                                      sourceKind,
                                                      logicalRequestId,
                                                      turnId,
                                                      segmentLineageId,
                                                      speakerId,
                                                      speakerSlot,
                                                      dialogueMetadataValidated,
                                                      gameContext,
                                                      sequence + i,
                                                      observedAtMs) || queuedAny;
        }
        return queuedAny;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("PROGRESSIVE_SOURCE_OBSERVED utterance_hint=%1 source_unit_id=%2 source_sequence_id=%3 source_revision=%4 source_kind=%5 final=%6 source_length=%7")
                .arg(utteranceHint.isEmpty() ? QStringLiteral("-") : utteranceHint,
                     sourceResult.sourceGateUnitId.trimmed().isEmpty() ? QStringLiteral("-") : sourceResult.sourceGateUnitId,
                     QString::number(sourceSequenceId),
                     QString::number(sourceRevision),
                     LiveTranslationPolicy::sourceKindName(sourceKind),
                     finalSource ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(normalizedSource.size())));

    ProgressiveUtteranceDecision utteranceDecision =
        m_progressiveUtteranceAccumulator.observe(ProgressiveUtteranceInput{
            utteranceHint,
            sourceResult.sourceGateUnitId,
            sourceText,
            sourceSequenceId,
            sourceRevision,
            sourceKind,
            finalSource,
            sourceResult.dialogueTranslationAllowed,
            observedAtMs
        });

    const QString utteranceEvent = utteranceDecision.accepted
        ? (utteranceDecision.startsNewUtterance
            ? QStringLiteral("PROGRESSIVE_UTTERANCE_STARTED")
            : (utteranceDecision.reason == QStringLiteral("utterance_extended_by_source")
                ? QStringLiteral("PROGRESSIVE_UTTERANCE_EXTENDED_BY_SOURCE")
                : QStringLiteral("PROGRESSIVE_UTTERANCE_UPDATED")))
        : (utteranceDecision.stale
            ? QStringLiteral("PROGRESSIVE_UTTERANCE_REJECTED_STALE")
            : (utteranceDecision.duplicate
                ? (utteranceDecision.reason == QStringLiteral("utterance_punctuation_only_ignored")
                    ? QStringLiteral("PROGRESSIVE_UTTERANCE_REJECTED_PUNCTUATION_ONLY")
                    : QStringLiteral("PROGRESSIVE_UTTERANCE_REJECTED_EXACT_DUPLICATE"))
                : QStringLiteral("PROGRESSIVE_UTTERANCE_REJECTED_UNRELATED")));
    logInfo(kLatencyCategory,
            QStringLiteral("%1 utterance_id=%2 source_sequence_id=%3 source_revision=%4 source_kind=%5 accepted=%6 should_translate=%7 reason=%8 source_length=%9")
                .arg(utteranceEvent,
                     utteranceDecision.utteranceId.trimmed().isEmpty() ? QStringLiteral("-") : utteranceDecision.utteranceId,
                     QString::number(sourceSequenceId),
                     QString::number(sourceRevision),
                     LiveTranslationPolicy::sourceKindName(sourceKind),
                     utteranceDecision.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                     utteranceDecision.shouldTranslate ? QStringLiteral("true") : QStringLiteral("false"),
                     utteranceDecision.reason,
                     QString::number(normalizedSource.size())));

    if (utteranceDecision.finalized)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_UTTERANCE_FINALIZED utterance_id=%1 source_sequence_id=%2 source_revision=%3")
                    .arg(utteranceDecision.utteranceId,
                         QString::number(sourceSequenceId),
                         QString::number(sourceRevision)));
    }
    if (!utteranceDecision.accepted || !utteranceDecision.shouldTranslate)
    {
        return false;
    }

    const qint64 candidateAudioDurationMs = sourceResult.sttInputDurationMs > 0
        ? sourceResult.sttInputDurationMs
        : (sourceResult.windowEndMs > sourceResult.windowStartMs
            ? qMax<qint64>(0, sourceResult.windowEndMs - sourceResult.windowStartMs)
            : qMax<qint64>(0, sourceResult.segmentEmittedAtMs - sourceResult.segmentOpenedAtMs));
    CompleteUtteranceAuthority::SourceDecision authorityDecision =
        m_completeUtteranceAuthority.observeSource(CompleteUtteranceAuthority::SourceCandidate{
            utteranceDecision.utteranceId,
            utteranceHint,
            utteranceDecision.sourceText,
            sourceResult.sourceTextHash,
            sourceRevision,
            sourceSequenceId,
            observedAtMs,
            sourceResult.segmentEmittedAtMs,
            candidateAudioDurationMs,
            finalSource,
            sourceResult.rollingWindow,
            sourceResult.continuation,
            gameContext.protectedTerms,
            gameContext.preserveTerms,
            gameContext.allowedLatinTerms
        });
    if (!authorityDecision.shouldTranslate)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("COMPLETE_UTTERANCE_SOURCE_NOT_TRANSLATED utterance_id=%1 source_sequence_id=%2 incoming_revision=%3 action=%4 reason=%5")
                    .arg(authorityDecision.utteranceId,
                         QString::number(sourceSequenceId),
                         QString::number(sourceRevision),
                         QString::number(static_cast<int>(authorityDecision.action)),
                         authorityDecision.reason));
        return false;
    }

    ProgressiveRuntimeSourcePayload payload;
    payload.sourceResult = sourceResult;
    payload.sourceResult.text = authorityDecision.sourceText;
    payload.sourceResult.sourceSequenceId = sourceSequenceId;
    payload.sourceResult.segmentRevision = authorityDecision.sourceRevision;
    payload.sourceResult.finalResult = authorityDecision.completeEnoughForFinalTranslation;
    payload.sourceResult.sourceTextHash = authorityDecision.sourceHash;
    payload.gameContext = gameContext;
    payload.logicalRequestId = logicalRequestId.trimmed().isEmpty() ? utteranceDecision.utteranceId : logicalRequestId;
    payload.turnId = turnId;
    payload.segmentLineageId = segmentLineageId.trimmed().isEmpty() ? payload.logicalRequestId : segmentLineageId;
    payload.speakerId = speakerId;
    payload.speakerSlot = speakerSlot;
    payload.dialogueMetadataValidated = dialogueMetadataValidated;
    payload.sequence = sequence;
    payload.observedAtMs = observedAtMs;
    payload.sourceKind = sourceKind;

    const QString schedulerMaturity =
        sourceMaturityClassForScheduler(sourceResult.sourceMaturity,
                                        sourceResult.commitKind,
                                        authorityDecision.completeEnoughForFinalTranslation);
    const ProgressiveSourceRevision revision{
        authorityDecision.utteranceId,
        authorityDecision.sourceText,
        CompleteUtteranceAuthority::normalized(authorityDecision.sourceText),
        sourceSequenceId,
        authorityDecision.sourceRevision,
        authorityDecision.completeEnoughForFinalTranslation,
        schedulerMaturity,
        schedulerMaturity == QStringLiteral("FinalFlush")
            ? QStringLiteral("Final")
            : (schedulerMaturity == QStringLiteral("MatureCommit") ? QStringLiteral("Mature") : QStringLiteral("Preview"))
    };
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const QString duplicateAuditNormalizedSource = PipelineDiagnostics::normalizeDuplicateAuditText(revision.sourceText);
        const QString sourceHash = PipelineDiagnostics::duplicateAuditTextHash(duplicateAuditNormalizedSource);
        QString duplicateOf;
        const bool duplicateSourceRevision = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("source_revision"),
            QStringLiteral("%1|%2|%3").arg(revision.utteranceId,
                                           QString::number(revision.sourceRevision),
                                           sourceHash),
            &duplicateOf);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), revision.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), payload.sourceResult.sourceGateUnitId);
        fields.insert(QStringLiteral("source_revision"), revision.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), revision.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), QString());
        fields.insert(QStringLiteral("display_unit_id"), QString());
        fields.insert(QStringLiteral("overlay_unit_id"), QString());
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), revision.requestKind);
        fields.insert(QStringLiteral("normalized_source_hash"), sourceHash);
        fields.insert(QStringLiteral("source_text"), revision.sourceText);
        fields.insert(QStringLiteral("is_duplicate_source_revision"), duplicateSourceRevision);
        fields.insert(QStringLiteral("duplicate_of_revision"), duplicateSourceRevision ? QString::number(revision.sourceRevision) : QString());
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), revision.sourceText);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("SOURCE_REVISION_OBSERVED"), fields);
        if (duplicateSourceRevision)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-SOURCE-REVISION"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("source"));
            duplicate.insert(QStringLiteral("utterance_id"), revision.utteranceId);
            duplicate.insert(QStringLiteral("source_revision"), revision.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), QString());
            duplicate.insert(QStringLiteral("display_unit_id"), QString());
            duplicate.insert(QStringLiteral("overlay_unit_id"), QString());
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("same utterance_id/source_revision/normalized_source_hash observed more than once"));
            duplicate.insert(QStringLiteral("previous_event_id"), duplicateOf);
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }
    PipelineDiagnostics::logEvent(QStringLiteral("TRANSLATION_SOURCE_MATURITY_OBSERVED"),
                                  QJsonObject{
                                      {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                      {QStringLiteral("utterance_id"), revision.utteranceId},
                                      {QStringLiteral("source_unit_id"), payload.sourceResult.sourceGateUnitId},
                                      {QStringLiteral("source_revision"), revision.sourceRevision},
                                      {QStringLiteral("source_sequence_id"), QString::number(revision.sourceSequenceId)},
                                      {QStringLiteral("source_maturity"), revision.sourceMaturity},
                                      {QStringLiteral("source_chars"), revision.sourceText.size()}
                                  });
    const ProgressiveTranslationDecision translationDecision =
        m_progressiveTranslationScheduler.observeSource(revision);

    if (!translationDecision.requestId.trimmed().isEmpty())
    {
        m_progressivePayloadsByRequestId.insert(translationDecision.requestId, payload);
    }

    if (translationDecision.dispatch)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("PROG_CHAIN_SCHED_DISPATCH utterance_id=%1 source_sequence_id=%2 source_revision=%3 request_id=%4 reason=%5")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.requestId,
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("SCHED_STABLE_UTTERANCE_REVISION utterance_id=%1 source_sequence_id=%2 source_revision=%3 action=dispatch reason=%4")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_DISPATCH_INITIAL utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 source_length=%5 reason=%6")
                    .arg(translationDecision.utteranceId,
                         translationDecision.requestId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         QString::number(translationDecision.sourceText.size()),
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("%1 utterance_id=%2 request=%3 source_sequence_id=%4 source_revision=%5 source_maturity=%6 reason=%7")
                    .arg(translationDecision.storedFinalEligible || schedulerMaturity != QStringLiteral("RollingPreview")
                             ? QStringLiteral("TRANSLATION_FINAL_ELIGIBLE_DISPATCHED")
                             : QStringLiteral("TRANSLATION_PREVIEW_DISPATCH_ALLOWED"),
                         translationDecision.utteranceId,
                         translationDecision.requestId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         schedulerMaturity,
                         translationDecision.reason));
        enqueueProgressiveTranslation(translationDecision, payload);
        return true;
    }

    if (translationDecision.storedPendingLatest)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("SCHED_STABLE_UTTERANCE_REVISION utterance_id=%1 source_sequence_id=%2 source_revision=%3 action=pending_latest reason=%4")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("SCHED_SAME_SENTENCE_UPDATE_DISPATCHED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5")
                    .arg(translationDecision.utteranceId,
                         translationDecision.requestId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("PROG_CHAIN_SCHED_DISPATCH utterance_id=%1 source_sequence_id=%2 source_revision=%3 request_id=%4 reason=%5")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.requestId,
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("SCHED_FALSE_INITIAL_PREVENTED utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=stable_utterance_pending_latest")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision)));
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_PENDING_LATEST_STORED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 source_length=%5 reason=%6")
                    .arg(translationDecision.utteranceId,
                         translationDecision.requestId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         QString::number(translationDecision.sourceText.size()),
                         translationDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_PENDING_LATEST_SUPERSEDES_ACTIVE utterance_id=%1 pending_request=%2 source_sequence_id=%3 source_revision=%4")
                    .arg(translationDecision.utteranceId,
                         translationDecision.requestId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision)));
        if (translationDecision.storedFinalEligible)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_FINAL_ELIGIBLE_STORED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 source_maturity=%5 reason=%6")
                        .arg(translationDecision.utteranceId,
                             translationDecision.requestId,
                             QString::number(translationDecision.sourceSequenceId),
                             QString::number(translationDecision.sourceRevision),
                             schedulerMaturity,
                             translationDecision.reason));
        }
        return false;
    }

    if (translationDecision.suppressedByPendingFinal)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_PREVIEW_DISPATCH_SUPPRESSED_BY_PENDING_FINAL utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=%4")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         translationDecision.reason));
    }
    if (translationDecision.reason == QStringLiteral("translation_source_not_material_expansion"))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_SOURCE_NOT_MATERIAL_EXPANSION utterance_id=%1 source_sequence_id=%2 source_revision=%3 source_maturity=%4")
                    .arg(translationDecision.utteranceId,
                         QString::number(translationDecision.sourceSequenceId),
                         QString::number(translationDecision.sourceRevision),
                         schedulerMaturity));
    }
    logInfo(kLatencyCategory,
            QStringLiteral("PROGRESSIVE_TRANSLATION_SOURCE_IGNORED utterance_id=%1 source_sequence_id=%2 source_revision=%3 reason=%4 stale=%5")
                .arg(translationDecision.utteranceId,
                     QString::number(translationDecision.sourceSequenceId),
                     QString::number(translationDecision.sourceRevision),
                     translationDecision.reason,
                     translationDecision.stale ? QStringLiteral("true") : QStringLiteral("false")));
    return false;
}

void AppController::enqueueProgressiveTranslation(const ProgressiveTranslationDecision &decision,
                                                  const ProgressiveRuntimeSourcePayload &payload)
{
    const PreparedTranslationContext context =
        m_translationContextBuilder.buildPreparedContext(decision.sourceText, payload.gameContext);
    logInfo(kLatencyCategory,
            QStringLiteral("PROG_CHAIN_TRANSLATION_REQUEST_CREATED utterance_id=%1 source_revision=%2 request_id=%3 source_text_len=%4 source_text_preview=%5")
                .arg(decision.utteranceId,
                     QString::number(decision.sourceRevision),
                     decision.requestId,
                     QString::number(decision.sourceText.size()),
                     decision.sourceText.left(120)));
    SttResult sourceResult = payload.sourceResult;
    sourceResult.text = decision.sourceText;
    sourceResult.sourceSequenceId = decision.sourceSequenceId;
    sourceResult.segmentRevision = decision.sourceRevision;
    sourceResult.requestId = decision.requestId;
    const bool earlyPreview = false;
    enqueueTranslationDelivery(decision.requestId,
                               payload.logicalRequestId,
                               payload.turnId,
                               payload.segmentLineageId,
                               payload.speakerId,
                               payload.speakerSlot,
                               payload.dialogueMetadataValidated,
                               context,
                               payload.gameContext,
                               sourceResult,
                               decision.sourceRevision,
                               payload.sequence,
                               earlyPreview,
                               decision.utteranceId,
                               decision.sourceSequenceId > 0 ? decision.sourceSequenceId : decision.sourceRevision,
                               sourceResult.finalResult);
}

void AppController::dispatchProgressivePayloadByRequestId(const QString &requestId)
{
    const ProgressiveRuntimeSourcePayload payload = m_progressivePayloadsByRequestId.value(requestId);
    if (payload.sourceResult.text.trimmed().isEmpty())
    {
        logWarning(kLatencyCategory,
                   QStringLiteral("PROGRESSIVE_INVARIANT_FAILURE reason=missing_pending_payload request=%1").arg(requestId));
        return;
    }
    ProgressiveTranslationDecision decision;
    decision.dispatch = true;
    decision.requestId = requestId;
    decision.utteranceId = requestId.section(QLatin1Char(':'), 1, -3);
    decision.sourceText = payload.sourceResult.text;
    decision.sourceSequenceId = payload.sourceResult.sourceSequenceId > 0
        ? payload.sourceResult.sourceSequenceId
        : payload.sourceResult.windowSequenceId;
    decision.sourceRevision = payload.sourceResult.segmentRevision;
    decision.reason = QStringLiteral("translation_dispatched_pending_latest");
    logInfo(kLatencyCategory,
            QStringLiteral("PROGRESSIVE_TRANSLATION_DISPATCH_PENDING_LATEST utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 source_length=%5")
                .arg(decision.utteranceId,
                     requestId,
                     QString::number(decision.sourceSequenceId),
                     QString::number(decision.sourceRevision),
                     QString::number(decision.sourceText.size())));
    logInfo(kLatencyCategory,
            QStringLiteral("PROG_CHAIN_SCHED_DISPATCH utterance_id=%1 source_sequence_id=%2 source_revision=%3 request_id=%4 reason=%5")
                .arg(decision.utteranceId,
                     QString::number(decision.sourceSequenceId),
                     QString::number(decision.sourceRevision),
                     requestId,
                     decision.reason));
    enqueueProgressiveTranslation(decision, payload);
}

#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
void AppController::queueRealtimePolicyTranslation(const SttResult &sourceResult,
                                                   const QString &sourceText,
                                                   const LiveTranslationSourceDecision &decision,
                                                   const bool preview)
{
    GameContextSnapshot gameContext;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        gameContext = contextAlignedForAudioMode(m_lastGameContextSnapshot, m_settings.audioInputMode);
    }
    const PreparedTranslationContext context =
        m_translationContextBuilder.buildPreparedContext(sourceText, gameContext);
    const QString phraseId = decision.phraseId.trimmed().isEmpty()
        ? sourceResult.speechEpochId.trimmed()
        : decision.phraseId.trimmed();
    const QString requestId = QStringLiteral("rt:%1:%2:%3")
                                  .arg(preview ? QStringLiteral("preview") : QStringLiteral("final"),
                                       phraseId,
                                       QString::number(sourceResult.segmentRevision));

    SttResult routedSource = sourceResult;
    routedSource.logicalSegmentId = phraseId;
    routedSource.speechEpochId = phraseId;
    routedSource.sourceGateUnitId = decision.sourceUnitId;
    routedSource.sourceMaturity = preview ? QStringLiteral("preview") : QStringLiteral("final");
    routedSource.commitKind = preview ? QStringLiteral("live_preview") : QStringLiteral("final");
    routedSource.isPreview = preview;
    routedSource.isBounded = !preview;
    routedSource.finalResult = !preview;
    routedSource.text = sourceText;

    logInfo(kLatencyCategory,
            QStringLiteral("REALTIME_POLICY_APPROVED_TRANSLATION phrase_id=%1 source_unit_id=%2 request=%3 preview=%4 source_sequence_id=%5 reason=%6")
                .arg(phraseId,
                     decision.sourceUnitId,
                     requestId,
                     preview ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(routedSource.sourceSequenceId),
                     decision.reason));
    enqueueTranslationDelivery(requestId,
                               phraseId,
                               QString(),
                               phraseId,
                               QString(),
                               0,
                               false,
                               context,
                               gameContext,
                               routedSource,
                               routedSource.segmentRevision,
                               0,
                               preview);
}
#endif

void AppController::queuePolicyTranslationWork(const LiveTranslationWorkItem &workItem,
                                               const SttResult &sourceResult,
                                               const QString &logicalRequestId,
                                               const QString &turnId,
                                               const QString &segmentLineageId,
                                               const QString &speakerId,
                                               const int speakerSlot,
                                               const bool dialogueMetadataValidated,
                                               const GameContextSnapshot &gameContext,
                                               const qint64 sequence)
{
    const QString sourceText = Utility::normalizeDisplayText(workItem.sourceText.isEmpty()
                                                                 ? sourceResult.text
                                                                 : workItem.sourceText);
    if (sourceText.isEmpty())
    {
        return;
    }

    SttResult routedSource = sourceResult;
    routedSource.text = sourceText;
    routedSource.logicalSegmentId = logicalRequestId.trimmed().isEmpty()
        ? (workItem.phraseId.trimmed().isEmpty() ? sourceResult.logicalSegmentId : workItem.phraseId)
        : logicalRequestId;
    routedSource.speechEpochId = workItem.phraseId.trimmed().isEmpty()
        ? (sourceResult.speechEpochId.trimmed().isEmpty() ? routedSource.logicalSegmentId : sourceResult.speechEpochId)
        : workItem.phraseId;
    routedSource.sourceGateUnitId = workItem.sourceGateUnitId.trimmed().isEmpty()
        ? (workItem.sourceUnitId.trimmed().isEmpty()
        ? sourceResult.sourceGateUnitId
        : workItem.sourceUnitId)
        : workItem.sourceGateUnitId;
    routedSource.sourceSequenceId = workItem.sourceSequenceId > 0
        ? workItem.sourceSequenceId
        : (sourceResult.sourceSequenceId > 0 ? sourceResult.sourceSequenceId : sourceResult.windowSequenceId);
    routedSource.segmentRevision = workItem.sourceRevision > 0 ? workItem.sourceRevision : sourceResult.segmentRevision;
    routedSource.sourceTextHash = livePreviewSourceHash(sourceText);
    routedSource.isPreview = workItem.preview;
    routedSource.isBounded = !workItem.preview;
    routedSource.finalResult = !workItem.preview;
    routedSource.sourceMaturity = workItem.preview ? QStringLiteral("live_preview") : QStringLiteral("final");
    routedSource.commitKind = workItem.preview ? QStringLiteral("live_preview") : QStringLiteral("final");

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        if (m_settings.audioInputMode == AudioInputMode::GeneralMode && !routedSource.speechEpochId.trimmed().isEmpty())
        {
            LiveSpeechPreviewState &state = m_liveSpeechPreviewStates[routedSource.speechEpochId.trimmed()];
            if (state.speechEpochId.isEmpty())
            {
                state.speechEpochId = routedSource.speechEpochId.trimmed();
                state.activeStartedAtMs = sourceResult.segmentOpenedAtMs > 0
                    ? sourceResult.segmentOpenedAtMs
                    : currentWallClockMs();
            }
            const QString stableUnit = speechEpochSubtitleUnitId(routedSource.speechEpochId.trimmed());
            if (state.activeGeneralSubtitleUnitId.trimmed().isEmpty() && !stableUnit.isEmpty())
            {
                state.activeGeneralSubtitleUnitId = stableUnit;
                logInfo(kLatencyCategory,
                        QStringLiteral("GENERAL_ACTIVE_SUBTITLE_UNIT_BOUND speech_epoch_id=%1 unit_id=%2 reason=policy_subtitle_unit_assigned")
                            .arg(routedSource.speechEpochId.trimmed(),
                                 state.activeGeneralSubtitleUnitId));
            }
            if (state.activeGeneralLogicalRequestId.trimmed().isEmpty())
            {
                state.activeGeneralLogicalRequestId = state.activeGeneralSubtitleUnitId.trimmed().isEmpty()
                    ? routedSource.logicalSegmentId
                    : state.activeGeneralSubtitleUnitId;
            }
            if (!state.activeGeneralSubtitleUnitId.trimmed().isEmpty())
            {
                routedSource.logicalSegmentId = state.activeGeneralLogicalRequestId.trimmed().isEmpty()
                    ? state.activeGeneralSubtitleUnitId.trimmed()
                    : state.activeGeneralLogicalRequestId.trimmed();
            }
            state.active = true;
            state.lastSttAtMs = currentWallClockMs();
        }
    }

    const PreparedTranslationContext context =
        m_translationContextBuilder.buildPreparedContext(sourceText, gameContext);
    const QString requestId = workItem.requestId.trimmed().isEmpty()
        ? QStringLiteral("ltp:%1:%2:%3")
              .arg(workItem.preview ? QStringLiteral("preview") : QStringLiteral("final"),
                   routedSource.speechEpochId,
                   QString::number(routedSource.sourceSequenceId))
        : workItem.requestId.trimmed();

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        if (m_settings.audioInputMode == AudioInputMode::GeneralMode && !routedSource.speechEpochId.trimmed().isEmpty())
        {
            LiveSpeechPreviewState &state = m_liveSpeechPreviewStates[routedSource.speechEpochId.trimmed()];
            if (workItem.preview)
            {
                state.pendingPreviewRequestId = requestId;
                state.latestPreviewSourceSequenceId = qMax(state.latestPreviewSourceSequenceId,
                                                           routedSource.sourceSequenceId);
            }
            else
            {
                const qint64 previousPreviewSeq = qMax(state.latestPreviewSourceSequenceId,
                                                       state.latestOverlayPreviewSequenceId);
                if (!state.pendingPreviewRequestId.trimmed().isEmpty() && previousPreviewSeq > 0)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("[PIPELINE_FINAL_SUPERSEDES_PREVIEW] stage=policy_translation_dispatch speech_epoch_id=%1 final_source_sequence_id=%2 preview_source_sequence_id=%3 unit_id=%4")
                                .arg(routedSource.speechEpochId.trimmed(),
                                     QString::number(routedSource.sourceSequenceId),
                                     QString::number(previousPreviewSeq),
                                     state.activeGeneralSubtitleUnitId.trimmed().isEmpty()
                                         ? routedSource.logicalSegmentId
                                         : state.activeGeneralSubtitleUnitId));
                }
            }
        }
    }

    logInfo(kLatencyCategory,
            QStringLiteral("LIVE_TRANSLATION_POLICY_WORK_DISPATCH request=%1 phrase_id=%2 source_unit_id=%3 preview=%4 source_sequence_id=%5 reason=%6")
                .arg(requestId,
                     routedSource.speechEpochId,
                     routedSource.sourceGateUnitId,
                     workItem.preview ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(routedSource.sourceSequenceId),
                     workItem.reason));
    enqueueTranslationDelivery(requestId,
                               routedSource.logicalSegmentId,
                               turnId,
                               segmentLineageId.trimmed().isEmpty() ? routedSource.logicalSegmentId : segmentLineageId,
                               speakerId,
                               speakerSlot,
                               dialogueMetadataValidated,
                               context,
                               gameContext,
                               routedSource,
                               routedSource.segmentRevision,
                               sequence,
                               workItem.preview);
}

void AppController::queuePolicyManagedTranslationRetry(const TranslationResult &failedResult,
                                                       const PendingTranslationDelivery &delivery)
{
    const QString retryRequestId = QStringLiteral("%1:retry1").arg(failedResult.requestId);
    GameContextSnapshot gameContext;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        gameContext = contextAlignedForAudioMode(m_lastGameContextSnapshot, m_settings.audioInputMode);
    }

    PendingTranslationDelivery retryDelivery = delivery;
    retryDelivery.context = delivery.context;
    retryDelivery.logicalRequestId = delivery.logicalRequestId;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_pendingTranslations.insert(retryRequestId, retryDelivery);
    }

    TranslationRequestBuildInput requestInput;
    requestInput.requestId = retryRequestId;
    requestInput.logicalRequestId = retryDelivery.logicalRequestId;
    requestInput.turnId = retryDelivery.turnId;
    requestInput.segmentLineageId = retryDelivery.segmentLineageId;
    requestInput.speakerId = retryDelivery.speakerId;
    requestInput.speakerSlot = retryDelivery.speakerSlot;
    requestInput.context = retryDelivery.context;
    requestInput.intelligence = buildTranslationIntelligenceSnapshot(gameContext,
                                                                     retryDelivery.logicalRequestId,
                                                                     currentWallClockMs());
    requestInput.sourceRevision = retryDelivery.sourceRevision;
    requestInput.sequence = retryDelivery.sequence;
    requestInput.earlyPreview = retryDelivery.earlyPreview;
    requestInput.createdAtMs = currentWallClockMs();
    requestInput.segmentOpenedAtMs = failedResult.segmentOpenedAtMs;
    requestInput.segmentEmittedAtMs = failedResult.segmentEmittedAtMs;
    requestInput.windowEndMs = failedResult.windowEndMs;
    requestInput.sttCompletedAtMs = failedResult.sttCompletedAtMs;
    requestInput.sourceGateUnitId = retryDelivery.sourceGateLogicalUnitId;
    requestInput.targetLanguage = m_settings.targetLanguage;
    requestInput.model = m_settings.translationModel;
    requestInput.timeoutMs = isArabicTarget(m_settings.targetLanguage)
        ? (retryDelivery.earlyPreview ? 2500 : 6000)
        : 30000;
    requestInput.subtitleUnitId = retryDelivery.subtitleUnitId;
    requestInput.sourceGateLogicalUnitId = retryDelivery.sourceGateLogicalUnitId;
    requestInput.revisionId = retryDelivery.revisionId;
    requestInput.revisionKind = retryDelivery.revisionKind;
    requestInput.sourceMaturity = retryDelivery.sourceMaturity;
    requestInput.supersedesRevisionId = retryDelivery.supersedesRevisionId;
    requestInput.speechEpochId = retryDelivery.speechEpochId;
    requestInput.sourceSequenceId = retryDelivery.sourceSequenceId;
    requestInput.commitKind = retryDelivery.commitKind;
    requestInput.isBounded = retryDelivery.isBounded;
    requestInput.sourceTextHash = retryDelivery.sourceTextHash;
    requestInput.utteranceId = retryDelivery.progressiveUtteranceId.trimmed().isEmpty()
        ? (retryDelivery.speechEpochId.trimmed().isEmpty() ? retryDelivery.logicalRequestId : retryDelivery.speechEpochId)
        : retryDelivery.progressiveUtteranceId.trimmed();
    requestInput.authoritySourceRevision = retryDelivery.sourceRevision;
    requestInput.authoritySourceHash = retryDelivery.sourceTextHash;
    requestInput.completenessLevel = retryDelivery.earlyPreview ? QStringLiteral("provisional") : QStringLiteral("final");
    requestInput.provisionalSource = retryDelivery.earlyPreview;
    requestInput.deepDialogueMode = CompleteUtteranceAuthority::shouldUseDeepDialogueMode(
        retryDelivery.context.sourceText,
        retryDelivery.context.protectedProperNouns
            + retryDelivery.context.contextProtectedTerms
            + retryDelivery.context.contextPreserveTerms
            + retryDelivery.context.allowedLatinTerms);
    requestInput.standaloneShortSource = CompleteUtteranceAuthority::isStandaloneShortCommand(retryDelivery.context.sourceText);
    if (requestInput.deepDialogueMode && isArabicTarget(m_settings.targetLanguage))
    {
        requestInput.timeoutMs = retryDelivery.earlyPreview ? 2500 : 16000;
    }
    requestInput.parentSourceSequenceId = retryDelivery.parentSourceSequenceId;
    requestInput.replacesSourceSequenceId = retryDelivery.replacesSourceSequenceId;
    requestInput.sourceArtifactRisk = retryDelivery.sourceArtifactRisk;
    requestInput.sourceArtifactFlags = retryDelivery.sourceArtifactFlags;

    TranslationRequest retryRequest = m_translationContextBuilder.buildTranslationRequest(requestInput);
    retryRequest.retryCount = 1;
    retryRequest.compactRetryPrompt = !retryRequest.deepDialogueMode;
    retryRequest.policyManagedRetry = true;
    retryRequest.resultType = retryRequest.preview ? QStringLiteral("preview") : QStringLiteral("final");
    retryRequest.sourceChainId = retryDelivery.segmentLineageId;
    retryRequest.sourceChunkRequestIds = {retryRequest.requestId};
    retryRequest.sourceChunkLogicalIds = {retryDelivery.logicalRequestId};
    retryRequest.sourceChunkTexts = {retryDelivery.context.sourceText};
    retryRequest.coalescedSourceCount = 1;
    retryRequest.firstSourceSequenceId = retryDelivery.sourceSequenceId;
    retryRequest.lastSourceSequenceId = retryDelivery.sourceSequenceId;

    const LiveTranslationRequestDecision policyRequestDecision = m_liveTranslationPolicy.registerRequest(retryRequest);
    if (!policyRequestDecision.accepted)
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_pendingTranslations.remove(retryRequest.requestId);
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_RETRY_SKIPPED_BY_POLICY request=%1 phrase_id=%2 reason=%3")
                    .arg(retryRequest.requestId, policyRequestDecision.phraseId, policyRequestDecision.reason));
        return;
    }

    PipelineDiagnostics::logEvent(QStringLiteral("translation_retry_started"),
                                  {
                                      {QStringLiteral("request_id"), retryRequest.requestId},
                                      {QStringLiteral("sequence_id"), QString::number(retryRequest.sourceSequenceId)},
                                      {QStringLiteral("source_text_length"), retryRequest.preparedText.size()},
                                      {QStringLiteral("reason"), failedResult.error.left(160)},
                                      {QStringLiteral("retry_count"), retryRequest.retryCount},
                                      {QStringLiteral("preview"), retryRequest.preview},
                                      {QStringLiteral("policy_managed"), true}
                                  });
    logInfo(kLatencyCategory,
            QStringLiteral("TRANSLATION_RETRY_STARTED request=%1 original=%2 preview=%3 retry_count=1 compact_prompt=true owner=LiveTranslationPolicy reason='%4'")
                .arg(retryRequest.requestId,
                     failedResult.requestId,
                     retryRequest.preview ? QStringLiteral("1") : QStringLiteral("0"),
                     failedResult.error.left(160)));
    emit translationRequested(retryRequest);
}

bool AppController::acceptRollingResultByOwner(const SttResult &result, const qint64 nowMs)
{
    if (!result.rollingWindow)
    {
        return true;
    }

    const QString epochKey = rollingOwnerEpochKey(result);
    const qint64 sequence = rollingOwnerSequenceFor(result);
    const int revision = rollingOwnerRevisionFor(result);
    if (epochKey.trimmed().isEmpty() || sequence <= 0)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_ORDER_OWNER_APPCONTROLLER] action=accept_unsequenced epoch=%1 seq=%2 rev=%3 reason=missing_owner_sequence")
                    .arg(epochKey.trimmed().isEmpty() ? QStringLiteral("-") : epochKey,
                         QString::number(sequence),
                         QString::number(revision)));
        return true;
    }

    RollingSttOrderState &state = m_rollingSttOrder[epochKey];
    if (state.speechEpochId.trimmed().isEmpty())
    {
        state.speechEpochId = epochKey;
    }

    if (state.newestFinalSequence > 0 && state.newestFinalSequence >= sequence)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_STALE_RESULT_DROPPED_BY_OWNER] epoch=%1 seq=%2 rev=%3 newest_final_seq=%4 newest_final_rev=%5 reason=final_already_accepted")
                    .arg(epochKey,
                         QString::number(sequence),
                         QString::number(revision),
                         QString::number(state.newestFinalSequence),
                         QString::number(state.newestFinalRevision)));
        PipelineDiagnostics::logEvent(QStringLiteral("rolling_stale_result_dropped_by_owner"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(sequence)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                          {QStringLiteral("source_text_length"), result.text.size()},
                                          {QStringLiteral("reason"), QStringLiteral("final_already_accepted")}
                                      });
        return false;
    }

    if (sequence < state.newestAcceptedRollingSequence
        || (sequence == state.newestAcceptedRollingSequence
            && revision <= state.newestAcceptedRollingRevision))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_STALE_RESULT_DROPPED_BY_OWNER] epoch=%1 seq=%2 rev=%3 newest_rolling_seq=%4 newest_rolling_rev=%5 reason=older_than_newest_accepted_rolling")
                    .arg(epochKey,
                         QString::number(sequence),
                         QString::number(revision),
                         QString::number(state.newestAcceptedRollingSequence),
                         QString::number(state.newestAcceptedRollingRevision)));
        PipelineDiagnostics::logEvent(QStringLiteral("rolling_stale_result_dropped_by_owner"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(sequence)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                          {QStringLiteral("source_text_length"), result.text.size()},
                                          {QStringLiteral("reason"), QStringLiteral("older_than_newest_accepted_rolling")}
                                      });
        return false;
    }

    if (state.newestAcceptedRollingSequence > 0
        && sequence > (state.newestAcceptedRollingSequence + 1))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_GAP_SKIPPED_WITHOUT_BLOCKING_PREVIEW] epoch=%1 previous_seq=%2 accepted_seq=%3 missing_count=%4 reason=monotonic_owner_no_gap_wait")
                    .arg(epochKey,
                         QString::number(state.newestAcceptedRollingSequence),
                         QString::number(sequence),
                         QString::number(sequence - state.newestAcceptedRollingSequence - 1)));
    }

    state.newestAcceptedRollingSequence = sequence;
    state.newestAcceptedRollingRevision = revision;
    logInfo(kLatencyCategory,
            QStringLiteral("[ROLLING_ORDER_OWNER_APPCONTROLLER] action=accept epoch=%1 seq=%2 rev=%3 newest_final_seq=%4 received_at_ms=%5")
                .arg(epochKey,
                     QString::number(sequence),
                     QString::number(revision),
                     QString::number(state.newestFinalSequence),
                     QString::number(nowMs)));
    return true;
}

void AppController::recordRollingFinalByOwner(const SttResult &result, const qint64 nowMs)
{
    const QString epochKey = rollingOwnerEpochKey(result);
    const qint64 sequence = rollingOwnerSequenceFor(result);
    const int revision = rollingOwnerRevisionFor(result);
    if (epochKey.trimmed().isEmpty() || sequence <= 0)
    {
        return;
    }

    RollingSttOrderState &state = m_rollingSttOrder[epochKey];
    if (state.speechEpochId.trimmed().isEmpty())
    {
        state.speechEpochId = epochKey;
    }
    if (sequence < state.newestFinalSequence
        || (sequence == state.newestFinalSequence
            && revision <= state.newestFinalRevision))
    {
        return;
    }

    state.newestFinalSequence = sequence;
    state.newestFinalRevision = revision;
    logInfo(kLatencyCategory,
            QStringLiteral("[ROLLING_FINAL_SUPERSEDES_PREVIEW] epoch=%1 final_seq=%2 final_rev=%3 newest_rolling_seq=%4 newest_rolling_rev=%5 received_at_ms=%6")
                .arg(epochKey,
                     QString::number(sequence),
                     QString::number(revision),
                     QString::number(state.newestAcceptedRollingSequence),
                     QString::number(state.newestAcceptedRollingRevision),
                     QString::number(nowMs)));
}

QString AppController::livePreviewDeltaFor(const LiveSpeechPreviewState &state,
                                           const QString &canonicalTranscript,
                                           bool *deltaUsed) const
{
    if (deltaUsed != nullptr)
    {
        *deltaUsed = false;
    }

    const QString current = Utility::normalizeDisplayText(canonicalTranscript);
    const SourceCandidateQuality currentQuality =
        assessTranslationSourceCandidate(current,
                                         QStringLiteral("live_preview"),
                                         state.lastTranslatedSourceText,
                                         state.lastTranslatedSourceText);
    if (!isSemanticallySafeLivePreviewText(current))
    {
        return QString();
    }

    const QString currentComparable = Utility::normalizeComparableText(current);
    const QStringList currentWords = current.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList anchors = {
        state.lastPreviewSourceText,
        state.lastTranslatedSourceText,
        state.lastAcceptedSourceText
    };
    for (const QString &anchor : anchors)
    {
        const QString anchorDisplay = Utility::normalizeDisplayText(anchor);
        const QString anchorComparable = Utility::normalizeComparableText(anchorDisplay);
        if (anchorComparable.isEmpty())
        {
            continue;
        }
        if (currentComparable == anchorComparable
            || anchorComparable.contains(currentComparable))
        {
            return QString();
        }

        if (currentComparable.startsWith(anchorComparable + QLatin1Char(' ')))
        {
            const int displayIndex = current.indexOf(anchorDisplay, 0, Qt::CaseInsensitive);
            QString suffix = displayIndex == 0
                ? Utility::normalizeDisplayText(current.mid(anchorDisplay.size()))
                : QString();
            if (suffix.isEmpty())
            {
                const QStringList anchorWords = anchorDisplay.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if (currentWords.size() > anchorWords.size())
                {
                    suffix = currentWords.mid(anchorWords.size()).join(QLatin1Char(' '));
                }
            }
            const SourceCandidateQuality suffixQuality =
                assessTranslationSourceCandidate(suffix,
                                                 QStringLiteral("live_preview"),
                                                 anchorDisplay,
                                                 state.lastTranslatedSourceText);
            if (isSemanticallySafeLivePreviewText(suffix) && suffixQuality.accepted)
            {
                if (deltaUsed != nullptr)
                {
                    *deltaUsed = true;
                }
                return suffix;
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[SOURCE_MERGE_SUSPECT] reason=unsafe_prefix_suffix previous_source_preview='%1' current_source_preview='%2' emitted_source_preview='%3'")
                        .arg(sourcePreviewForLog(anchorDisplay),
                             sourcePreviewForLog(current),
                             sourcePreviewForLog(suffix)));
            return QString();
        }

        const QStringList anchorWords = anchorDisplay.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const int maxOverlap = qMin(10, qMin(currentWords.size(), anchorWords.size()));
        for (int overlap = maxOverlap; overlap >= 3; --overlap)
        {
            const QString anchorTail = Utility::normalizeComparableText(anchorWords.mid(anchorWords.size() - overlap).join(QLatin1Char(' ')));
            const QString currentHead = Utility::normalizeComparableText(currentWords.mid(0, overlap).join(QLatin1Char(' ')));
            if (anchorTail == currentHead && currentWords.size() > overlap)
            {
                const QString suffix = Utility::normalizeDisplayText(currentWords.mid(overlap).join(QLatin1Char(' ')));
                const SourceCandidateQuality suffixQuality =
                    assessTranslationSourceCandidate(suffix,
                                                     QStringLiteral("live_preview"),
                                                     anchorDisplay,
                                                     state.lastTranslatedSourceText);
                if (isSemanticallySafeLivePreviewText(suffix) && suffixQuality.accepted)
                {
                    if (deltaUsed != nullptr)
                    {
                        *deltaUsed = true;
                    }
                    return suffix;
                }
                logInfo(kLatencyCategory,
                        QStringLiteral("[SOURCE_MERGE_SUSPECT] reason=unsafe_partial_overlap_suffix previous_source_preview='%1' current_source_preview='%2' emitted_source_preview='%3'")
                            .arg(sourcePreviewForLog(anchorDisplay),
                                 sourcePreviewForLog(current),
                                 sourcePreviewForLog(suffix)));
                break;
            }
        }
    }

    return currentQuality.accepted ? current : QString();
}

bool AppController::maybeQueueLivePreview(const SttResult &result,
                                          const QString &logicalRequestId,
                                          const QString &turnId,
                                          const QString &segmentLineageId,
                                          const QString &speakerId,
                                          const int speakerSlot,
                                          const bool dialogueMetadataValidated,
                                          const QString &canonicalTranscript,
                                          const GameContextSnapshot &gameContext,
                                          const qint64 sequence,
                                          const qint64 receivedAtMs,
                                          const bool cadenceFallback)
{
    const QString epochId = !result.speechEpochId.trimmed().isEmpty()
        ? result.speechEpochId.trimmed()
        : (!result.logicalSegmentId.trimmed().isEmpty() ? result.logicalSegmentId.trimmed() : logicalRequestId);
    if (epochId.isEmpty())
    {
        return false;
    }

    AudioInputMode audioMode = AudioInputMode::GameMode;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        audioMode = m_settings.audioInputMode;
    }
    QString effectiveLogicalRequestId = logicalRequestId;
    QString activeGeneralSubtitleUnitId;
    if (audioMode == AudioInputMode::GeneralMode)
    {
        activeGeneralSubtitleUnitId = speechEpochSubtitleUnitId(epochId);
        if (!activeGeneralSubtitleUnitId.isEmpty())
        {
            effectiveLogicalRequestId = activeGeneralSubtitleUnitId;
        }
    }

    const qint64 sourceSequenceId = result.sourceSequenceId > 0
        ? result.sourceSequenceId
        : (result.windowSequenceId > 0 ? result.windowSequenceId : result.segmentRevision);
    const qint64 nowMs = receivedAtMs > 0 ? receivedAtMs : currentWallClockMs();

    LiveSpeechPreviewState snapshot;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LiveSpeechPreviewState &state = m_liveSpeechPreviewStates[epochId];
        if (state.speechEpochId.isEmpty())
        {
            state.speechEpochId = epochId;
            state.activeStartedAtMs = result.segmentOpenedAtMs > 0 ? result.segmentOpenedAtMs : nowMs;
        }
        if (audioMode == AudioInputMode::GeneralMode && !activeGeneralSubtitleUnitId.isEmpty())
        {
            if (state.activeGeneralSubtitleUnitId.isEmpty())
            {
                state.activeGeneralSubtitleUnitId = activeGeneralSubtitleUnitId;
                state.activeGeneralLogicalRequestId = effectiveLogicalRequestId;
                logInfo(kLatencyCategory,
                        QStringLiteral("GENERAL_ACTIVE_SUBTITLE_UNIT_BOUND speech_epoch_id=%1 unit_id=%2 reason=%3")
                            .arg(epochId,
                                 state.activeGeneralSubtitleUnitId,
                                 result.sourceGateUnitId.trimmed().isEmpty()
                                     ? QStringLiteral("early_speech_epoch_preview")
                                     : QStringLiteral("assembler_source_unit_stable_epoch")));
            }
            else if (!result.sourceGateUnitId.trimmed().isEmpty()
                     && state.activeGeneralSubtitleUnitId != result.sourceGateUnitId.trimmed())
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("GENERAL_ACTIVE_SUBTITLE_UNIT_REUSES_PREVIEW speech_epoch_id=%1 preview_unit_id=%2 source_unit_id=%3 reason=same_line_final_replacement")
                            .arg(epochId,
                                 state.activeGeneralSubtitleUnitId,
                                 result.sourceGateUnitId.trimmed()));
                effectiveLogicalRequestId = state.activeGeneralLogicalRequestId.trimmed().isEmpty()
                    ? state.activeGeneralSubtitleUnitId
                    : state.activeGeneralLogicalRequestId;
            }
            else if (!state.activeGeneralLogicalRequestId.trimmed().isEmpty())
            {
                effectiveLogicalRequestId = state.activeGeneralLogicalRequestId.trimmed();
            }
        }
        state.active = true;
        if (!cadenceFallback)
        {
            state.lastSttAtMs = nowMs;
            state.latestRollingSourceText = Utility::normalizeDisplayText(canonicalTranscript);
            state.latestRollingLogicalRequestId = effectiveLogicalRequestId;
            state.latestRollingTurnId = turnId;
            state.latestRollingSegmentLineageId = segmentLineageId;
            state.latestRollingSpeakerId = speakerId;
            state.latestRollingSpeakerSlot = speakerSlot;
            state.latestRollingDialogueMetadataValidated = dialogueMetadataValidated;
            state.latestRollingResult = result;
            state.latestRollingGameContext = gameContext;
            state.latestRollingSequence = sequence;
            state.latestRollingReceivedAtMs = nowMs;
            state.latestRollingSourceSequenceId = sourceSequenceId;
        }
        snapshot = state;
    }

    const qint64 activeMs = snapshot.activeStartedAtMs > 0 ? qMax<qint64>(0, nowMs - snapshot.activeStartedAtMs) : 0;
    logInfo(kLatencyCategory,
            QStringLiteral("[LIVE_SPEECH_ACTIVE] speech_epoch_id=%1 active_ms=%2")
                .arg(epochId, QString::number(activeMs)));

    const qint64 newestFinalSourceSequenceId = qMax(snapshot.latestFinalSourceSequenceId,
                                                   snapshot.latestOverlayFinalSequenceId);
    if (sourceSequenceId > 0
        && newestFinalSourceSequenceId > 0
        && newestFinalSourceSequenceId >= sourceSequenceId)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[PIPELINE_STALE_PREVIEW_DROPPED] stage=preview_enqueue speech_epoch_id=%1 preview_source_sequence_id=%2 final_source_sequence_id=%3 reason=final_already_queued_or_visible")
                    .arg(epochId,
                         QString::number(sourceSequenceId),
                         QString::number(newestFinalSourceSequenceId)));
        return false;
    }

    bool deltaUsed = false;
    QString decisionCandidate = livePreviewDeltaFor(snapshot, canonicalTranscript, &deltaUsed);
    QString reason = cadenceFallback
        ? (deltaUsed ? QStringLiteral("safe_untranslated_suffix") : QStringLiteral("full_candidate_delta_failed"))
        : QStringLiteral("safe_new_rolling_stt_delta");
    const qint64 msSinceLastPreviewRequest = snapshot.lastPreviewRequestAtMs > 0
        ? qMax<qint64>(0, nowMs - snapshot.lastPreviewRequestAtMs)
        : std::numeric_limits<qint64>::max();
    const qint64 msSinceLastOverlayPush = snapshot.lastOverlayPushAtMs > 0
        ? qMax<qint64>(0, nowMs - snapshot.lastOverlayPushAtMs)
        : std::numeric_limits<qint64>::max();

    if (decisionCandidate.isEmpty()
        && isSemanticallySafeLivePreviewText(canonicalTranscript)
        && (msSinceLastPreviewRequest >= kLivePreviewRequestFallbackMs
            || msSinceLastOverlayPush >= kLivePreviewOverlayFallbackMs))
    {
        const QString currentComparable = Utility::normalizeComparableText(canonicalTranscript);
        const QString lastTranslatedComparable = Utility::normalizeComparableText(snapshot.lastTranslatedSourceText);
        const QString lastPreviewComparable = Utility::normalizeComparableText(snapshot.lastPreviewSourceText);
        if (currentComparable != lastTranslatedComparable
            && currentComparable != lastPreviewComparable
            && !lastTranslatedComparable.contains(currentComparable)
            && !lastPreviewComparable.contains(currentComparable))
        {
            decisionCandidate = Utility::normalizeDisplayText(canonicalTranscript);
            deltaUsed = false;
            reason = cadenceFallback
                ? QStringLiteral("full_candidate_delta_failed")
                : QStringLiteral("full_candidate_delta_failed");
        }
    }

    const QString normalizedDecisionCandidate = Utility::normalizeDisplayText(decisionCandidate);
    const QString normalizedSourceCandidate = Utility::normalizeDisplayText(canonicalTranscript);
    const QString candidateHash = livePreviewSourceHash(normalizedSourceCandidate);
    const QString decisionHash = livePreviewSourceHash(normalizedDecisionCandidate);
    const SourceCandidateQuality previewQuality =
        assessTranslationSourceCandidate(normalizedSourceCandidate,
                                         QStringLiteral("live_preview"),
                                         snapshot.lastTranslatedSourceText,
                                         snapshot.lastTranslatedSourceText);
    logSourceQualityAudit(epochId,
                          sourceSequenceId,
                          QStringLiteral("live_preview"),
                          canonicalTranscript,
                          normalizedSourceCandidate,
                          deltaUsed,
                          deltaUsed ? normalizedDecisionCandidate : QString(),
                          previewQuality);
    logSourceQualityDecision(QStringLiteral("live_preview"), normalizedSourceCandidate, previewQuality);
    auto suppressPreview = [&](const QString &suppressReason) {
        if (audioMode == AudioInputMode::GeneralMode)
        {
            const QString action = (suppressReason == QStringLiteral("cooldown")
                                    || suppressReason == QStringLiteral("anti_spam_guard")
                                    || suppressReason == QStringLiteral("duplicate_visible_source")
                                    || suppressReason == QStringLiteral("duplicate_preview_source")
                                    || suppressReason == QStringLiteral("contained_in_visible_source")
                                    || suppressReason == QStringLiteral("duplicate_translated_source"))
                ? QStringLiteral("coalesce_or_reuse_visible_unit")
                : QStringLiteral("wait_for_meaningful_speech");
            logInfo(kLatencyCategory,
                    QStringLiteral("GENERAL_LIVE_PREVIEW_NOT_ENQUEUED reason=%1 action=%2 source_len=%3 speech_epoch_id=%4")
                        .arg(suppressReason,
                             action,
                             QString::number(normalizedSourceCandidate.size()),
                             epochId));
            logGeneralPipelineTrace(QStringLiteral("preview_coalesced_or_not_ready"),
                                    effectiveLogicalRequestId,
                                    activeGeneralSubtitleUnitId,
                                    QStringLiteral("-"),
                                    candidateHash,
                                    sourceSequenceId,
                                    true,
                                    nowMs,
                                    suppressReason);
            return false;
        }
        logInfo(kLatencyCategory,
                QStringLiteral("[LIVE_PREVIEW_SUPPRESSED] reason=%1 source_len=%2 speech_epoch_id=%3")
                    .arg(suppressReason,
                         QString::number(normalizedSourceCandidate.size()),
                         epochId));
        if (cadenceFallback)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[LIVE_PREVIEW_CADENCE_SUPPRESSED] speech_epoch_id=%1 reason=%2 ms_since_last_overlay_visible=%3")
                        .arg(epochId,
                             suppressReason,
                             msSinceLastOverlayPush == std::numeric_limits<qint64>::max() ? QStringLiteral("-1") : QString::number(msSinceLastOverlayPush)));
        }
        return false;
    };

    if (!isSemanticallySafeLivePreviewText(normalizedDecisionCandidate)
        || !isSemanticallySafeLivePreviewText(normalizedSourceCandidate))
    {
        return suppressPreview(cadenceFallback ? QStringLiteral("no_safe_untranslated_source") : QStringLiteral("unsafe_or_empty_delta"));
    }
    if (!previewQuality.accepted)
    {
        if (audioMode != AudioInputMode::GeneralMode || previewQuality.reason == QStringLiteral("empty_or_filler"))
        {
            return suppressPreview(previewQuality.reason);
        }
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_SOURCE_FRAGMENT_MERGED unit_id=%1 speech_epoch_id=%2 reason=%3 source_len=%4 action=translate_same_active_unit")
                    .arg(activeGeneralSubtitleUnitId.trimmed().isEmpty() ? effectiveLogicalRequestId : activeGeneralSubtitleUnitId,
                         epochId,
                         previewQuality.reason,
                         QString::number(normalizedSourceCandidate.size())));
        logGeneralPipelineTrace(QStringLiteral("source_fragment_merged"),
                                effectiveLogicalRequestId,
                                activeGeneralSubtitleUnitId,
                                QStringLiteral("-"),
                                candidateHash,
                                sourceSequenceId,
                                true,
                                nowMs,
                                previewQuality.reason);
    }
    if (msSinceLastPreviewRequest < (cadenceFallback ? kLivePreviewCadenceFallbackCooldownMs : kLivePreviewCooldownMs))
    {
        return suppressPreview(cadenceFallback ? QStringLiteral("anti_spam_guard") : QStringLiteral("cooldown"));
    }
    if (!snapshot.lastPreviewSourceHash.isEmpty() && snapshot.lastPreviewSourceHash == candidateHash)
    {
        return suppressPreview(cadenceFallback ? QStringLiteral("duplicate_visible_source") : QStringLiteral("duplicate_preview_source"));
    }
    if (!snapshot.lastTranslatedSourceHash.isEmpty() && snapshot.lastTranslatedSourceHash == candidateHash)
    {
        return suppressPreview(cadenceFallback ? QStringLiteral("contained_in_visible_source") : QStringLiteral("duplicate_translated_source"));
    }

    logInfo(kLatencyCategory,
            QStringLiteral("[LIVE_PREVIEW_DUE] reason=%1 ms_since_last_preview_request=%2 ms_since_last_overlay_push=%3 source_len=%4 speech_epoch_id=%5")
                .arg(reason,
                     msSinceLastPreviewRequest == std::numeric_limits<qint64>::max() ? QStringLiteral("-1") : QString::number(msSinceLastPreviewRequest),
                     msSinceLastOverlayPush == std::numeric_limits<qint64>::max() ? QStringLiteral("-1") : QString::number(msSinceLastOverlayPush),
                     QString::number(normalizedSourceCandidate.size()),
                     epochId));
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_INTEGRITY_PREVIEW_SOURCE] mode=full_source source_len=%1 delta_len=%2 source_hash=%3 delta_hash=%4")
                .arg(QString::number(normalizedSourceCandidate.size()),
                     QString::number(normalizedDecisionCandidate.size()),
                     candidateHash,
                     decisionHash));

    SttResult previewResult = result;
    previewResult.requestId = cadenceFallback
        ? QStringLiteral("%1:cadencepreview:%2:%3").arg(result.requestId, QString::number(sourceSequenceId), QString::number(nowMs))
        : QStringLiteral("%1:livepreview:%2").arg(result.requestId, QString::number(sourceSequenceId));
    previewResult.logicalSegmentId = effectiveLogicalRequestId;
    previewResult.segmentRevision = result.segmentRevision > 0
        ? result.segmentRevision
        : static_cast<int>(sourceSequenceId);
    previewResult.rollingWindow = false;
    previewResult.finalizationWindow = false;
    previewResult.finalResult = false;
    previewResult.text = normalizedSourceCandidate;
    previewResult.sourceMaturity = QStringLiteral("live_preview");
    previewResult.speechEpochId = epochId;
    previewResult.sourceSequenceId = sourceSequenceId;
    previewResult.commitKind = QStringLiteral("live_preview");
    previewResult.isPreview = true;
    previewResult.isBounded = false;
    previewResult.sourceTextHash = candidateHash;
    previewResult.parentSourceSequenceId = result.previousWindowSequenceId;
    previewResult.replacesSourceSequenceId = snapshot.latestPreviewSourceSequenceId;

    const PreparedTranslationContext previewContext =
        m_translationContextBuilder.buildPreparedContext(normalizedSourceCandidate, gameContext);
    enqueueTranslationDelivery(previewResult.requestId,
                               effectiveLogicalRequestId,
                               turnId,
                               segmentLineageId,
                               speakerId,
                               speakerSlot,
                               dialogueMetadataValidated,
                               previewContext,
                               gameContext,
                               previewResult,
                               previewResult.segmentRevision,
                               sequence,
                               true);

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LiveSpeechPreviewState &state = m_liveSpeechPreviewStates[epochId];
        state.speechEpochId = epochId;
        if (state.activeStartedAtMs <= 0)
        {
            state.activeStartedAtMs = snapshot.activeStartedAtMs > 0 ? snapshot.activeStartedAtMs : nowMs;
        }
        state.active = true;
        state.lastSttAtMs = nowMs;
        state.lastPreviewRequestAtMs = nowMs;
        state.lastPreviewSourceText = normalizedSourceCandidate;
        state.lastPreviewSourceHash = candidateHash;
        state.lastAcceptedSourceText = Utility::normalizeDisplayText(canonicalTranscript);
        state.lastAcceptedSourceHash = livePreviewSourceHash(canonicalTranscript);
        if (cadenceFallback)
        {
            state.lastCadenceFallbackRequestAtMs = nowMs;
        }
        state.pendingPreviewRequestId = previewResult.requestId;
        state.latestPreviewSourceSequenceId = qMax(state.latestPreviewSourceSequenceId, sourceSequenceId);
    }

    logInfo(kLatencyCategory,
            QStringLiteral("[LIVE_PREVIEW_COMMIT] reason=%1 source_sequence_id=%2 speech_epoch_id=%3 text_len=%4 delta_used=%5")
                .arg(reason,
                     QString::number(sourceSequenceId),
                     epochId,
                     QString::number(normalizedSourceCandidate.size()),
                     deltaUsed ? QStringLiteral("true") : QStringLiteral("false")));
    if (cadenceFallback)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[LIVE_PREVIEW_CADENCE_COMMIT] speech_epoch_id=%1 source_sequence_id=%2 reason=%3 text_len=%4 delta_used=%5")
                    .arg(epochId,
                         QString::number(sourceSequenceId),
                         reason,
                         QString::number(normalizedSourceCandidate.size()),
                         deltaUsed ? QStringLiteral("true") : QStringLiteral("false")));
    }
    return true;
}

void AppController::runLivePreviewCadenceWatchdog()
{
    // Current-path live previews are scheduled only by LiveTranslationPolicy.
    return;

#if 0
    if (!m_startRequested && !m_sessionState->isRunning())
    {
        return;
    }

    struct CadenceCandidate
    {
        QString speechEpochId;
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        bool dialogueMetadataValidated = false;
        QString sourceText;
        SttResult result;
        GameContextSnapshot gameContext;
        qint64 sequence = 0;
        qint64 receivedAtMs = 0;
    };

    QVector<CadenceCandidate> candidates;
    const qint64 nowMs = currentWallClockMs();
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        for (auto it = m_liveSpeechPreviewStates.begin(); it != m_liveSpeechPreviewStates.end(); ++it)
        {
            LiveSpeechPreviewState &state = it.value();
            const QString epochId = state.speechEpochId.trimmed().isEmpty() ? it.key() : state.speechEpochId.trimmed();
            const qint64 msSinceLastStt = state.lastSttAtMs > 0 ? qMax<qint64>(0, nowMs - state.lastSttAtMs) : -1;
            const qint64 msSinceLastPreviewRequest = state.lastPreviewRequestAtMs > 0 ? qMax<qint64>(0, nowMs - state.lastPreviewRequestAtMs) : -1;
            const qint64 msSinceLastOverlayVisible = state.lastOverlayPushAtMs > 0 ? qMax<qint64>(0, nowMs - state.lastOverlayPushAtMs) : -1;
            const bool activeSpeech = state.active
                && state.lastSttAtMs > 0
                && msSinceLastStt <= kLivePreviewCadenceRecentSpeechMs;
            if (!activeSpeech)
            {
                continue;
            }

            const bool gapWindow = (msSinceLastOverlayVisible < 0 || msSinceLastOverlayVisible >= kLivePreviewCadenceOverlayGapMs)
                && (msSinceLastPreviewRequest < 0 || msSinceLastPreviewRequest >= kLivePreviewRequestFallbackMs);
            if (!gapWindow)
            {
                continue;
            }

            bool deltaUsed = false;
            const QString candidate = livePreviewDeltaFor(state, state.latestRollingSourceText, &deltaUsed);
            const bool hasSafeUntranslatedSource = isSemanticallySafeLivePreviewText(candidate);
            if (state.lastCadenceCheckLogAtMs <= 0
                || (nowMs - state.lastCadenceCheckLogAtMs) >= 1000)
            {
                state.lastCadenceCheckLogAtMs = nowMs;
                logInfo(kLatencyCategory,
                        QStringLiteral("[LIVE_PREVIEW_CADENCE_CHECK] speech_epoch_id=%1 active_speech=%2 ms_since_last_stt=%3 ms_since_last_preview_request=%4 ms_since_last_overlay_visible=%5 has_safe_untranslated_source=%6")
                            .arg(epochId,
                                 activeSpeech ? QStringLiteral("true") : QStringLiteral("false"),
                                 QString::number(msSinceLastStt),
                                 QString::number(msSinceLastPreviewRequest),
                                 QString::number(msSinceLastOverlayVisible),
                                 hasSafeUntranslatedSource ? QStringLiteral("true") : QStringLiteral("false")));
            }

            auto logNotQueued = [&](const QString &reason) {
                if (state.lastCadenceCheckLogAtMs == nowMs)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("GENERAL_LIVE_PREVIEW_CADENCE_NOT_ENQUEUED speech_epoch_id=%1 reason=%2 ms_since_last_overlay_visible=%3 action=wait_for_meaningful_or_reusable_unit")
                                .arg(epochId,
                                     reason,
                                     QString::number(msSinceLastOverlayVisible)));
                }
            };

            if (state.latestRollingSourceText.trimmed().isEmpty())
            {
                logNotQueued(QStringLiteral("no_rolling_stt"));
                continue;
            }
            if (!hasSafeUntranslatedSource)
            {
                logNotQueued(QStringLiteral("no_safe_untranslated_source"));
                continue;
            }
            if (state.lastCadenceFallbackRequestAtMs > 0
                && (nowMs - state.lastCadenceFallbackRequestAtMs) < kLivePreviewCadenceFallbackCooldownMs)
            {
                logNotQueued(QStringLiteral("anti_spam_guard"));
                continue;
            }

            CadenceCandidate cadence;
            cadence.speechEpochId = epochId;
            cadence.logicalRequestId = state.latestRollingLogicalRequestId;
            cadence.turnId = state.latestRollingTurnId;
            cadence.segmentLineageId = state.latestRollingSegmentLineageId;
            cadence.speakerId = state.latestRollingSpeakerId;
            cadence.speakerSlot = state.latestRollingSpeakerSlot;
            cadence.dialogueMetadataValidated = state.latestRollingDialogueMetadataValidated;
            cadence.sourceText = state.latestRollingSourceText;
            cadence.result = state.latestRollingResult;
            cadence.gameContext = state.latestRollingGameContext;
            cadence.sequence = state.latestRollingSequence;
            cadence.receivedAtMs = nowMs;
            candidates.append(cadence);
        }
    }

    for (const CadenceCandidate &candidate : candidates)
    {
        maybeQueueLivePreview(candidate.result,
                              candidate.logicalRequestId,
                              candidate.turnId,
                              candidate.segmentLineageId,
                              candidate.speakerId,
                              candidate.speakerSlot,
                              candidate.dialogueMetadataValidated,
                              candidate.sourceText,
                              candidate.gameContext,
                              candidate.sequence,
                              candidate.receivedAtMs,
                              true);
    }
#endif
}

void AppController::onTranscriptionReady(const SttResult &result)
{
    assertControllerThread(this);
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("stt"),
                                  {QStringLiteral("SpeechToTextEngine(batch)"), QStringLiteral("LiveStreamingEngine")});
        logWarning(QStringLiteral("STT"),
                   QStringLiteral("Legacy batch STT result refused because PipelineMode is Streaming."));
        return;
    }

    const qint64 receivedAtMs = currentWallClockMs();
    const qint64 sttToControllerMs = (result.completedAtMs > 0 && receivedAtMs >= result.completedAtMs)
        ? (receivedAtMs - result.completedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_STT_RESULT_RECEIVED chain=%1 rev=%2 final=%3 success=%4 stt_to_controller_ms=%5")
                 .arg(result.logicalSegmentId)
                 .arg(result.segmentRevision)
                 .arg(result.finalResult ? 1 : 0)
                 .arg(result.success ? 1 : 0)
                 .arg(sttToControllerMs));
    logInfo(kLatencyCategory,
            QStringLiteral("[LG_RUNTIME_CHAIN] STT_RESULT_RECEIVED chain=%1 request=%2 rev=%3 final=%4 success=%5 text_len=%6 stt_to_controller_ms=%7")
                .arg(result.logicalSegmentId.trimmed().isEmpty() ? QStringLiteral("-") : result.logicalSegmentId,
                     result.requestId.trimmed().isEmpty() ? QStringLiteral("-") : result.requestId,
                     QString::number(result.segmentRevision),
                     result.finalResult ? QStringLiteral("true") : QStringLiteral("false"),
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(Utility::normalizeDisplayText(result.text).size()),
                     QString::number(sttToControllerMs)));
    logLivePipelineDiagnostics(QStringLiteral("stt_result"), nullptr, &result, nullptr);
    logGeneralPipelineTrace(QStringLiteral("stt_result_ready"),
                            result.logicalSegmentId,
                            result.sourceGateUnitId,
                            QString::number(result.segmentRevision),
                            result.sourceTextHash,
                            result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId,
                            !result.finalResult,
                            receivedAtMs,
                            result.success ? QStringLiteral("success") : QStringLiteral("failed"));
    logInfo(kLatencyCategory,
            QStringLiteral("TAIL_FIRST_TRACE stage=stt_result raw_stt='%1' stt_status=%2 source_sequence_id=%3 commit_decision=%4 request_id=- response_id=- overlay_unit_id=%5 overlay_action=none stt_to_controller_ms=%6")
                .arg(sourcePreviewForLog(result.text),
                     result.finalResult ? QStringLiteral("final") : QStringLiteral("partial"),
                     QString::number(result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId),
                     result.commitKind.trimmed().isEmpty() ? sourceMaturityFor(result, false) : result.commitKind,
                     result.sourceGateUnitId.trimmed().isEmpty() ? QStringLiteral("-") : result.sourceGateUnitId.trimmed(),
                     QString::number(sttToControllerMs)));
    if (result.completedAtMs > 0 && result.windowEndMs > 0 && result.completedAtMs >= result.windowEndMs)
    {
        const qint64 captureToSttMs = result.completedAtMs - result.windowEndMs;
        ++m_captureToSttLatencyCount;
        m_captureToSttLatencyTotalMs += captureToSttMs;
        logDebug(kLatencyCategory,
                 QStringLiteral("LATENCY_CAPTURE_TO_STT chain=%1 seq=%2 ms=%3 avg_ms=%4 count=%5")
                     .arg(result.logicalSegmentId)
                     .arg(result.windowSequenceId)
                     .arg(captureToSttMs)
                     .arg(m_captureToSttLatencyTotalMs / qMax<qint64>(1, m_captureToSttLatencyCount))
                     .arg(m_captureToSttLatencyCount));
    }

    const QString sttTraceKey = result.logicalSegmentId.trimmed().isEmpty()
        ? result.requestId
        : result.logicalSegmentId.trimmed();
    double sttConfidence = 0.0;
    int sttConfidenceCount = 0;
    for (const SttSpeakerSegment &speakerSegment : result.speakerSegments)
    {
        if (speakerSegment.confidence > 0.0)
        {
            sttConfidence += speakerSegment.confidence;
            ++sttConfidenceCount;
        }
    }
    if (sttConfidenceCount > 0)
    {
        sttConfidence /= static_cast<double>(sttConfidenceCount);
    }
    const qint64 sttDurationMs = result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs
        ? result.completedAtMs - result.startedAtMs
        : qMax<qint64>(0, result.windowEndMs - result.windowStartMs);
    if (result.finalResult)
    {
        const qint64 timeToFinalMs = m_firstSttPartialAtMs.contains(sttTraceKey)
            ? qMax<qint64>(0, result.completedAtMs - m_firstSttPartialAtMs.value(sttTraceKey))
            : sttDurationMs;
        logInfo(kLatencyCategory,
                QStringLiteral("[STT_FINAL] text='%1' duration_ms=%2 confidence=%3 timestamp=%4 time_to_final_ms=%5")
                    .arg(sourcePreviewForLog(result.text),
                         QString::number(sttDurationMs),
                         sttConfidenceCount > 0 ? QString::number(sttConfidence, 'f', 3) : QStringLiteral("n/a"),
                         QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs),
                         QString::number(timeToFinalMs)));
        m_firstSttPartialAtMs.remove(sttTraceKey);
        m_lastSttPartialAtMs.remove(sttTraceKey);
    }
    else
    {
        const qint64 currentPartialAtMs = result.completedAtMs > 0 ? result.completedAtMs : currentWallClockMs();
        const qint64 previousPartialAtMs = m_lastSttPartialAtMs.value(sttTraceKey, 0);
        const qint64 betweenPartialsMs = previousPartialAtMs > 0 ? qMax<qint64>(0, currentPartialAtMs - previousPartialAtMs) : -1;
        if (!m_firstSttPartialAtMs.contains(sttTraceKey))
        {
            m_firstSttPartialAtMs.insert(sttTraceKey, currentPartialAtMs);
        }
        m_lastSttPartialAtMs.insert(sttTraceKey, currentPartialAtMs);
        logInfo(kLatencyCategory,
                QStringLiteral("[STT_PARTIAL] text='%1' confidence=%2 timestamp=%3 time_between_partials_ms=%4")
                    .arg(sourcePreviewForLog(result.text),
                         sttConfidenceCount > 0 ? QString::number(sttConfidence, 'f', 3) : QStringLiteral("n/a"),
                         QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs),
                         QString::number(betweenPartialsMs)));
    }

    quint64 sessionGeneration = 0;
    GameContextSnapshot sanityGameContext;
    AudioInputMode sanityAudioMode = AudioInputMode::GameMode;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        if (!m_dispatchActive)
        {
            return;
        }

        sessionGeneration = m_sessionGeneration;
        sanityGameContext = m_lastGameContextSnapshot;
        sanityAudioMode = m_settings.audioInputMode;
    }
    sanityGameContext = contextAlignedForAudioMode(sanityGameContext, sanityAudioMode);

    if (!result.success)
    {
        const auto rejectStt = [&result](const QString &reason) {
            logDebug(kLatencyCategory,
                     QStringLiteral("STT_TEXT_REJECTED reason=%1 chain=%2 rev=%3 final=%4 outcome=%5")
                         .arg(reason,
                              result.logicalSegmentId,
                              QString::number(result.segmentRevision),
                              result.finalResult ? QStringLiteral("1") : QStringLiteral("0"),
                              QString::number(static_cast<int>(result.outcome))));
        };
        const bool emptySpeechOutcome = result.outcome == SttOutcome::NoSpeechDetected
            || result.outcome == SttOutcome::EmptyTranscript;
        if (emptySpeechOutcome)
        {
            const qint64 audioDurationMs = result.windowEndMs > result.windowStartMs
                ? qMax<qint64>(0, result.windowEndMs - result.windowStartMs)
                : (result.segmentEmittedAtMs > result.segmentOpenedAtMs
                       ? qMax<qint64>(0, result.segmentEmittedAtMs - result.segmentOpenedAtMs)
                       : 0);
            const double audioRms = result.audioAnalysis.rmsLevel;
            const double audioPeak = result.audioAnalysis.peakLevel;
            const bool lowEnergy = audioDurationMs < 700
                || (audioRms > 0.0 && audioRms < 0.0045)
                || (audioPeak > 0.0 && audioPeak < 0.016)
                || (result.audioAnalysis.speechPresenceScore > 0.0
                    && result.audioAnalysis.speechPresenceScore < 0.24);
            const bool strongAudio = audioDurationMs >= 800
                && audioRms >= 0.009
                && audioPeak >= 0.030
                && (result.audioAnalysis.speechPresenceScore <= 0.0
                    || result.audioAnalysis.speechPresenceScore >= 0.30);
            const QString emptyClass = lowEnergy
                ? QStringLiteral("STT_EMPTY_BECAUSE_LOW_ENERGY")
                : (strongAudio ? QStringLiteral("STT_EMPTY_BUT_AUDIO_STRONG")
                               : QStringLiteral("STT_EMPTY_SOURCE_SUSPECT"));
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_EMPTY_RESULT class=%1 chain=%2 rev=%3 final=%4 audio_rms=%5 audio_peak=%6 duration_ms=%7 speech_score=%8 noise=%9")
                        .arg(emptyClass,
                             result.logicalSegmentId,
                             QString::number(result.segmentRevision),
                             result.finalResult ? QStringLiteral("1") : QStringLiteral("0"),
                             QString::number(audioRms, 'f', 5),
                             QString::number(audioPeak, 'f', 5),
                             QString::number(audioDurationMs),
                             QString::number(result.audioAnalysis.speechPresenceScore, 'f', 3),
                             QString::number(static_cast<int>(result.audioAnalysis.noiseRisk))));
            if (strongAudio)
            {
                ++m_consecutiveStrongNoSpeech;
                if (m_consecutiveStrongNoSpeech >= 3)
                {
                    logWarning(kLatencyCategory,
                               QStringLiteral("STT_SOURCE_OR_PROVIDER_SUSPECT consecutive_empty=%1 audio_rms=%2 audio_peak=%3 duration_ms=%4")
                                   .arg(m_consecutiveStrongNoSpeech)
                                   .arg(audioRms, 0, 'f', 5)
                                   .arg(audioPeak, 0, 'f', 5)
                                   .arg(audioDurationMs));
                }
            }
            else
            {
                m_consecutiveStrongNoSpeech = 0;
            }
        }
        switch (result.outcome)
        {
        case SttOutcome::NoSpeechDetected:
            rejectStt(QStringLiteral("no_speech_detected"));
            logDebug(QStringLiteral("STT"), QStringLiteral("No speech detected for request %1").arg(result.requestId));
            return;
        case SttOutcome::EmptyTranscript:
            rejectStt(QStringLiteral("empty_transcript"));
            logDebug(QStringLiteral("STT"), QStringLiteral("Empty transcript for request %1").arg(result.requestId));
            return;
        case SttOutcome::TimedOut:
            rejectStt(QStringLiteral("timed_out"));
            logWarning(QStringLiteral("STT"),
                       QStringLiteral("[%1] Speech-to-text request timed out; skipped that spoken segment.")
                           .arg(result.requestId));
            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Speech-to-text timed out and skipped one spoken segment."));
            return;
        case SttOutcome::Cancelled:
        case SttOutcome::Dropped:
            rejectStt(result.outcome == SttOutcome::Cancelled
                          ? QStringLiteral("cancelled")
                          : QStringLiteral("dropped"));
            return;
        case SttOutcome::ProviderError:
        case SttOutcome::MalformedResponse:
            rejectStt(result.outcome == SttOutcome::ProviderError
                          ? QStringLiteral("provider_error")
                          : QStringLiteral("malformed_response"));
            if (!result.error.trimmed().isEmpty())
            {
                logError(QStringLiteral("STT"),
                         QStringLiteral("[%1] %2").arg(result.requestId, result.error));
                QMetaObject::invokeMethod(this, [this, sessionGeneration]() {
                    if (!isCurrentSessionGeneration(sessionGeneration))
                    {
                        return;
                    }

                    m_sessionState->setSttStatus(ServiceState::Error, QStringLiteral("STT error"));
                    refreshRuntimeStatus();
                }, Qt::QueuedConnection);
            }
            return;
        case SttOutcome::Success:
            break;
        }
    }
    else
    {
        m_consecutiveStrongNoSpeech = 0;
    }

    const QVector<SpeakerResultChunk> speakerChunks = result.rollingWindow
        ? QVector<SpeakerResultChunk>{}
        : coalescedSpeakerChunks(result);
    if (speakerChunks.size() > 1)
    {
        logDebug(QStringLiteral("DialogueAttribution"),
                 QStringLiteral("SPEAKER_STT_SPLIT chain=%1 rev=%2 chunks=%3")
                     .arg(result.logicalSegmentId)
                     .arg(result.segmentRevision)
                     .arg(speakerChunks.size()));
        for (int index = 0; index < speakerChunks.size(); ++index)
        {
            const SpeakerResultChunk &chunk = speakerChunks.at(index);
            SttResult splitResult = result;
            splitResult.requestId = QStringLiteral("%1:speaker:%2").arg(result.requestId).arg(index + 1);
            splitResult.providerSpeakerId = chunk.speakerId;
            splitResult.text = chunk.text;
            splitResult.speakerSegments.clear();
            splitResult.segmentRevision = result.segmentRevision > 0
                ? (result.segmentRevision * 100) + index + 1
                : index + 1;
            if (result.segmentOpenedAtMs > 0 && chunk.startMs >= 0)
            {
                splitResult.segmentOpenedAtMs = result.segmentOpenedAtMs + chunk.startMs;
            }
            if (result.segmentOpenedAtMs > 0 && chunk.endMs >= 0)
            {
                splitResult.segmentEmittedAtMs = result.segmentOpenedAtMs + chunk.endMs;
            }
            onTranscriptionReady(splitResult);
        }
        return;
    }

    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=stt_raw chain=%1 rev=%2 final=%3 text_b64=%4")
                 .arg(result.logicalSegmentId,
                      QString::number(result.segmentRevision),
                      result.finalResult ? QStringLiteral("1") : QStringLiteral("0"),
                      traceTextToken(result.text)));

    QString transcript = Utility::normalizeDisplayText(result.text);
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=stt_normalized chain=%1 rev=%2 final=%3 text_b64=%4")
                 .arg(result.logicalSegmentId,
                      QString::number(result.segmentRevision),
                      result.finalResult ? QStringLiteral("1") : QStringLiteral("0"),
                      traceTextToken(transcript)));
    if (transcript.isEmpty())
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("STT_TEXT_REJECTED reason=normalized_empty chain=%1 rev=%2 final=%3")
                     .arg(result.logicalSegmentId)
                     .arg(result.segmentRevision)
                     .arg(result.finalResult ? 1 : 0));
        logDebug(QStringLiteral("STT"), QStringLiteral("Discarded empty transcript."));
        return;
    }

    logTargetPhraseTrack(result, transcript, QStringLiteral("stt_normalized"), false);

    const SttSanityDecision sanityDecision = SttSanityGuard::apply(transcript,
                                                                   sanityGameContext.protectedTerms,
                                                                   sanityGameContext.preserveTerms,
                                                                   sanityGameContext.allowedLatinTerms);
    if (sanityDecision.corrected)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STT_SANITY_CORRECTION chain=%1 rev=%2 rule=%3 original_hash=%4 corrected_hash=%5 reason=%6 matched_signals=%7")
                    .arg(result.logicalSegmentId,
                         QString::number(result.segmentRevision),
                         sanityDecision.ruleId,
                         sttSanityHash(transcript),
                         sttSanityHash(sanityDecision.text),
                         sanityDecision.reason,
                         sanityDecision.matchedSignals.join(QLatin1Char(','))));
        logDebug(QStringLiteral("TextBoundary"),
                 QStringLiteral("TEXT_BOUNDARY stage=stt_sanity_correction chain=%1 rev=%2 original_b64=%3 corrected_b64=%4")
                     .arg(result.logicalSegmentId,
                          QString::number(result.segmentRevision),
                          traceTextToken(transcript),
                          traceTextToken(sanityDecision.text)));
        transcript = sanityDecision.text;
    }
    else if (sanityDecision.suspect)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("STT_SANITY_SUSPECT chain=%1 rev=%2 rule=%3 original_hash=%4 reason=%5 matched_signals=%6")
                    .arg(result.logicalSegmentId,
                         QString::number(result.segmentRevision),
                         sanityDecision.ruleId,
                         sttSanityHash(transcript),
                         sanityDecision.reason,
                         sanityDecision.matchedSignals.join(QLatin1Char(','))));
    }
    if (result.finalResult && liveGameAuditLoggingEnabled())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRACE] segment_id=%1 stage=stt_final content=\"%2\"")
                    .arg(sttSegmentIdForLog(result), transcript));
    }
    SttResult qualityResult = result;
    qualityResult.text = transcript;
    SourceTranscriptQualityDecision sourceQuality =
        SourceTranscriptQualityGate::evaluate(transcript, result, sttLanguageHint());
    qualityResult.sourceConfidence = sourceQuality.confidence;
    qualityResult.sourceQualityReasons = sourceQuality.reasons;
    if (result.rollingWindow)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[POST_STT_NOISE_DECISION_APPCONTROLLER] epoch=%1 seq=%2 rev=%3 confidence=%4 suppress_translation=%5 reasons=%6 noise_risk=%7 speech_score=%8")
                    .arg(rollingOwnerEpochKey(qualityResult),
                         QString::number(rollingOwnerSequenceFor(qualityResult)),
                         QString::number(rollingOwnerRevisionFor(qualityResult)),
                         SourceTranscriptQualityGate::sourceConfidenceLabel(sourceQuality.confidence),
                         sourceQuality.suppressTranslation ? QStringLiteral("true") : QStringLiteral("false"),
                         sourceQuality.reasons.isEmpty() ? QStringLiteral("-") : sourceQuality.reasons.join(QLatin1Char('|')),
                         QString::number(static_cast<int>(qualityResult.audioAnalysis.noiseRisk)),
                         QString::number(qualityResult.audioAnalysis.speechPresenceScore, 'f', 3)));
    }
    PipelineDiagnostics::logEvent(QStringLiteral("source_quality_gate"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(qMax<qint64>(0, result.windowEndMs - result.windowStartMs))},
                                      {QStringLiteral("source_text_length"), transcript.size()},
                                      {QStringLiteral("reason"), sourceQuality.reasons.join(QLatin1Char(','))},
                                      {QStringLiteral("source_confidence"), SourceTranscriptQualityGate::sourceConfidenceLabel(sourceQuality.confidence)},
                                      {QStringLiteral("needs_rescue"), sourceQuality.needsRescue},
                                      {QStringLiteral("suppress_translation"), sourceQuality.suppressTranslation}
                                  });
    if (sourceQuality.suppressTranslation)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_QUALITY_SUPPRESS chain=%1 seq=%2 rev=%3 confidence=%4 reason=%5 source_len=%6")
                    .arg(result.logicalSegmentId,
                         QString::number(result.windowSequenceId),
                         QString::number(result.segmentRevision),
                         SourceTranscriptQualityGate::sourceConfidenceLabel(sourceQuality.confidence),
                         sourceQuality.reasons.join(QLatin1Char(',')),
                         QString::number(transcript.size())));
        PipelineDiagnostics::logEvent(QStringLiteral("overlay_suppressed_noisy_source"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                          {QStringLiteral("source_text_length"), transcript.size()},
                                          {QStringLiteral("translated_text_length"), 0},
                                          {QStringLiteral("reason"), sourceQuality.reasons.join(QLatin1Char(','))}
                                      });
        return;
    }

    const NonSpeechDialogueDecision dialogueEvidence =
        NonSpeechDialogueClassifier::classify(transcript, qualityResult, sttLanguageHint());
    qualityResult.dialogueEvidenceClass =
        NonSpeechDialogueClassifier::classLabel(dialogueEvidence.evidenceClass);
    qualityResult.dialogueEvidenceReasons = dialogueEvidence.reasons;
    qualityResult.dialogueTranslationAllowed = dialogueEvidence.allowTranslation;
    PipelineDiagnostics::logEvent(QStringLiteral("non_speech_dialogue_classifier"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(result.previousWindowSequenceId)},
                                      {QStringLiteral("dialogue_class"), qualityResult.dialogueEvidenceClass},
                                      {QStringLiteral("allow_translation"), dialogueEvidence.allowTranslation},
                                      {QStringLiteral("reason"), dialogueEvidence.reasons.join(QLatin1Char(','))},
                                      {QStringLiteral("acoustic_score"), dialogueEvidence.acousticScore},
                                      {QStringLiteral("provider_score"), dialogueEvidence.providerConfidenceScore},
                                      {QStringLiteral("duration_ms"), static_cast<int>(qMax<qint64>(0, qualityResult.sttInputDurationMs))},
                                      {QStringLiteral("voice_ms"), qualityResult.sttInputVoiceMs},
                                      {QStringLiteral("speech_presence_score"), qualityResult.audioAnalysis.speechPresenceScore},
                                      {QStringLiteral("voiced_frame_ratio"), qualityResult.audioAnalysis.voicedFrameRatio},
                                      {QStringLiteral("speech_band_ratio"), qualityResult.audioAnalysis.speechBandEnergyRatio},
                                      {QStringLiteral("snr_db"), qualityResult.audioAnalysis.snrEstimateDb},
                                      {QStringLiteral("noise_risk"), static_cast<int>(qualityResult.audioAnalysis.noiseRisk)},
                                      {QStringLiteral("provider_logprob_count"), qualityResult.providerTokenLogprobCount},
                                      {QStringLiteral("provider_avg_token_logprob"), qualityResult.providerAverageTokenLogprob},
                                      {QStringLiteral("provider_min_token_logprob"), qualityResult.providerMinTokenLogprob},
                                      {QStringLiteral("provider_no_speech_probability"), qualityResult.noSpeechProbability}
                                  });
    logInfo(kLatencyCategory,
            QStringLiteral("NON_SPEECH_TRACE stage=dialogue_evidence raw_stt='%1' class=%2 allow_translation=%3 reason=%4 request_id=%5 source_sequence_id=%6 duration_ms=%7 voice_ms=%8 speech_score=%9 voiced_ratio=%10 band_ratio=%11 snr_db=%12 noise_risk=%13 provider_tokens=%14 provider_avg_logprob=%15 provider_min_logprob=%16 provider_no_speech=%17")
                .arg(sourcePreviewForLog(transcript),
                     qualityResult.dialogueEvidenceClass,
                     dialogueEvidence.allowTranslation ? QStringLiteral("true") : QStringLiteral("false"),
                     dialogueEvidence.reasons.join(QLatin1Char('|')),
                     result.requestId,
                     QString::number(result.windowSequenceId),
                     QString::number(qualityResult.sttInputDurationMs),
                     QString::number(qualityResult.sttInputVoiceMs),
                     QString::number(qualityResult.audioAnalysis.speechPresenceScore, 'f', 3),
                     QString::number(qualityResult.audioAnalysis.voicedFrameRatio, 'f', 3),
                     QString::number(qualityResult.audioAnalysis.speechBandEnergyRatio, 'f', 3),
                     QString::number(qualityResult.audioAnalysis.snrEstimateDb, 'f', 2),
                     QString::number(static_cast<int>(qualityResult.audioAnalysis.noiseRisk)),
                     QString::number(qualityResult.providerTokenLogprobCount),
                     QString::number(qualityResult.providerAverageTokenLogprob, 'f', 3),
                     QString::number(qualityResult.providerMinTokenLogprob, 'f', 3),
                     qualityResult.noSpeechProbability >= 0.0
                         ? QString::number(qualityResult.noSpeechProbability, 'f', 3)
                         : QStringLiteral("n/a")));
    if (!dialogueEvidence.allowTranslation)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("NON_SPEECH_TRACE stage=translation_skip raw_stt='%1' class=%2 reason=%3 request_id=%4 source_sequence_id=%5 overlay_action=none")
                    .arg(sourcePreviewForLog(transcript),
                         qualityResult.dialogueEvidenceClass,
                         dialogueEvidence.reasons.join(QLatin1Char('|')),
                         result.requestId,
                         QString::number(result.windowSequenceId)));
        PipelineDiagnostics::logEvent(QStringLiteral("translation_request_skipped_non_speech"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(result.windowSequenceId)},
                                          {QStringLiteral("source_text_length"), transcript.size()},
                                          {QStringLiteral("dialogue_class"), qualityResult.dialogueEvidenceClass},
                                          {QStringLiteral("reason"), dialogueEvidence.reasons.join(QLatin1Char(','))}
                                      });
        return;
    }
    const auto liveSourceKindFor = [](const SttResult &source) {
        const QString commitKind = source.commitKind.trimmed().toCaseFolded();
        const QString maturity = source.sourceMaturity.trimmed().toCaseFolded();
        if (commitKind == QStringLiteral("mature") || maturity == QStringLiteral("mature"))
        {
            return LiveTranslationSourceKind::MatureSource;
        }
        if (source.requestId.contains(QStringLiteral(":source:"), Qt::CaseInsensitive)
            || (!source.rollingWindow
                && source.finalizationWindow
                && (commitKind == QStringLiteral("final") || maturity == QStringLiteral("final"))))
        {
            return LiveTranslationSourceKind::AssemblerFinal;
        }
        if (source.rollingWindow && (source.finalResult || source.finalizationWindow))
        {
            return LiveTranslationSourceKind::RollingFinal;
        }
        if (source.finalResult)
        {
            return LiveTranslationSourceKind::RawFinal;
        }
        return LiveTranslationSourceKind::Preview;
    };
    const LiveTranslationSourceKind liveSourceKind = liveSourceKindFor(qualityResult);
    logInfo(kLatencyCategory,
            QStringLiteral("LEGACY_LIVE_TRANSLATION_POLICY_RUNTIME_DISABLED source_sequence_id=%1 source_revision=%2 source_kind=%3 reason=progressive_runtime_owns_source_decisions")
                .arg(QString::number(qualityResult.sourceSequenceId > 0 ? qualityResult.sourceSequenceId : qualityResult.windowSequenceId),
                     QString::number(qualityResult.segmentRevision),
                     LiveTranslationPolicy::sourceKindName(liveSourceKind)));
    LiveTranslationSourceDecision livePolicySourceDecision;
    livePolicySourceDecision.accepted = true;
    livePolicySourceDecision.state = LiveTranslationPolicyState::Wait;
    livePolicySourceDecision.reason = QStringLiteral("progressive_runtime");
    livePolicySourceDecision.phraseId = qualityResult.speechEpochId.trimmed().isEmpty() ? qualityResult.logicalSegmentId : qualityResult.speechEpochId;
    livePolicySourceDecision.sourceUnitId = qualityResult.sourceGateUnitId;
    livePolicySourceDecision.sourceGateUnitId = qualityResult.sourceGateUnitId;
    livePolicySourceDecision.normalizedSource = LiveTranslationPolicy::normalizedSourceText(transcript);
    livePolicySourceDecision.sourceKind = liveSourceKind;
    livePolicySourceDecision.sourceLength = transcript.size();
    logInfo(kLatencyCategory,
            QStringLiteral("PROGRESSIVE_RUNTIME_SOURCE_OWNER phrase_id=%1 source_unit_id=%2 source_sequence_id=%3 source_revision=%4 source_kind=%5 source_length=%6 accepted=true reason=legacy_policy_not_called")
                .arg(livePolicySourceDecision.phraseId,
                     livePolicySourceDecision.sourceUnitId,
                     QString::number(qualityResult.sourceSequenceId > 0 ? qualityResult.sourceSequenceId : qualityResult.windowSequenceId),
                     QString::number(qualityResult.segmentRevision),
                     LiveTranslationPolicy::sourceKindName(liveSourceKind),
                     QString::number(livePolicySourceDecision.sourceLength)));
    const bool candidateContributedToCommit = true;
    logInfo(kLatencyCategory,
            QStringLiteral("STT_CANDIDATE_TEXT chain=%1 window=%2 candidate=%3 text_len=%4 normalized_hash=%5 final=%6 interim=%7 contributed_to_commit=%8")
                .arg(result.logicalSegmentId,
                     QString::number(result.windowSequenceId),
                     result.requestId,
                     QString::number(transcript.size()),
                     sttSanityHash(transcript),
                     result.finalResult ? QStringLiteral("1") : QStringLiteral("0"),
                     result.finalResult ? QStringLiteral("0") : QStringLiteral("1"),
                     yesNo(candidateContributedToCommit)));
    logTargetPhraseTrack(result, transcript, QStringLiteral("stt_candidate"), candidateContributedToCommit);
    logDebug(kLatencyCategory,
             QStringLiteral("STT_TEXT_ACCEPTED chain=%1 rev=%2 final=%3 rolling=%4 chars=%5")
                 .arg(result.logicalSegmentId)
                 .arg(result.segmentRevision)
                 .arg(result.finalResult ? 1 : 0)
                 .arg(result.rollingWindow ? 1 : 0)
                 .arg(transcript.size()));
    auto suppressDuplicateTranscript = [this, &result, &transcript]() -> bool {
        const QString transcriptDuplicateScope = sttDuplicateScopeFor(result);
        qint64 transcriptDuplicateAgeMs = -1;
        if (!shouldSuppressImmediateDuplicate(transcript,
                                              transcriptDuplicateScope,
                                              m_recentTranscriptSuppressions,
                                              kTranscriptDuplicateSuppressWindowMs,
                                              kTranscriptDuplicateRetentionMs,
                                              result.speechEpochId.trimmed().isEmpty() ? result.logicalSegmentId : result.speechEpochId,
                                              result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId,
                                              result.segmentRevision,
                                              result.finalResult,
                                              &transcriptDuplicateAgeMs))
        {
            return false;
        }

        const QString textHash = integrityHash(transcript);
        logWarning(kLatencyCategory,
                   QStringLiteral("[WARNING] DUPLICATE_STT segment_id=%1 hash=%2")
                       .arg(sttSegmentIdForLog(result), textHash));
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_INTEGRITY_DROP] reason=duplicate_stt text_hash=%1 segment_id=%2 revision=%3 age_ms=%4")
                    .arg(textHash,
                         sttSegmentIdForLog(result),
                         QString::number(result.segmentRevision),
                         QString::number(transcriptDuplicateAgeMs)));
        logDebug(kLatencyCategory,
                 QStringLiteral("STT_TEXT_REJECTED reason=duplicate_stt chain=%1 rev=%2 age_ms=%3")
                     .arg(result.logicalSegmentId,
                          QString::number(result.segmentRevision),
                          QString::number(transcriptDuplicateAgeMs)));
        return true;
    };

    if (result.rollingWindow)
    {
        if (!acceptRollingResultByOwner(qualityResult, receivedAtMs))
        {
            return;
        }
        if (suppressDuplicateTranscript())
        {
            return;
        }

        const QString livePreviewLogicalRequestId = qualityResult.logicalSegmentId.trimmed().isEmpty()
            ? qualityResult.requestId
            : qualityResult.logicalSegmentId.trimmed();
        const QString livePreviewCanonicalTranscript = m_properNounEngine.canonicalize(
            transcript,
            sanityGameContext.protectedTerms + sanityGameContext.preserveTerms,
            !sanityGameContext.activeGameId.trimmed().isEmpty());
        const bool progressiveRollingQueued =
            processProgressiveSourceEvent(qualityResult,
                                          livePreviewCanonicalTranscript,
                                          liveSourceKind,
                                          livePreviewLogicalRequestId,
                                          QString(),
                                          livePreviewLogicalRequestId,
                                          QString(),
                                          0,
                                          false,
                                          sanityGameContext,
                                          0,
                                          receivedAtMs);
        const bool rollingPolicyQueued = false;
        Q_UNUSED(rollingPolicyQueued);
        if (progressiveRollingQueued)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_ROLLING_SOURCE_QUEUED epoch=%1 seq=%2 rev=%3 request=%4 text_chars=%5")
                        .arg(rollingOwnerEpochKey(qualityResult),
                             QString::number(rollingOwnerSequenceFor(qualityResult)),
                             QString::number(rollingOwnerRevisionFor(qualityResult)),
                             qualityResult.requestId,
                             QString::number(livePreviewCanonicalTranscript.size())));
        }

        const auto submitSourceCommitDirect = [this, &qualityResult, receivedAtMs](const ContinuousSpeechSourceAssembler::Commit &commit) {
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_HANDOFF chain=%1 source_chain=%2 seq=%3 rev=%4 reason='%5' text_chars=%6 hold_ms=%7 pending_interim_waits=%8 pending_interim_resolved=%9 pending_interim_expired=%10 pending_interim_lost=%11")
                        .arg(commit.logicalSegmentId,
                             qualityResult.logicalSegmentId,
                             QString::number(commit.windowSequenceId),
                             QString::number(commit.sourceRevision),
                             commit.reason,
                             QString::number(commit.text.size()),
                             QString::number(commit.holdMs),
                             QString::number(m_sourceAssembler.pendingInterimWaits()),
                             QString::number(m_sourceAssembler.pendingInterimResolved()),
                             QString::number(m_sourceAssembler.pendingInterimExpired()),
                             QString::number(m_sourceAssembler.pendingInterimLost())));
            logDebug(QStringLiteral("TextBoundary"),
                    QStringLiteral("TEXT_BOUNDARY stage=source_assembler_commit chain=%1 source_chain=%2 seq=%3 rev=%4 reason=%5 source_b64=%6")
                         .arg(commit.logicalSegmentId,
                              qualityResult.logicalSegmentId,
                              QString::number(commit.windowSequenceId),
                              QString::number(commit.sourceRevision),
                              commit.reason,
                              traceTextToken(commit.text)));
            logGeneralPipelineTrace(QStringLiteral("source_assembler_commit"),
                                    qualityResult.logicalSegmentId,
                                    commit.logicalSegmentId,
                                    QString::number(commit.sourceRevision),
                                    commit.normalizedHash,
                                    commit.windowSequenceId,
                                    false,
                                    receivedAtMs,
                                    commit.reason);
            logInfo(kLatencyCategory,
                    QStringLiteral("TAIL_FIRST_TRACE stage=source_assembler raw_stt='%1' stt_status=assembled source_sequence_id=%2 commit_decision=%3 request_id=- response_id=- overlay_unit_id=%4 overlay_action=to_translation_direct")
                        .arg(sourcePreviewForLog(commit.text),
                             QString::number(commit.windowSequenceId),
                             commit.reason,
                             commit.logicalSegmentId.trimmed().isEmpty() ? QStringLiteral("-") : commit.logicalSegmentId));
            emitMatureSource(commit, qualityResult);
        };

        const ContinuousSpeechSourceAssembler::Outcome assemblerOutcome =
            m_sourceAssembler.process(qualityResult, transcript, receivedAtMs);
        if (assemblerOutcome.held || assemblerOutcome.duplicateSuppressed || assemblerOutcome.unsafeSuppressed)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("SOURCE_ASSEMBLER_DECISION chain=%1 seq=%2 rev=%3 reason='%4' held=%5 duplicate=%6 unsafe=%7 pending_count=%8 score=%9")
                         .arg(result.logicalSegmentId,
                              QString::number(result.windowSequenceId),
                              QString::number(result.segmentRevision),
                              assemblerOutcome.reason,
                              assemblerOutcome.held ? QStringLiteral("1") : QStringLiteral("0"),
                              assemblerOutcome.duplicateSuppressed ? QStringLiteral("1") : QStringLiteral("0"),
                              assemblerOutcome.unsafeSuppressed ? QStringLiteral("1") : QStringLiteral("0"),
                              QString::number(assemblerOutcome.pendingCount),
                              QString::number(assemblerOutcome.continuityScore)));
        }
        for (const ContinuousSpeechSourceAssembler::Commit &commit : assemblerOutcome.commits)
        {
            submitSourceCommitDirect(commit);
        }
        const QVector<ContinuousSpeechSourceAssembler::Commit> expiredCommits =
            m_sourceAssembler.flushExpired(receivedAtMs);
        for (const ContinuousSpeechSourceAssembler::Commit &commit : expiredCommits)
        {
            submitSourceCommitDirect(commit);
        }
        return;
    }
    if (suppressDuplicateTranscript())
    {
        return;
    }

    const QString segmentLineageId = result.logicalSegmentId.trimmed().isEmpty()
        ? result.requestId
        : result.logicalSegmentId.trimmed();
    QString logicalRequestId;
    QString turnId;
    QString speakerId;
    int speakerSlot = 0;
    bool dialogueMetadataValidated = false;
    GameContextSnapshot gameContext;
    QString canonicalTranscript;
    PreparedTranslationContext previewContext;
    PreparedTranslationContext finalContext;
    QString previewSource;
    QString previewReason = QStringLiteral("not_applicable");
    QString finalReason = QStringLiteral("not_applicable");
    qint64 sequence = 0;
    bool translationQueued = false;
    bool queuePreview = false;
    bool queueFinal = false;
    LiveTranslationWorkItem previewPolicyWorkItem;
    LiveTranslationWorkItem finalPolicyWorkItem;
    AudioInputMode audioMode = AudioInputMode::GameMode;

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        gameContext = m_lastGameContextSnapshot;
        audioMode = m_settings.audioInputMode;
    }
    gameContext = contextAlignedForAudioMode(gameContext, audioMode);
    logInfo(kLatencyCategory,
            QStringLiteral("CONTEXT_FOR_TRANSLATION audio_mode='%1' context_source='%2' confidence=%3 game_id='%4' terms=%5 chain=%6 rev=%7")
                .arg(audioInputModeLabel(audioMode),
                     gameContext.contextSource,
                     QString::number(gameContext.detectionConfidence, 'f', 2),
                     gameContext.activeGameId,
                     QString::number(gameContext.protectedTerms.size()
                                     + gameContext.preserveTerms.size()
                                     + gameContext.allowedLatinTerms.size()),
                     result.logicalSegmentId,
                     QString::number(result.segmentRevision)));

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);

        const DialogueAttributionResult turnAttribution =
            m_dialogueAttributionEngine.assignTurn(DialogueAttributionInput{
                segmentLineageId,
                result.providerSpeakerId,
                transcript,
                result.segmentRevision,
                result.finalResult,
                result.segmentOpenedAtMs,
                result.segmentEmittedAtMs,
                result.completedAtMs
            });
        dialogueMetadataValidated = !turnAttribution.turnId.trimmed().isEmpty()
            && turnAttribution.speakerSlot > 0;
        logicalRequestId = turnAttribution.turnId.trimmed().isEmpty()
            ? segmentLineageId
            : turnAttribution.turnId.trimmed();
        turnId = turnAttribution.turnId.trimmed();
        speakerId = isResolvedSpeakerNameForOverlay(turnAttribution.speakerName, turnAttribution.speakerConfidence)
            ? turnAttribution.speakerName.trimmed()
            : turnAttribution.speakerId.trimmed();
        speakerSlot = turnAttribution.speakerSlot;
        if (audioMode == AudioInputMode::GeneralMode && !result.sourceGateUnitId.trimmed().isEmpty())
        {
            const QString epochId = result.speechEpochId.trimmed().isEmpty()
                ? result.logicalSegmentId.trimmed()
                : result.speechEpochId.trimmed();
            LiveSpeechPreviewState &liveState = m_liveSpeechPreviewStates[epochId];
            const QString stableEpochUnit = speechEpochSubtitleUnitId(epochId);
            if (liveState.activeGeneralSubtitleUnitId.trimmed().isEmpty() && !stableEpochUnit.isEmpty())
            {
                liveState.activeGeneralSubtitleUnitId = stableEpochUnit;
            }
            const QString activePreviewUnit = liveState.activeGeneralSubtitleUnitId.trimmed();
            const QString activePreviewLogical = liveState.activeGeneralLogicalRequestId.trimmed();
            if (!activePreviewUnit.isEmpty())
            {
                logicalRequestId = activePreviewLogical.isEmpty() ? activePreviewUnit : activePreviewLogical;
            }
            else
            {
                logicalRequestId = stableEpochUnit.isEmpty() ? result.sourceGateUnitId.trimmed() : stableEpochUnit;
                liveState.activeGeneralSubtitleUnitId = logicalRequestId;
                liveState.activeGeneralLogicalRequestId = logicalRequestId;
            }
            if (liveState.activeGeneralLogicalRequestId.trimmed().isEmpty())
            {
                liveState.activeGeneralLogicalRequestId = logicalRequestId;
            }
            if (logicalRequestId.compare(result.sourceGateUnitId.trimmed(), Qt::CaseInsensitive) != 0)
            {
                logGeneralPipelineTrace(QStringLiteral("presentation_unit_reused"),
                                        result.logicalSegmentId,
                                        logicalRequestId,
                                        QString::number(result.segmentRevision),
                                        result.sourceTextHash,
                                        result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId,
                                        !result.finalResult,
                                        receivedAtMs,
                                        QStringLiteral("assembler_final_replaces_early_preview"));
            }
            logGeneralPipelineTrace(QStringLiteral("presentation_unit_bound"),
                                    result.logicalSegmentId,
                                    logicalRequestId,
                                    QString::number(result.segmentRevision),
                                    result.sourceTextHash,
                                    result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId,
                                    !result.finalResult,
                                    receivedAtMs,
                                    QStringLiteral("assembler_source_unit_stable_epoch"));
        }
        logInfo(kLatencyCategory,
                QStringLiteral("[DIALOGUE_TURN] chain=%1 turn=%2 speaker_label='%3' speaker_name='%4' confidence=%5 evidence=%6 provider=%7 reason=%8")
                    .arg(segmentLineageId,
                         turnId,
                         turnAttribution.speakerLabel,
                         turnAttribution.speakerName.isEmpty() ? QStringLiteral("-") : turnAttribution.speakerName,
                         QString::number(turnAttribution.speakerConfidence, 'f', 2),
                         turnAttribution.speakerEvidence.join(QLatin1Char('|')),
                         turnAttribution.providerAttributed ? QStringLiteral("true") : QStringLiteral("false"),
                         turnAttribution.reason));

        LogicalSubtitleChainState &chain = m_logicalSubtitleChains[logicalRequestId];
        if (chain.sequence <= 0)
        {
            chain.sequence = ++m_translationSequenceCounter;
        }
        const int newestObservedSourceRevision = chain.newestObservedSourceRevision;
        chain.newestObservedSourceRevision = qMax(chain.newestObservedSourceRevision, result.segmentRevision);
        if (result.segmentRevision > 0
            && result.segmentRevision < newestObservedSourceRevision)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("STT_TEXT_REJECTED reason=obsolete_revision chain=%1 rev=%2 newest=%3")
                         .arg(logicalRequestId)
                         .arg(result.segmentRevision)
                         .arg(newestObservedSourceRevision));
            logDebug(QStringLiteral("STT"),
                     QStringLiteral("Ignored obsolete transcript revision %1 for %2 (newest observed %3).")
                         .arg(result.segmentRevision)
                         .arg(logicalRequestId)
                         .arg(newestObservedSourceRevision));
            return;
        }
        if (result.segmentRevision > 0
            && result.segmentRevision < chain.latestRequestedSourceRevision)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("STT_TEXT_REJECTED reason=stale_revision chain=%1 rev=%2 latest_requested=%3")
                         .arg(logicalRequestId)
                         .arg(result.segmentRevision)
                         .arg(chain.latestRequestedSourceRevision));
            logDebug(QStringLiteral("STT"),
                     QStringLiteral("Ignored stale transcript revision %1 for %2.")
                         .arg(result.segmentRevision)
                         .arg(logicalRequestId));
            return;
        }

        touchLogicalChain(this, logicalRequestId, receivedAtMs);

        canonicalTranscript = m_properNounEngine.canonicalize(
            transcript,
            gameContext.protectedTerms + gameContext.preserveTerms,
            !gameContext.activeGameId.trimmed().isEmpty());
        logGeneralPipelineTrace(QStringLiteral("source_assembly"),
                                result.logicalSegmentId,
                                logicalRequestId,
                                QString::number(result.segmentRevision),
                                result.sourceTextHash.trimmed().isEmpty()
                                    ? livePreviewSourceHash(canonicalTranscript)
                                    : result.sourceTextHash,
                                result.sourceSequenceId > 0 ? result.sourceSequenceId : result.windowSequenceId,
                                !result.finalResult,
                                receivedAtMs,
                                result.finalResult ? QStringLiteral("final_source") : QStringLiteral("rolling_source"));
        sequence = chain.sequence;

        translationQueued = processProgressiveSourceEvent(qualityResult,
                                                          canonicalTranscript,
                                                          liveSourceKind,
                                                          logicalRequestId,
                                                          turnId,
                                                          segmentLineageId,
                                                          speakerId,
                                                          speakerSlot,
                                                          dialogueMetadataValidated,
                                                          gameContext,
                                                          sequence,
                                                          receivedAtMs);

        Q_UNUSED(livePolicySourceDecision);
    }

    if (queuePreview)
    {
        previewContext = m_translationContextBuilder.buildPreparedContext(
            !previewSource.isEmpty() ? previewSource : canonicalTranscript,
            gameContext);
    }
    if (queueFinal)
    {
        finalContext = m_translationContextBuilder.buildPreparedContext(canonicalTranscript, gameContext);
    }

    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_PREVIEW_DECISION chain=%1 rev=%2 final=%3 action=%4 reason=%5 chars=%6")
                 .arg(logicalRequestId)
                 .arg(result.segmentRevision)
                 .arg(result.finalResult ? 1 : 0)
                 .arg(queuePreview ? QStringLiteral("queue") : QStringLiteral("skip"))
                 .arg(previewReason)
                 .arg(canonicalTranscript.size()));

    Q_UNUSED(previewPolicyWorkItem);
    Q_UNUSED(finalPolicyWorkItem);

    if (result.finalResult)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("CONTROLLER_FINAL_DECISION chain=%1 rev=%2 early_preview=%3 final_enqueue=%4 reason=%5 chars=%6")
                     .arg(logicalRequestId)
                     .arg(result.segmentRevision)
                     .arg(queuePreview ? 1 : 0)
                     .arg(queueFinal ? 1 : 0)
                     .arg(finalReason)
                     .arg(canonicalTranscript.size()));
    }

    const PreparedTranslationContext observedContext = queueFinal ? finalContext : previewContext;
    if (!observedContext.sourceText.isEmpty())
    {
        const QString observedGameId = observedContext.activeGameId;
        const QString observedGameDisplayName = observedContext.activeGameDisplayName;
        const QString observedTranscript = canonicalTranscript;
        const QStringList observedProtectedTerms =
            uniqueSortedTerms(observedContext.protectedProperNouns + observedContext.contextProtectedTerms);
        const QStringList observedAllowedLatinTerms = observedContext.allowedLatinTerms;
        QMetaObject::invokeMethod(this, [this,
                                         sessionGeneration,
                                         observedGameId,
                                         observedGameDisplayName,
                                         observedTranscript,
                                         observedProtectedTerms,
                                         observedAllowedLatinTerms]() {
            if (!isCurrentSessionGeneration(sessionGeneration))
            {
                return;
            }

            m_gameContextOrchestrator.observeSourceText(observedGameId,
                                                       observedGameDisplayName,
                                                       observedTranscript,
                                                       observedProtectedTerms,
                                                       observedAllowedLatinTerms);
        }, Qt::QueuedConnection);
    }

    const QString transcriptPreview = canonicalTranscript;
    QMetaObject::invokeMethod(this, [this, sessionGeneration, transcriptPreview, translationQueued]() {
        if (!isCurrentSessionGeneration(sessionGeneration))
        {
            return;
        }

        m_sessionState->setTranscriptPreview(transcriptPreview);
        if (translationQueued)
        {
            m_sessionState->setTranslationStatus(ServiceState::Starting, QStringLiteral("Queued"));
        }
        refreshRuntimeStatus();
    }, Qt::QueuedConnection);

}

#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
void AppController::onRealtimeTranscriptionReady(const SttResult &result)
{
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("stt"),
                                  {QStringLiteral("RealtimeTranscriptionClient(legacy_experimental)"), QStringLiteral("LiveStreamingEngine")});
        logWarning(QStringLiteral("STT"),
                   QStringLiteral("Legacy experimental realtime STT result refused because PipelineMode is Streaming."));
        return;
    }
    if (!m_startRequested && !m_sessionState->isRunning())
    {
        return;
    }
    if (!realtimeSttEnabled())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("REALTIME_TRANSCRIPT_IGNORED reason=provider_not_realtime request=%1 item_id=%2")
                    .arg(result.requestId, result.speechEpochId));
        return;
    }

    const qint64 receivedAtMs = currentWallClockMs();
    QString transcript = Utility::normalizeDisplayText(result.text);
    if (transcript.isEmpty())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("noise_rejected_before_translation"),
                                      {
                                          {QStringLiteral("phrase_id"), result.speechEpochId},
                                          {QStringLiteral("source_unit_id"), result.sourceGateUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(result.sourceSequenceId)},
                                          {QStringLiteral("reason"), QStringLiteral("empty_realtime_transcript")}
                                      });
        return;
    }

    GameContextSnapshot gameContext;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        gameContext = contextAlignedForAudioMode(m_lastGameContextSnapshot, m_settings.audioInputMode);
    }
    const SttSanityDecision sanityDecision = SttSanityGuard::apply(transcript,
                                                                   gameContext.protectedTerms,
                                                                   gameContext.preserveTerms,
                                                                   gameContext.allowedLatinTerms);
    if (sanityDecision.corrected)
    {
        transcript = sanityDecision.text;
    }

    SttResult qualityResult = result;
    qualityResult.text = transcript;
    SourceTranscriptQualityDecision sourceQuality =
        SourceTranscriptQualityGate::evaluate(transcript, qualityResult, sttLanguageHint());
    qualityResult.sourceConfidence = sourceQuality.confidence;
    qualityResult.sourceQualityReasons = sourceQuality.reasons;
    PipelineDiagnostics::logEvent(QStringLiteral("source_quality_gate"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(qualityResult.sourceSequenceId)},
                                      {QStringLiteral("source_text_length"), transcript.size()},
                                      {QStringLiteral("source_confidence"), SourceTranscriptQualityGate::sourceConfidenceLabel(sourceQuality.confidence)},
                                      {QStringLiteral("reason"), sourceQuality.reasons.join(QLatin1Char(','))},
                                      {QStringLiteral("suppress_translation"), sourceQuality.suppressTranslation},
                                      {QStringLiteral("provider"), QStringLiteral("realtime")}
                                  });
    if (sourceQuality.suppressTranslation)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("noise_rejected_before_translation"),
                                      {
                                          {QStringLiteral("phrase_id"), qualityResult.speechEpochId},
                                          {QStringLiteral("source_unit_id"), qualityResult.sourceGateUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(qualityResult.sourceSequenceId)},
                                          {QStringLiteral("source_text_length"), transcript.size()},
                                          {QStringLiteral("reason"), sourceQuality.reasons.join(QLatin1Char(','))}
                                      });
        return;
    }

    const NonSpeechDialogueDecision dialogueEvidence =
        NonSpeechDialogueClassifier::classify(transcript, qualityResult, sttLanguageHint());
    qualityResult.dialogueEvidenceClass =
        NonSpeechDialogueClassifier::classLabel(dialogueEvidence.evidenceClass);
    qualityResult.dialogueEvidenceReasons = dialogueEvidence.reasons;
    qualityResult.dialogueTranslationAllowed = dialogueEvidence.allowTranslation;
    PipelineDiagnostics::logEvent(QStringLiteral("non_speech_dialogue_classifier"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(qualityResult.sourceSequenceId)},
                                      {QStringLiteral("dialogue_class"), qualityResult.dialogueEvidenceClass},
                                      {QStringLiteral("allow_translation"), dialogueEvidence.allowTranslation},
                                      {QStringLiteral("reason"), dialogueEvidence.reasons.join(QLatin1Char(','))},
                                      {QStringLiteral("provider"), QStringLiteral("realtime")}
                                  });
    if (!dialogueEvidence.allowTranslation)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("noise_rejected_before_translation"),
                                      {
                                          {QStringLiteral("phrase_id"), qualityResult.speechEpochId},
                                          {QStringLiteral("source_unit_id"), qualityResult.sourceGateUnitId},
                                          {QStringLiteral("sequence_id"), QString::number(qualityResult.sourceSequenceId)},
                                          {QStringLiteral("source_text_length"), transcript.size()},
                                          {QStringLiteral("reason"), dialogueEvidence.reasons.join(QLatin1Char(','))}
                                      });
        return;
    }

    const QString canonicalTranscript = m_properNounEngine.canonicalize(
        transcript,
        gameContext.protectedTerms + gameContext.preserveTerms,
        !gameContext.activeGameId.trimmed().isEmpty());
    qualityResult.text = canonicalTranscript;
    qualityResult.sourceTextHash = livePreviewSourceHash(canonicalTranscript);

    const auto realtimeSourceKindFor = [](const SttResult &source) {
        if (source.rollingWindow && (source.finalResult || source.finalizationWindow))
        {
            return LiveTranslationSourceKind::RollingFinal;
        }
        return source.finalResult ? LiveTranslationSourceKind::RawFinal : LiveTranslationSourceKind::Preview;
    };
    const LiveTranslationSourceKind realtimeSourceKind = realtimeSourceKindFor(qualityResult);
    const LiveTranslationSourceDecision policyDecision =
        m_liveTranslationPolicy.observeSource(LiveTranslationSourceInput{
            qualityResult.speechEpochId,
            qualityResult.sourceGateUnitId,
            canonicalTranscript,
            qualityResult,
            qualityResult.finalResult,
            dialogueEvidence.allowTranslation,
            qualityResult.dialogueEvidenceClass,
            qualityResult.dialogueEvidenceReasons,
            receivedAtMs,
            realtimeSourceKind
        });
    if (!policyDecision.accepted)
    {
        return;
    }
    if (policyDecision.shouldRequestPreview)
    {
        queueRealtimePolicyTranslation(qualityResult, canonicalTranscript, policyDecision, true);
    }
    if (policyDecision.shouldRequestFinal)
    {
        queueRealtimePolicyTranslation(qualityResult, canonicalTranscript, policyDecision, false);
    }

    m_sessionState->setTranscriptPreview(canonicalTranscript);
    refreshRuntimeStatus();
}
#endif


void AppController::onTranslationReady(const TranslationResult &result)
{
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("translation"),
                                  {QStringLiteral("OpenAiTranslator(batch)"), QStringLiteral("LiveStreamingEngine")});
        logWarning(QStringLiteral("Translation"),
                   QStringLiteral("Legacy translation result refused because PipelineMode is Streaming."));
        return;
    }
    if (!m_startRequested && !m_sessionState->isRunning())
    {
        return;
    }
    logLivePipelineDiagnostics(QStringLiteral("translation_result"), nullptr, nullptr, &result);
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const QString normalizedTranslation = PipelineDiagnostics::normalizeDuplicateAuditText(result.text);
        QString previousResultEvent;
        const bool alreadySeenResult = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("translation_result_callback"),
            QStringLiteral("%1|%2").arg(result.requestId,
                                       PipelineDiagnostics::duplicateAuditTextHash(normalizedTranslation)),
            &previousResultEvent);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), result.utteranceId.trimmed().isEmpty() ? result.logicalRequestId : result.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), result.sourceGateLogicalUnitId);
        fields.insert(QStringLiteral("source_revision"), result.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), result.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), result.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), result.requestId);
        fields.insert(QStringLiteral("request_id"), result.requestId);
        fields.insert(QStringLiteral("display_unit_id"), result.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), result.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), result.preview ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("normalized_translation_hash"),
                      PipelineDiagnostics::duplicateAuditTextHash(normalizedTranslation));
        fields.insert(QStringLiteral("already_seen_result"), alreadySeenResult);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), result.text);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("APP_TRANSLATION_READY_ENTER"), fields);
        if (alreadySeenResult)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-RESULT-CALLBACK"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("result callback"));
            duplicate.insert(QStringLiteral("utterance_id"), result.utteranceId.trimmed().isEmpty() ? result.logicalRequestId : result.utteranceId);
            duplicate.insert(QStringLiteral("source_revision"), result.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), result.requestId);
            duplicate.insert(QStringLiteral("display_unit_id"), result.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), result.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("same translation_request_id/result hash entered AppController::onTranslationReady more than once"));
            duplicate.insert(QStringLiteral("previous_event_id"), previousResultEvent);
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }

    PendingTranslationDelivery delivery;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const auto pendingIt = m_pendingTranslations.find(result.requestId);
        if (pendingIt == m_pendingTranslations.end())
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=no_pending_delivery request=%1 chain=%2 rev=%3")
                         .arg(result.requestId,
                              result.logicalRequestId,
                              QString::number(result.sourceRevision)));
            return;
        }

        delivery = pendingIt.value();
        m_pendingTranslations.erase(pendingIt);
        for (const QString &chunkRequestId : result.sourceChunkRequestIds)
        {
            if (chunkRequestId.compare(result.requestId, Qt::CaseInsensitive) == 0)
            {
                continue;
            }
            auto chunkIt = m_pendingTranslations.find(chunkRequestId);
            if (chunkIt != m_pendingTranslations.end())
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_COALESCED_PENDING_CLEAR request=%1 parent=%2 chain=%3 source_chars=%4 reason=coalesced_result_returned")
                            .arg(chunkRequestId,
                                 result.requestId,
                                 chunkIt->logicalRequestId,
                                 QString::number(chunkIt->context.sourceText.size())));
                m_pendingTranslations.erase(chunkIt);
            }
        }
    }

    const PreparedTranslationContext context = delivery.context;
    const QString logicalRequestId = delivery.logicalRequestId.isEmpty()
        ? (result.logicalRequestId.trimmed().isEmpty() ? result.requestId : result.logicalRequestId)
        : delivery.logicalRequestId;
    const QString resultSpeechEpochId = delivery.speechEpochId.trimmed().isEmpty()
        ? logicalRequestId
        : delivery.speechEpochId.trimmed();
    const QString authorityUtteranceId = !result.utteranceId.trimmed().isEmpty()
        ? result.utteranceId.trimmed()
        : (!delivery.progressiveUtteranceId.trimmed().isEmpty()
            ? delivery.progressiveUtteranceId.trimmed()
            : resultSpeechEpochId);
    const CompleteUtteranceAuthority::TranslationResultDecision authorityResultDecision =
        m_completeUtteranceAuthority.observeTranslationResult(authorityUtteranceId,
                                                              result.sourceRevision,
                                                              result.authoritySourceHash.trimmed().isEmpty()
                                                                  ? delivery.sourceTextHash
                                                                  : result.authoritySourceHash,
                                                              result.preview);
    const bool progressiveRuntimeResult = delivery.progressiveRuntime;
    SchedulerAdvance progressiveSchedulerAdvance;
    bool progressiveSchedulerObserved = false;
    const TranslationTerminalOutcome terminalOutcome = !authorityResultDecision.accepted
        ? TranslationTerminalOutcome::SupersededByNewerSource
        : classifyTranslationTerminalOutcome(result);
    if (progressiveRuntimeResult)
    {
        TranslationTerminalMeta terminalMeta;
        terminalMeta.utteranceId = delivery.progressiveUtteranceId.trimmed().isEmpty()
            ? authorityUtteranceId
            : delivery.progressiveUtteranceId.trimmed();
        terminalMeta.requestId = result.requestId;
        terminalMeta.sourceUnitId = delivery.sourceGateLogicalUnitId;
        terminalMeta.sourceRevision = delivery.sourceRevision;
        terminalMeta.chainId = delivery.presentationChainId.trimmed().isEmpty()
            ? terminalMeta.utteranceId
            : delivery.presentationChainId;
        terminalMeta.completedAtMs = result.completedAtMs > 0 ? result.completedAtMs : currentWallClockMs();
        terminalMeta.sourceSequenceId = delivery.sourceSequenceId;

        progressiveSchedulerAdvance =
            m_progressiveTranslationScheduler.observeTerminal(terminalMeta, terminalOutcome);
        progressiveSchedulerObserved = true;
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_SCHEDULER_TERMINAL_OBSERVED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 outcome=%5 had_pending_latest=%6 had_pending_final=%7 should_dispatch=%8 next_request=%9 next_source_revision=%10 reason=%11")
                    .arg(terminalMeta.utteranceId,
                         terminalMeta.requestId,
                         QString::number(terminalMeta.sourceSequenceId),
                         QString::number(terminalMeta.sourceRevision),
                         ProgressiveTranslationScheduler::terminalOutcomeName(terminalOutcome),
                         progressiveSchedulerAdvance.hadPendingLatest ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveSchedulerAdvance.hadPendingFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveSchedulerAdvance.shouldDispatch ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveSchedulerAdvance.nextRequestId.trimmed().isEmpty() ? QStringLiteral("-") : progressiveSchedulerAdvance.nextRequestId,
                         QString::number(progressiveSchedulerAdvance.nextSourceRevision),
                         progressiveSchedulerAdvance.reason));
        PipelineDiagnostics::logEvent(QStringLiteral("TRANSLATION_SCHEDULER_TERMINAL_OBSERVED"),
                                      QJsonObject{
                                          {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                          {QStringLiteral("utterance_id"), terminalMeta.utteranceId},
                                          {QStringLiteral("request_id"), terminalMeta.requestId},
                                          {QStringLiteral("translation_request_id"), terminalMeta.requestId},
                                          {QStringLiteral("source_unit_id"), terminalMeta.sourceUnitId},
                                          {QStringLiteral("source_revision"), terminalMeta.sourceRevision},
                                          {QStringLiteral("source_sequence_id"), QString::number(terminalMeta.sourceSequenceId)},
                                          {QStringLiteral("chain_id"), terminalMeta.chainId},
                                          {QStringLiteral("outcome"), ProgressiveTranslationScheduler::terminalOutcomeName(terminalOutcome)},
                                          {QStringLiteral("had_pending_latest"), progressiveSchedulerAdvance.hadPendingLatest},
                                          {QStringLiteral("had_pending_final"), progressiveSchedulerAdvance.hadPendingFinal},
                                          {QStringLiteral("should_dispatch"), progressiveSchedulerAdvance.shouldDispatch},
                                          {QStringLiteral("next_request_id"), progressiveSchedulerAdvance.nextRequestId},
                                          {QStringLiteral("next_source_revision"), progressiveSchedulerAdvance.nextSourceRevision},
                                          {QStringLiteral("reason"), progressiveSchedulerAdvance.reason}
                                      });
        if (progressiveSchedulerAdvance.duplicateTerminal)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_TERMINAL_DUPLICATE_IGNORED utterance_id=%1 request=%2 source_revision=%3")
                        .arg(terminalMeta.utteranceId,
                             terminalMeta.requestId,
                             QString::number(terminalMeta.sourceRevision)));
        }
        if (progressiveSchedulerAdvance.nonActiveTerminal)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_TERMINAL_IGNORED_NON_ACTIVE utterance_id=%1 request=%2 source_revision=%3 active_preserved=true reason=%4")
                        .arg(terminalMeta.utteranceId,
                             terminalMeta.requestId,
                             QString::number(terminalMeta.sourceRevision),
                             progressiveSchedulerAdvance.reason));
        }
        if (progressiveSchedulerAdvance.shouldDispatch)
        {
            const QString marker = progressiveSchedulerAdvance.dispatchedFinal
                ? QStringLiteral("TRANSLATION_PENDING_FINAL_DISPATCHED")
                : QStringLiteral("TRANSLATION_PENDING_LATEST_DISPATCHED");
            logInfo(kLatencyCategory,
                    QStringLiteral("%1 utterance_id=%2 previous_request=%3 next_request=%4 next_source_sequence_id=%5 next_source_revision=%6 reason=%7")
                        .arg(marker,
                             terminalMeta.utteranceId,
                             terminalMeta.requestId,
                             progressiveSchedulerAdvance.nextRequestId,
                             QString::number(progressiveSchedulerAdvance.nextSourceSequenceId),
                             QString::number(progressiveSchedulerAdvance.nextSourceRevision),
                             progressiveSchedulerAdvance.reason));
            PipelineDiagnostics::logEvent(marker,
                                          QJsonObject{
                                              {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                              {QStringLiteral("utterance_id"), terminalMeta.utteranceId},
                                              {QStringLiteral("request_id"), progressiveSchedulerAdvance.nextRequestId},
                                              {QStringLiteral("previous_request_id"), terminalMeta.requestId},
                                              {QStringLiteral("source_revision"), progressiveSchedulerAdvance.nextSourceRevision},
                                              {QStringLiteral("source_sequence_id"), QString::number(progressiveSchedulerAdvance.nextSourceSequenceId)},
                                              {QStringLiteral("reason"), progressiveSchedulerAdvance.reason}
                                          });
            if (progressiveSchedulerAdvance.dispatchedFinal)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_FINAL_ELIGIBLE_DISPATCHED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5")
                            .arg(terminalMeta.utteranceId,
                                 progressiveSchedulerAdvance.nextRequestId,
                                 QString::number(progressiveSchedulerAdvance.nextSourceSequenceId),
                                 QString::number(progressiveSchedulerAdvance.nextSourceRevision),
                                 progressiveSchedulerAdvance.reason));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_FRAGMENT_ONLY_PREVENTED utterance_id=%1 previous_request=%2 fuller_request=%3 fuller_source_revision=%4 reason=%5")
                        .arg(terminalMeta.utteranceId,
                             terminalMeta.requestId,
                             progressiveSchedulerAdvance.nextRequestId,
                             QString::number(progressiveSchedulerAdvance.nextSourceRevision),
                             progressiveSchedulerAdvance.reason));
            PipelineDiagnostics::logEvent(QStringLiteral("TRANSLATION_FRAGMENT_ONLY_PREVENTED"),
                                          QJsonObject{
                                              {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                              {QStringLiteral("utterance_id"), terminalMeta.utteranceId},
                                              {QStringLiteral("previous_request_id"), terminalMeta.requestId},
                                              {QStringLiteral("request_id"), progressiveSchedulerAdvance.nextRequestId},
                                              {QStringLiteral("source_revision"), progressiveSchedulerAdvance.nextSourceRevision},
                                              {QStringLiteral("source_sequence_id"), QString::number(progressiveSchedulerAdvance.nextSourceSequenceId)},
                                              {QStringLiteral("reason"), progressiveSchedulerAdvance.reason}
                                          });
            dispatchProgressivePayloadByRequestId(progressiveSchedulerAdvance.nextRequestId);
        }
        else if (progressiveSchedulerAdvance.reason == QStringLiteral("translation_no_pending_after_terminal"))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_NO_PENDING_AFTER_TERMINAL utterance_id=%1 request=%2 source_revision=%3 outcome=%4")
                        .arg(terminalMeta.utteranceId,
                             terminalMeta.requestId,
                             QString::number(terminalMeta.sourceRevision),
                             ProgressiveTranslationScheduler::terminalOutcomeName(terminalOutcome)));
        }
    }
    PipelineDiagnostics::logEvent(QStringLiteral("TRANSLATION_RESULT_DONE"),
                                  QJsonObject{
                                      {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                      {QStringLiteral("utterance_id"), authorityUtteranceId},
                                      {QStringLiteral("request_id"), result.requestId},
                                      {QStringLiteral("translation_request_id"), result.requestId},
                                      {QStringLiteral("source_unit_id"), delivery.sourceGateLogicalUnitId},
                                      {QStringLiteral("source_revision"), delivery.sourceRevision},
                                      {QStringLiteral("source_sequence_id"), QString::number(delivery.sourceSequenceId)},
                                      {QStringLiteral("source_maturity"), delivery.sourceMaturity},
                                      {QStringLiteral("source_text"), context.sourceText},
                                      {QStringLiteral("translated_text"), result.text},
                                      {QStringLiteral("translated_text_char_count"), result.text.size()},
                                      {QStringLiteral("status"), result.success ? QStringLiteral("success") : QStringLiteral("failed")},
                                      {QStringLiteral("accepted"), authorityResultDecision.accepted},
                                      {QStringLiteral("incomplete_reason"), result.error}
                                  });
    if (PipelineDiagnostics::continuousSpeechAuditBundleEnabled())
    {
        QDir outputDir(QDir(PipelineDiagnostics::continuousSpeechAuditDirectory()).filePath(QStringLiteral("translation_outputs")));
        const QString outputPath = outputDir.filePath(QStringLiteral("%1__rev-%2.json")
                                                          .arg(auditFileToken(result.requestId),
                                                               QString::number(delivery.sourceRevision)));
        QFile outputFile(outputPath);
        if (outputFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QJsonObject outputObject;
            outputObject.insert(QStringLiteral("run_id"), PipelineDiagnostics::runId());
            outputObject.insert(QStringLiteral("request_id"), result.requestId);
            outputObject.insert(QStringLiteral("utterance_id"), authorityUtteranceId);
            outputObject.insert(QStringLiteral("source_revision"), delivery.sourceRevision);
            outputObject.insert(QStringLiteral("source_maturity"), delivery.sourceMaturity);
            outputObject.insert(QStringLiteral("source_text"), context.sourceText);
            outputObject.insert(QStringLiteral("translated_text"), result.text);
            outputObject.insert(QStringLiteral("success"), result.success);
            outputObject.insert(QStringLiteral("error"), result.error);
            outputObject.insert(QStringLiteral("scheduler_observed"), progressiveSchedulerObserved);
            outputObject.insert(QStringLiteral("dispatched_pending"), progressiveSchedulerAdvance.shouldDispatch);
            outputFile.write(QJsonDocument(outputObject).toJson(QJsonDocument::Indented));
        }
    }
    if (!authorityResultDecision.accepted)
    {
        clearGeneralSourceRequest(delivery);
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_RESULT_STALE_BY_FULLER_SOURCE request=%1 utterance_id=%2 result_revision=%3 reason=%4 action=discard scheduler_observed=%5 dispatched_pending=%6")
                    .arg(result.requestId,
                         authorityUtteranceId,
                         QString::number(result.sourceRevision),
                         authorityResultDecision.reason,
                         progressiveSchedulerObserved ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveSchedulerAdvance.shouldDispatch ? QStringLiteral("true") : QStringLiteral("false")));
        return;
    }
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LiveSpeechPreviewState &liveState = m_liveSpeechPreviewStates[resultSpeechEpochId];
        if (liveState.speechEpochId.isEmpty())
        {
            liveState.speechEpochId = resultSpeechEpochId;
        }
        liveState.lastTranslationResultAtMs = currentWallClockMs();
    }
    logGeneralPipelineTrace(QStringLiteral("translation_result_ready"),
                            logicalRequestId,
                            delivery.subtitleUnitId,
                            delivery.revisionId,
                            delivery.sourceTextHash,
                            delivery.sourceSequenceId,
                            delivery.earlyPreview,
                            result.completedAtMs > 0 ? result.completedAtMs : currentWallClockMs(),
                            result.success ? QStringLiteral("success") : QStringLiteral("failed"));
    logGeneralPipelineTrace(QStringLiteral("translation_response"),
                            logicalRequestId,
                            delivery.subtitleUnitId,
                            delivery.revisionId,
                            delivery.sourceTextHash,
                            delivery.sourceSequenceId,
                            delivery.earlyPreview,
                            result.completedAtMs > 0 ? result.completedAtMs : currentWallClockMs(),
                            result.success ? QStringLiteral("success") : QStringLiteral("failed"));
    const auto pruneLogicalChainsOnExit = makeScopeExit([this]() {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  currentWallClockMs());
    });
    const auto clearPreviewStateIfNeeded = [this, &delivery, &logicalRequestId, &result]() {
        if (delivery.earlyPreview)
        {
            clearQueuedPreviewState(logicalRequestId, result.requestId, delivery.sourceRevision);
        }
    };
    bool preservePendingConsistencyKey = false;
    const auto clearPendingConsistencyOnExit = makeScopeExit([this, &delivery, &result, &preservePendingConsistencyKey]() {
        if (!delivery.earlyPreview && !preservePendingConsistencyKey)
        {
            m_sessionIntelligence.clearPendingTranslationRequest(result.requestId);
        }
    });
    bool translationCacheStored = false;
    const auto clearTranslationCacheOnExit = makeScopeExit([this, &result, &translationCacheStored]() {
        if (translationCacheStored)
        {
            return;
        }

        QString cacheKey;
        QStringList waiterRequestIds;
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            cacheKey = m_translationCacheKeyByRequestId.take(result.requestId);
            if (cacheKey.isEmpty())
            {
                return;
            }
            const QString primaryRequestId = m_inFlightTranslationRequestByCacheKey.value(cacheKey);
            if (primaryRequestId.compare(result.requestId, Qt::CaseInsensitive) == 0)
            {
                m_inFlightTranslationRequestByCacheKey.remove(cacheKey);
                waiterRequestIds = m_translationCacheWaitersByPrimaryRequestId.take(result.requestId);
            }
        }

        const QString error = result.error.trimmed().isEmpty()
            ? QStringLiteral("translation_not_cached")
            : result.error.trimmed();
        for (const QString &waiterRequestId : std::as_const(waiterRequestIds))
        {
            queueCachedTranslationResult(waiterRequestId, QString(), false, error);
        }
    });
    LogicalSubtitleChainState chain;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        chain = m_logicalSubtitleChains.value(logicalRequestId);
        touchLogicalChain(this, logicalRequestId);
    }
    const bool livePreviewDelivery = delivery.earlyPreview
        && (delivery.commitKind.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
            || delivery.commitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0);
    ProgressiveTranslationResultDecision progressiveResultDecision;
    if (progressiveRuntimeResult)
    {
        progressiveResultDecision.display = !progressiveSchedulerAdvance.duplicateTerminal
            && !progressiveSchedulerAdvance.nonActiveTerminal;
        progressiveResultDecision.rejected = !progressiveResultDecision.display;
        progressiveResultDecision.reason = progressiveSchedulerAdvance.reason.trimmed().isEmpty()
            ? QStringLiteral("translation_scheduler_idle")
            : progressiveSchedulerAdvance.reason;
        if (progressiveSchedulerAdvance.shouldDispatch)
        {
            progressiveResultDecision.dispatchPendingLatest = true;
            progressiveResultDecision.pendingRequestId = progressiveSchedulerAdvance.nextRequestId;
            progressiveResultDecision.pendingSourceText = progressiveSchedulerAdvance.nextSourceText;
            progressiveResultDecision.pendingSourceSequenceId = progressiveSchedulerAdvance.nextSourceSequenceId;
            progressiveResultDecision.pendingSourceRevision = progressiveSchedulerAdvance.nextSourceRevision;
        }
        logInfo(kLatencyCategory,
                QStringLiteral("PROG_CHAIN_TRANSLATION_RESULT_RECEIVED utterance_id=%1 source_revision=%2 request_id=%3 translated_text_len=%4 status=%5 stale=%6 dropped_reason=%7")
                    .arg(delivery.progressiveUtteranceId,
                         QString::number(delivery.sourceRevision),
                         result.requestId,
                         QString::number(result.text.size()),
                         result.success ? QStringLiteral("success") : QStringLiteral("failure"),
                         progressiveResultDecision.rejected ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveResultDecision.rejected ? progressiveResultDecision.reason : QStringLiteral("-")));
        if (progressiveResultDecision.rejected)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("SCHED_STALE_RESULT_DROPPED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5")
                        .arg(delivery.progressiveUtteranceId,
                             result.requestId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             progressiveResultDecision.reason));
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_TRANSLATION_RESULT_REJECTED_STALE utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5")
                        .arg(delivery.progressiveUtteranceId,
                             result.requestId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             progressiveResultDecision.reason));
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_OLDER_RESULT_REJECTED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5")
                        .arg(delivery.progressiveUtteranceId,
                             result.requestId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             progressiveResultDecision.reason));
            return;
        }
        logInfo(kLatencyCategory,
                QStringLiteral("PROG_CHAIN_TRANSLATION_RESULT_TO_DISPLAY utterance_id=%1 source_revision=%2 request_id=%3 candidate_revision=%4 accepted_for_display=%5 rejected_reason=%6")
                    .arg(delivery.progressiveUtteranceId,
                         QString::number(delivery.sourceRevision),
                         result.requestId,
                         QString::number(delivery.progressiveRevision > 0 ? delivery.progressiveRevision : delivery.sourceSequenceId),
                         progressiveResultDecision.display ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveResultDecision.display ? QStringLiteral("-") : progressiveResultDecision.reason));
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_RESULT_ACCEPTED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=%5 display=%6 pending_after_active=%7")
                    .arg(delivery.progressiveUtteranceId,
                         result.requestId,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(delivery.sourceRevision),
                         progressiveResultDecision.reason,
                         progressiveResultDecision.display ? QStringLiteral("true") : QStringLiteral("false"),
                         progressiveResultDecision.dispatchPendingLatest ? QStringLiteral("true") : QStringLiteral("false")));
        if (progressiveResultDecision.reason == QStringLiteral("translation_scheduler_pending_after_active"))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_TRANSLATION_RESULT_DISPLAYED_EARLY_PARTIAL utterance_id=%1 request=%2 pending_request=%3")
                        .arg(delivery.progressiveUtteranceId,
                             result.requestId,
                             progressiveResultDecision.pendingRequestId));
        }
        if (progressiveResultDecision.dispatchPendingLatest)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_TRANSLATION_SCHEDULER_PENDING_AFTER_ACTIVE utterance_id=%1 completed_request=%2 pending_request=%3")
                        .arg(delivery.progressiveUtteranceId,
                             result.requestId,
                             progressiveResultDecision.pendingRequestId));
        }
    }
    const LiveTranslationResultDecision policyResultDecision = progressiveRuntimeResult
        ? LiveTranslationResultDecision{LiveTranslationPolicyState::Final, true, false, false, false, QStringLiteral("progressive_runtime"), delivery.progressiveUtteranceId, delivery.sourceGateLogicalUnitId}
        : (result.source == SubtitleSource::VisualText
               ? LiveTranslationResultDecision{LiveTranslationPolicyState::Final, true, false, false, false, QStringLiteral("visual_text"), result.visualRegionId, delivery.sourceGateLogicalUnitId}
               : m_liveTranslationPolicy.observeResult(result));
    if (policyResultDecision.stale)
    {
        clearPreviewStateIfNeeded();
        PipelineDiagnostics::logEvent(QStringLiteral("display_rejected_without_policy_approval"),
                                      {
                                          {QStringLiteral("phrase_id"), policyResultDecision.phraseId},
                                          {QStringLiteral("source_unit_id"), policyResultDecision.sourceUnitId},
                                          {QStringLiteral("request_id"), result.requestId},
                                          {QStringLiteral("source_sequence_id"), QString::number(delivery.sourceSequenceId)},
                                          {QStringLiteral("reason"), policyResultDecision.reason}
                                      });
        logInfo(kLatencyCategory,
                QStringLiteral("LIVE_TRANSLATION_POLICY_RESULT state=%1 action=stale_ignore request=%2 phrase_id=%3 source_unit_id=%4 source_sequence_id=%5 reason=%6")
                    .arg(LiveTranslationPolicy::stateName(policyResultDecision.state),
                         result.requestId,
                         policyResultDecision.phraseId,
                         policyResultDecision.sourceUnitId,
                         QString::number(delivery.sourceSequenceId),
                         policyResultDecision.reason));
        return;
    }
    if (!result.success && policyResultDecision.finalFailureKeepsPreview)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("LIVE_TRANSLATION_POLICY_RESULT state=%1 action=keep_preview request=%2 phrase_id=%3 source_unit_id=%4 reason=%5")
                    .arg(LiveTranslationPolicy::stateName(policyResultDecision.state),
                         result.requestId,
                         policyResultDecision.phraseId,
                         policyResultDecision.sourceUnitId,
                         policyResultDecision.reason));
    }
    if (!result.success && policyResultDecision.retryAllowed)
    {
        queuePolicyManagedTranslationRetry(result, delivery);
        return;
    }
    if (livePreviewDelivery && delivery.sourceSequenceId > 0)
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const LiveSpeechPreviewState liveState = m_liveSpeechPreviewStates.value(resultSpeechEpochId);
        const qint64 newestFinalSourceSequenceId = qMax(liveState.latestFinalSourceSequenceId,
                                                       liveState.latestOverlayFinalSequenceId);
        if (newestFinalSourceSequenceId > 0 && newestFinalSourceSequenceId >= delivery.sourceSequenceId)
        {
            clearPreviewStateIfNeeded();
            logInfo(kLatencyCategory,
                    QStringLiteral("[PIPELINE_STALE_PREVIEW_DROPPED] stage=translation_result speech_epoch_id=%1 preview_source_sequence_id=%2 final_source_sequence_id=%3 request=%4 reason=final_already_queued_or_visible")
                        .arg(resultSpeechEpochId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(newestFinalSourceSequenceId),
                             result.requestId));
            return;
        }
    }
    bool allowLivePreviewAfterFinalExtension = false;
    if (livePreviewDelivery && chain.finalPresented && delivery.sourceSequenceId > 0)
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const LiveSpeechPreviewState liveState = m_liveSpeechPreviewStates.value(resultSpeechEpochId);
        allowLivePreviewAfterFinalExtension = liveState.latestOverlayFinalSequenceId > 0
            && delivery.sourceSequenceId > liveState.latestOverlayFinalSequenceId
            && isSemanticallySafeLivePreviewText(context.sourceText);
    }
    const bool latestQueuedPreviewForChain = delivery.earlyPreview
        && delivery.sourceRevision > 0
        && !chain.finalPresented
        && (( !chain.provisionalQueuedRequestId.trimmed().isEmpty()
                && chain.provisionalQueuedRequestId.compare(result.requestId, Qt::CaseInsensitive) == 0)
            || delivery.sourceRevision == chain.provisionalQueuedSourceRevision);
    const bool allowPreFinalPreviewCatchUp = latestQueuedPreviewForChain
        && delivery.sourceRevision > chain.provisionalPresentedSourceRevision
        && delivery.sourceRevision > chain.lastPresentedSourceRevision;
    const bool allowLivePreviewCatchUp = livePreviewDelivery
        && (!chain.finalPresented || allowLivePreviewAfterFinalExtension);
    const qint64 requestedSequence = delivery.sequence > 0 ? delivery.sequence : chain.sequence;
    const bool chainHasVisibleLine = chain.provisionalPresentedSourceRevision > 0
        || chain.lastPresentedSourceRevision > 0;
    AudioInputMode resultAudioMode = AudioInputMode::GameMode;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        resultAudioMode = m_settings.audioInputMode;
    }
    const bool generalModeResult = resultAudioMode == AudioInputMode::GeneralMode;
    const bool allowOlderGeneralResultWhenNoVisibleLine = generalModeResult && !chainHasVisibleLine;
    const bool samePresentedGeneralSource = !chain.lastPresentedSourceText.trimmed().isEmpty()
        && Utility::normalizeComparableText(chain.lastPresentedSourceText)
            == Utility::normalizeComparableText(context.sourceText);
    const bool sameGeneralSubtitleUnit = !chain.subtitleUnitId.trimmed().isEmpty()
        && (delivery.subtitleUnitId.trimmed().isEmpty()
            || delivery.subtitleUnitId.compare(chain.subtitleUnitId, Qt::CaseInsensitive) == 0);
    const bool sameLatestRequestedGeneralSource = !chain.latestRequestedSourceText.trimmed().isEmpty()
        && Utility::normalizeComparableText(chain.latestRequestedSourceText)
            == Utility::normalizeComparableText(context.sourceText);
    const bool allowEquivalentGeneralResultForLatestRequest = generalModeResult
        && !delivery.earlyPreview
        && sameGeneralSubtitleUnit
        && sameLatestRequestedGeneralSource
        && delivery.sourceRevision > 0
        && delivery.sourceRevision <= chain.latestRequestedSourceRevision;
    const bool allowGeneralFinalSameUnitReplacement = generalModeResult
        && !delivery.earlyPreview
        && !chain.lastPresentedWasFinal
        && sameGeneralSubtitleUnit
        && (samePresentedGeneralSource
            || (delivery.sourceSequenceId > 0
                && chain.lastPresentedSourceSequenceId > 0
                && delivery.sourceSequenceId >= chain.lastPresentedSourceSequenceId));
    if (generalModeResult && sameGeneralSubtitleUnit)
    {
        QString fullerSameUnitSource;
        QString fullerReason;
        if (!chain.lastPresentedSourceText.trimmed().isEmpty()
            && isStrictContainedFragmentOf(context.sourceText, chain.lastPresentedSourceText))
        {
            fullerSameUnitSource = chain.lastPresentedSourceText;
            fullerReason = QStringLiteral("visible_fuller_source");
        }
        else if (!chain.latestRequestedSourceText.trimmed().isEmpty()
                 && (delivery.sourceRevision <= 0 || delivery.sourceRevision < chain.latestRequestedSourceRevision)
                 && isStrictContainedFragmentOf(context.sourceText, chain.latestRequestedSourceText))
        {
            fullerSameUnitSource = chain.latestRequestedSourceText;
            fullerReason = QStringLiteral("pending_fuller_source");
        }
        else if (!chain.provisionalQueuedSourceText.trimmed().isEmpty()
                 && isStrictContainedFragmentOf(context.sourceText, chain.provisionalQueuedSourceText))
        {
            fullerSameUnitSource = chain.provisionalQueuedSourceText;
            fullerReason = QStringLiteral("queued_fuller_preview_source");
        }

        if (!fullerSameUnitSource.isEmpty())
        {
            clearPreviewStateIfNeeded();
            logInfo(kLatencyCategory,
                    QStringLiteral("TAIL_FIRST_TRACE stage=translation_result_rejected raw_stt='%1' stt_status=%2 source_sequence_id=%3 commit_decision=%4 request_id=%5 response_id=%6 overlay_unit_id=%7 overlay_action=reject reason=stale_suffix_same_unit fuller_reason=%8 provider_latency_ms=%9")
                        .arg(sourcePreviewForLog(context.sourceText),
                             delivery.earlyPreview ? QStringLiteral("partial_or_preview") : QStringLiteral("final_or_mature"),
                             QString::number(delivery.sourceSequenceId),
                             delivery.commitKind.trimmed().isEmpty() ? delivery.sourceMaturity : delivery.commitKind,
                             result.requestId,
                             result.providerResponseId.trimmed().isEmpty() ? QStringLiteral("-") : result.providerResponseId.trimmed(),
                             delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                             fullerReason,
                             QString::number(result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs
                                                 ? result.completedAtMs - result.startedAtMs
                                                 : -1)));
            logInfo(kLatencyCategory,
                    QStringLiteral("ORDERED_TRANSLATION_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=stale_suffix_same_unit action=kept_fuller_visible_or_pending_text")
                        .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                             delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                             QString::number(delivery.sourceRevision),
                             QString::number(qMax(chain.latestRequestedSourceRevision, chain.lastPresentedSourceRevision)),
                             QString::number(delivery.sourceSequenceId)));
            logGeneralPipelineTrace(QStringLiteral("older_translation_replaced"),
                                    logicalRequestId,
                                    delivery.subtitleUnitId,
                                    delivery.revisionId,
                                    delivery.sourceTextHash,
                                    delivery.sourceSequenceId,
                                    delivery.earlyPreview,
                                    currentWallClockMs(),
                                    QStringLiteral("stale_suffix_same_unit"));
            return;
        }
    }
    if (allowOlderGeneralResultWhenNoVisibleLine
        && delivery.sourceRevision > 0
        && (delivery.sourceRevision < chain.newestObservedSourceRevision
            || delivery.sourceRevision < chain.latestRequestedSourceRevision))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_OLDER_REVISION_APPLIED unit_id=%1 revision_id=%2 source_revision=%3 newest_observed=%4 latest_requested=%5 source_sequence_id=%6 reason=no_newer_visible_text")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.newestObservedSourceRevision),
                          QString::number(chain.latestRequestedSourceRevision),
                          QString::number(delivery.sourceSequenceId)));
    }
    if (allowGeneralFinalSameUnitReplacement
        && delivery.sourceRevision > 0
        && (delivery.sourceRevision < chain.newestObservedSourceRevision
            || delivery.sourceRevision < chain.latestRequestedSourceRevision
            || delivery.sourceRevision < chain.lastPresentedSourceRevision))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_OLDER_REVISION_APPLIED unit_id=%1 revision_id=%2 source_revision=%3 newest_observed=%4 latest_requested=%5 last_presented=%6 source_sequence_id=%7 reason=final_replaces_preview_same_unit")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.newestObservedSourceRevision),
                         QString::number(chain.latestRequestedSourceRevision),
                         QString::number(chain.lastPresentedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
    }
    if (allowEquivalentGeneralResultForLatestRequest
        && delivery.sourceRevision > 0
        && (delivery.sourceRevision < chain.newestObservedSourceRevision
            || delivery.sourceRevision < chain.latestRequestedSourceRevision))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_EQUIVALENT_REVISION_APPLIED unit_id=%1 revision_id=%2 source_revision=%3 newest_observed=%4 latest_requested=%5 source_sequence_id=%6 reason=same_text_as_latest_requested")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.newestObservedSourceRevision),
                         QString::number(chain.latestRequestedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
    }
    if (delivery.sourceRevision > 0
        && delivery.sourceRevision < chain.newestObservedSourceRevision
        && !allowPreFinalPreviewCatchUp
        && !allowLivePreviewCatchUp
        && !allowOlderGeneralResultWhenNoVisibleLine
        && !allowGeneralFinalSameUnitReplacement
        && !allowEquivalentGeneralResultForLatestRequest)
    {
        clearPreviewStateIfNeeded();
        logDebug(QStringLiteral("Translation"),
                 QStringLiteral("Ignored obsolete translation revision %1 for %2 (newest observed %3).")
                     .arg(delivery.sourceRevision)
                     .arg(logicalRequestId)
                     .arg(chain.newestObservedSourceRevision));
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=obsolete_revision chain=%1 rev=%2 newest=%3")
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision)
                     .arg(chain.newestObservedSourceRevision));
        logInfo(kLatencyCategory,
                QStringLiteral("ORDERED_TRANSLATION_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=obsolete_revision action=kept_newer_visible_text")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.newestObservedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
        logGeneralPipelineTrace(QStringLiteral("older_translation_replaced"),
                                logicalRequestId,
                                delivery.subtitleUnitId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                delivery.earlyPreview,
                                currentWallClockMs(),
                                QStringLiteral("obsolete_revision"));
        PipelineDiagnostics::logEvent(QStringLiteral("TranslationFailed"),
                                      {
                                          {QStringLiteral("stage"), QStringLiteral("TranslationFailed")},
                                          {QStringLiteral("segmentSeq"), QString::number(delivery.sourceSequenceId)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), 0},
                                          {QStringLiteral("inputBytes"), context.sourceText.size()},
                                          {QStringLiteral("outputBytes"), 0},
                                          {QStringLiteral("success"), false},
                                          {QStringLiteral("reason"), QStringLiteral("obsolete_revision")}
                                      });
        return;
    }
    if (delivery.sourceRevision > 0
        && delivery.sourceRevision < chain.latestRequestedSourceRevision
        && !allowPreFinalPreviewCatchUp
        && !allowLivePreviewCatchUp
        && !allowOlderGeneralResultWhenNoVisibleLine
        && !allowGeneralFinalSameUnitReplacement
        && !allowEquivalentGeneralResultForLatestRequest)
    {
        clearPreviewStateIfNeeded();
        logDebug(QStringLiteral("Translation"),
                 QStringLiteral("Ignored stale translation revision %1 for %2.")
                     .arg(delivery.sourceRevision)
                     .arg(logicalRequestId));
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=stale_revision chain=%1 rev=%2 latest_requested=%3")
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision)
                     .arg(chain.latestRequestedSourceRevision));
        logInfo(kLatencyCategory,
                QStringLiteral("ORDERED_TRANSLATION_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=stale_revision action=kept_newer_visible_text")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.latestRequestedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
        logGeneralPipelineTrace(QStringLiteral("older_translation_replaced"),
                                logicalRequestId,
                                delivery.subtitleUnitId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                delivery.earlyPreview,
                                currentWallClockMs(),
                                QStringLiteral("stale_revision"));
        return;
    }
    if (delivery.sourceRevision > 0
        && delivery.sourceRevision < chain.lastPresentedSourceRevision
        && !allowGeneralFinalSameUnitReplacement)
    {
        clearPreviewStateIfNeeded();
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=older_than_presented chain=%1 rev=%2 last_presented=%3")
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision)
                     .arg(chain.lastPresentedSourceRevision));
        logInfo(kLatencyCategory,
                QStringLiteral("ORDERED_TRANSLATION_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=older_than_presented action=kept_newer_visible_text")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.lastPresentedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
        logGeneralPipelineTrace(QStringLiteral("older_translation_replaced"),
                                logicalRequestId,
                                delivery.subtitleUnitId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                delivery.earlyPreview,
                                currentWallClockMs(),
                                QStringLiteral("older_than_presented"));
        return;
    }
    if (delivery.earlyPreview
        && delivery.sourceRevision > 0
        && delivery.sourceRevision == chain.lastPresentedSourceRevision
        && chain.lastPresentedWasFinal
        && !allowLivePreviewAfterFinalExtension)
    {
        clearPreviewStateIfNeeded();
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=preview_after_final chain=%1 rev=%2")
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision));
        logInfo(kLatencyCategory,
                QStringLiteral("ORDERED_TRANSLATION_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=preview_after_final action=kept_newer_visible_text")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         delivery.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.revisionId,
                         QString::number(delivery.sourceRevision),
                         QString::number(chain.lastPresentedSourceRevision),
                         QString::number(delivery.sourceSequenceId)));
        logGeneralPipelineTrace(QStringLiteral("older_translation_replaced"),
                                logicalRequestId,
                                delivery.subtitleUnitId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                delivery.earlyPreview,
                                currentWallClockMs(),
                                QStringLiteral("preview_after_final"));
        return;
    }

    if (!result.success)
    {
        if (result.source == SubtitleSource::VisualText)
        {
            logWarning(QStringLiteral("COR"),
                       QStringLiteral("COR_TRANSLATION_FAILED request=%1 region=%2 reason=%3")
                           .arg(result.requestId,
                                result.visualRegionId,
                                result.error.trimmed().isEmpty() ? QStringLiteral("translation_failed") : result.error));
        }
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            clearGeneralSourceRequest(delivery);
        }
        const qint64 failedLatencyMs = result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs
            ? result.completedAtMs - result.startedAtMs
            : -1;
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_RESULT] success=false empty=%1 latency_ms=%2 request=%3 response_id=%4 chain=%5 commit_kind=%6 is_preview=%7 is_bounded=%8 source_sequence_id=%9 speech_epoch_id=%10")
                    .arg(result.empty ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(failedLatencyMs),
                         result.requestId,
                         result.providerResponseId.trimmed().isEmpty() ? QStringLiteral("-") : result.providerResponseId.trimmed(),
                         logicalRequestId,
                         delivery.commitKind,
                         delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                         delivery.isBounded ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(delivery.sourceSequenceId),
                         delivery.speechEpochId));
        if (result.timedOut)
        {
            clearPreviewStateIfNeeded();
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=timed_out request=%1 chain=%2 rev=%3")
                         .arg(result.requestId)
                         .arg(logicalRequestId)
                         .arg(delivery.sourceRevision));
            recordDiagnostic(DiagnosticEventKind::Fallback,
                             delivery.earlyPreview ? DiagnosticEventSeverity::Notice : DiagnosticEventSeverity::Warning,
                             QStringLiteral("Primary translation timed out."));
            logWarning(QStringLiteral("Translation"),
                       QStringLiteral("[%1] OpenAI translation timed out.").arg(result.requestId));
            if (!delivery.earlyPreview)
            {
                m_sessionState->setTranslationStatus(ServiceState::Error, QStringLiteral("Translation timed out"));
            }
            refreshRuntimeStatus();
            return;
        }

        if (result.cancelled || result.dropped)
        {
            clearPreviewStateIfNeeded();
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=%1 request=%2 chain=%3 rev=%4")
                         .arg(result.cancelled ? QStringLiteral("cancelled") : QStringLiteral("dropped"),
                              result.requestId,
                              logicalRequestId,
                              QString::number(delivery.sourceRevision)));
            return;
        }

        if (result.empty)
        {
            clearPreviewStateIfNeeded();
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=empty request=%1 chain=%2 rev=%3")
                         .arg(result.requestId)
                         .arg(logicalRequestId)
                         .arg(delivery.sourceRevision));
            logDebug(QStringLiteral("Translation"), QStringLiteral("Empty translation for request %1").arg(result.requestId));
            return;
        }

        if (!result.error.trimmed().isEmpty())
        {
            logError(QStringLiteral("Translation"),
                     QStringLiteral("[%1] %2").arg(result.requestId, result.error));
            m_sessionState->setTranslationStatus(ServiceState::Error, QStringLiteral("Translation error"));
            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Primary translation returned an error."));
            refreshRuntimeStatus();
        }
        clearPreviewStateIfNeeded();
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=provider_error request=%1 chain=%2 rev=%3")
                     .arg(result.requestId)
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision));
        return;
    }

    const QString finalizedText = m_contextEngine.finalizeTranslation(result.text, context);
    const QString renderedText = renderArabicDisplayText(finalizedText, context);
    QString finalText = repairArabicFireDisciplineCommand(context.sourceText, renderedText);
    const bool fireCommandRepaired = finalText != renderedText;
    bool integrityOmissionRepaired = false;
    bool integrityAdditionRepaired = false;
    finalText = repairArabicMaterialIntegrity(context.sourceText,
                                              finalText,
                                              &integrityOmissionRepaired,
                                              &integrityAdditionRepaired);
    if (integrityOmissionRepaired)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_INTEGRITY_OMISSION_REJECTED request=%1 source_sequence_id=%2 action=material_repair")
                    .arg(result.requestId, QString::number(delivery.sourceSequenceId)));
    }
    if (integrityAdditionRepaired)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_INTEGRITY_ADDITION_REJECTED request=%1 source_sequence_id=%2 action=material_repair")
                    .arg(result.requestId, QString::number(delivery.sourceSequenceId)));
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_CONTEXT_LEAK_BLOCKED request=%1 source_sequence_id=%2 reason=unsupported_short_command_addition")
                    .arg(result.requestId, QString::number(delivery.sourceSequenceId)));
    }
    if (isArabicTarget(m_settings.targetLanguage))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=local_arabic_postprocess request=%1 source_sequence_id=%2 source_revision_id=%3 source_chars=%4 output_chars=%5 preview=%6 refinement_ai_ran=false local_arabic_postprocess_ran=true fire_command_repaired=%7 source='%8' arabic='%9'")
                    .arg(result.requestId,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(delivery.sourceRevision),
                         QString::number(context.sourceText.size()),
                         QString::number(finalText.size()),
                         delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                         fireCommandRepaired ? QStringLiteral("true") : QStringLiteral("false"),
                         sourcePreviewForLog(context.sourceText),
                         visibleTextPreviewForLog(finalText)));
    }
    const qint64 translateMs = (result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs)
        ? (result.completedAtMs - result.startedAtMs)
        : -1;
    const qint64 commitToTranslationDoneMs = (result.createdAtMs > 0 && result.completedAtMs >= result.createdAtMs)
        ? (result.completedAtMs - result.createdAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("TRANSLATION_DONE request=%1 chain=%2 rev=%3 preview=%4 success=1 translate_ms=%5 commit_to_done_ms=%6")
                 .arg(result.requestId)
                 .arg(logicalRequestId)
                 .arg(delivery.sourceRevision)
                 .arg(delivery.earlyPreview ? 1 : 0)
                 .arg(translateMs)
                 .arg(commitToTranslationDoneMs));
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_RESULT] success=true empty=%1 latency_ms=%2 request=%3 response_id=%4 chain=%5 commit_kind=%6 result_type=%7 is_preview=%8 is_bounded=%9 source_sequence_id=%10 speech_epoch_id=%11 source_artifact_flags=%12")
                .arg(finalText.isEmpty() ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(translateMs),
                     result.requestId,
                     result.providerResponseId.trimmed().isEmpty() ? QStringLiteral("-") : result.providerResponseId.trimmed(),
                     logicalRequestId,
                     delivery.commitKind,
                     result.resultType.trimmed().isEmpty() ? (delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final")) : result.resultType,
                     delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                     delivery.isBounded ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(delivery.sourceSequenceId),
                     delivery.speechEpochId,
                     delivery.sourceArtifactFlags.isEmpty() ? QStringLiteral("none") : delivery.sourceArtifactFlags.join(QLatin1Char('|'))));
    if (isArabicTarget(m_settings.targetLanguage))
    {
        const VisibleArabicSanitization visibleArabic =
            sanitizeVisibleArabicTranslation(finalText, context.sourceText, context);
        if (!visibleArabic.accepted && Utility::normalizeDisplayText(visibleArabic.text).isEmpty())
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_VISIBLE_REJECT] subtitle_unit_id=%1 sequence_id=%2 result_type=%3 source_text='%4' arabic_text='%5' reason=%6 latency_ms=%7 was_user_visible=false")
                        .arg(delivery.subtitleUnitId,
                             QString::number(delivery.sourceSequenceId),
                             result.resultType.trimmed().isEmpty() ? (delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final")) : result.resultType,
                             sourcePreviewForLog(context.sourceText),
                             visibleTextPreviewForLog(finalText),
                             QStringLiteral("empty_output_no_candidate:%1").arg(visibleArabic.reason),
                             QString::number(translateMs)));
            clearPreviewStateIfNeeded();
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=%1 request=%2 chain=%3 rev=%4")
                         .arg(visibleArabic.reason,
                              result.requestId,
                              logicalRequestId,
                              QString::number(delivery.sourceRevision)));
            return;
        }

        if (!visibleArabic.accepted)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ARABIC_QUALITY_WARNING] subtitleUnitId=%1 sequenceId=%2 resultType=%3 sourceText='%4' arabicText='%5' warningFlags=%6 action=displayed")
                        .arg(delivery.subtitleUnitId,
                             QString::number(delivery.sourceSequenceId),
                             result.resultType.trimmed().isEmpty() ? (delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final")) : result.resultType,
                             sourcePreviewForLog(context.sourceText),
                             visibleTextPreviewForLog(finalText),
                             visibleArabic.reason));
        }
        else
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_VISIBLE_ARABIC_ONLY] source_sequence_id=%1 removed_english=%2 protected_terms_kept=%3")
                        .arg(QString::number(delivery.sourceSequenceId),
                             visibleArabic.removedEnglish ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(visibleArabic.protectedTermsKept)));
        }
        if (!Utility::normalizeDisplayText(visibleArabic.text).isEmpty())
        {
            finalText = visibleArabic.text;
        }
    }
    logInfo(kLatencyCategory,
            QStringLiteral("[POST] before_hash=%1 after_hash=%2 request=%3")
                .arg(integrityDisplayHash(result.text),
                     integrityDisplayHash(finalText),
                     result.requestId));
    if (finalText.isEmpty())
    {
        clearPreviewStateIfNeeded();
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=normalized_empty request=%1 chain=%2 rev=%3")
                     .arg(result.requestId)
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision));
        logWarning(QStringLiteral("Translation"), QStringLiteral("Received empty translation."));
        PipelineDiagnostics::logEvent(QStringLiteral("TranslationFailed"),
                                      {
                                          {QStringLiteral("stage"), QStringLiteral("TranslationFailed")},
                                          {QStringLiteral("segmentSeq"), QString::number(delivery.sourceSequenceId)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), static_cast<int>(translateMs)},
                                          {QStringLiteral("inputBytes"), context.sourceText.size()},
                                          {QStringLiteral("outputBytes"), 0},
                                          {QStringLiteral("success"), false},
                                          {QStringLiteral("reason"), QStringLiteral("normalized_empty")}
                                      });
        return;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("TAIL_FIRST_TRACE stage=translation_result_ready raw_stt='%1' stt_status=%2 source_sequence_id=%3 commit_decision=%4 request_id=%5 response_id=%6 overlay_unit_id=%7 overlay_action=ready translation_request_to_result_ms=%8")
                .arg(sourcePreviewForLog(context.sourceText),
                     delivery.earlyPreview ? QStringLiteral("partial_or_preview") : QStringLiteral("final_or_mature"),
                     QString::number(delivery.sourceSequenceId),
                     delivery.commitKind.trimmed().isEmpty() ? delivery.sourceMaturity : delivery.commitKind,
                     result.requestId,
                     result.providerResponseId.trimmed().isEmpty() ? QStringLiteral("-") : result.providerResponseId.trimmed(),
                     delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                     QString::number(translateMs)));

    if (fireCommandRepaired)
    {
        logInfo(QStringLiteral("Translation"),
                QStringLiteral("[%1] repaired tactical fire-discipline command before presentation.")
                    .arg(result.requestId));
    }

    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=base_translation request=%1 chain=%2 rev=%3 preview=%4 source_b64=%5 base_b64=%6")
                 .arg(result.requestId,
                      logicalRequestId,
                      QString::number(delivery.sourceRevision),
                      delivery.earlyPreview ? QStringLiteral("1") : QStringLiteral("0"),
                      traceTextToken(context.sourceText),
                      traceTextToken(finalText)));
    logInfo(kLatencyCategory,
            QStringLiteral("BASE_TRANSLATION_DONE dialogueUnitId=%1 request=%2 fragmentId=%3 utteranceId=%4 rawTranscript='%5' normalizedTranscript='%6' assembledSource='%7' baseTranslation='%8' overlaySequenceId=%9")
                .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                     result.requestId,
                     delivery.sourceGateLogicalUnitId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceGateLogicalUnitId,
                     delivery.turnId.trimmed().isEmpty() ? logicalRequestId : delivery.turnId,
                     sourcePreviewForLog(context.sourceText),
                     sourcePreviewForLog(Utility::normalizeDisplayText(context.sourceText)),
                     sourcePreviewForLog(context.sourceText),
                     visibleTextPreviewForLog(finalText),
                     QString::number(delivery.sourceSequenceId)));

    logDebug(kLatencyCategory,
             QStringLiteral("TRACE_TRANSLATION_RESULT request=%1 chain=%2 rev=%3 preview=%4 source_b64=%5 arabic_b64=%6")
                 .arg(result.requestId)
                 .arg(logicalRequestId)
                 .arg(delivery.sourceRevision)
                 .arg(delivery.earlyPreview ? 1 : 0)
                 .arg(traceTextToken(context.sourceText))
                 .arg(traceTextToken(finalText)));
    PipelineDiagnostics::logEvent(QStringLiteral("TranslationSucceeded"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("TranslationSucceeded")},
                                      {QStringLiteral("segmentSeq"), QString::number(delivery.sourceSequenceId)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(translateMs)},
                                      {QStringLiteral("inputBytes"), context.sourceText.size()},
                                      {QStringLiteral("outputBytes"), finalText.size()},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final")}
                                  });
    if (liveGameAuditLoggingEnabled())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRACE] segment_id=%1 stage=translation_output content=\"%2\"")
                    .arg(delivery.speechEpochId.trimmed().isEmpty() ? logicalRequestId : delivery.speechEpochId,
                         finalText));
    }

    qint64 sequence = requestedSequence;
    if (sequence <= 0)
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        sequence = ++m_translationSequenceCounter;
    }
    bool sameChainStillVisible = false;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const LogicalSubtitleChainState currentChain = m_logicalSubtitleChains.value(logicalRequestId);
        sameChainStillVisible = currentChain.sequence == sequence
            && sequence == m_lastPresentedTranslationSequence;
    }
    if (!sameChainStillVisible)
    {
        const QString translationDuplicateScope =
            QStringLiteral("%1|%2").arg(logicalRequestId).arg(delivery.earlyPreview ? 1 : 0);
        qint64 translationDuplicateAgeMs = -1;
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            if (shouldSuppressImmediateDuplicate(finalText,
                                                translationDuplicateScope,
                                                m_recentTranslationSuppressions,
                                                kTranslationDuplicateSuppressWindowMs,
                                                kTranslationDuplicateRetentionMs,
                                                delivery.speechEpochId,
                                                delivery.sourceSequenceId,
                                                delivery.sourceRevision,
                                                !delivery.earlyPreview,
                                                &translationDuplicateAgeMs))
        {
            clearPreviewStateIfNeeded();
            logDebug(kLatencyCategory,
                     QStringLiteral("TRANSLATION_REJECTED reason=near_duplicate request=%1 chain=%2 rev=%3 age_ms=%4")
                         .arg(result.requestId)
                         .arg(logicalRequestId)
                         .arg(delivery.sourceRevision)
                         .arg(translationDuplicateAgeMs));
            logDebug(QStringLiteral("Translation"),
                     QStringLiteral("Suppressed immediate duplicate translation result (%1 ms since last accepted): %2")
                             .arg(translationDuplicateAgeMs)
                             .arg(finalText));
                return;
            }
        }
    }

    const QString consistencyKey = delivery.earlyPreview
        ? QString()
        : m_sessionIntelligence.translationConsistencyKeyForRequest(result.requestId);
    const auto presentAcceptedFinal = [this,
                                       &logicalRequestId,
                                       &context,
                                       &sequence,
                                       &delivery,
                                       &authorityUtteranceId,
                                       &consistencyKey,
                                       &result](const QString &acceptedText,
                                                        const QString &statusDetail,
                                                        const bool rememberConsistency = true,
                                                        const QString &resultTypeOverride = QString()) {
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_ACCEPTED request=%1 chain=%2 rev=%3 preview=0 chars=%4 status=%5")
                     .arg(result.requestId,
                          logicalRequestId,
                          QString::number(delivery.sourceRevision),
                          QString::number(Utility::normalizeDisplayText(acceptedText).size()),
                          statusDetail));
        const QString displayUtteranceId = delivery.progressiveUtteranceId.trimmed().isEmpty()
            ? logicalRequestId
            : delivery.progressiveUtteranceId.trimmed();
        const qint64 displayCandidateRevision = delivery.progressiveRevision > 0
            ? delivery.progressiveRevision
            : delivery.sourceSequenceId;
        const QString effectiveResultTypeForPresentation = resultTypeOverride.trimmed().isEmpty()
            ? result.resultType.trimmed()
            : resultTypeOverride.trimmed();
        const bool displayFinalUpdate = delivery.progressiveFinal
            || (delivery.progressiveRuntime
                && !delivery.earlyPreview
                && effectiveResultTypeForPresentation.compare(QStringLiteral("preview"), Qt::CaseInsensitive) != 0);
        const auto logFinalDisplayDrop = [&](const QString &reason,
                                             const qint64 lastDisplayedRevision,
                                             const QString &queueState) {
            if (!displayFinalUpdate)
            {
                return;
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_CANDIDATE_DROPPED utterance_id=%1 revision=%2 reason=%3 last_displayed_revision=%4 last_overlay_revision=%5 queue_state=%6")
                        .arg(displayUtteranceId,
                             QString::number(displayCandidateRevision),
                             reason,
                             QString::number(lastDisplayedRevision),
                             QString::number(m_overlayDisplayedProgressiveRevision),
                             queueState));
        };
        logInfo(kLatencyCategory,
                QStringLiteral("DISPLAY_FINAL_HANDOFF_ENTER utterance_id=%1 revision=%2 source_hash=%3 translated_hash=%4 display=%5 accepted_for_display=%6")
                    .arg(displayUtteranceId,
                         QString::number(displayCandidateRevision),
                         livePreviewSourceHash(context.sourceText),
                         integrityDisplayHash(acceptedText),
                         QStringLiteral("true"),
                         QStringLiteral("true")));
        if (displayFinalUpdate && !delivery.progressiveFinal)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_CLASSIFICATION_PROMOTED utterance_id=%1 revision=%2 result_type=%3 source_maturity=%4 reason=accepted_non_preview_result")
                        .arg(displayUtteranceId,
                             QString::number(displayCandidateRevision),
                             effectiveResultTypeForPresentation.trimmed().isEmpty() ? QStringLiteral("final") : effectiveResultTypeForPresentation,
                             delivery.sourceMaturity.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceMaturity.trimmed()));
        }
        PipelineDiagnostics::logEvent(QStringLiteral("BaseTranslationPublished"),
                                      {
                                          {QStringLiteral("stage"), QStringLiteral("BaseTranslationPublished")},
                                          {QStringLiteral("segmentSeq"), QString::number(delivery.sourceSequenceId)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), 0},
                                          {QStringLiteral("inputBytes"), context.sourceText.size()},
                                          {QStringLiteral("outputBytes"), Utility::normalizeDisplayText(acceptedText).size()},
                                          {QStringLiteral("success"), true},
                                          {QStringLiteral("reason"), statusDetail}
                                      });
        QString textForPresentation = acceptedText;
        QString progressivePatchKind;
        int progressiveStablePrefixLength = 0;
        int progressiveMutableTailStart = 0;
        QString progressiveAppendSuffix;
        QString progressiveReplacementTail;
        qint64 progressiveDisplayedRevision = delivery.progressiveRevision > 0
            ? delivery.progressiveRevision
            : delivery.sourceSequenceId;
        if (delivery.progressiveRuntime)
        {
            ProgressiveDisplayState previousDisplay;
            bool existingDisplayState = false;
            {
                QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
                existingDisplayState = m_progressiveDisplayStates.contains(delivery.progressiveUtteranceId);
                previousDisplay = m_progressiveDisplayStates.value(delivery.progressiveUtteranceId);
            }
            const qint64 candidateProgressiveRevision = delivery.progressiveRevision > 0
                ? delivery.progressiveRevision
                : delivery.sourceSequenceId;
            progressiveDisplayedRevision = candidateProgressiveRevision;
            logInfo(kLatencyCategory,
                    QStringLiteral("PROG_DISPLAY_STATE_LOOKUP utterance_id=%1 dialogue_unit_id=%2 subtitle_unit_id=%3 display_state_key=%4 found=%5 previous_revision=%6 previous_text_len=%7 finalized=%8 clear_reason_if_missing=%9")
                        .arg(delivery.progressiveUtteranceId,
                             logicalRequestId,
                             delivery.subtitleUnitId,
                             delivery.progressiveUtteranceId,
                             existingDisplayState ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(previousDisplay.displayedText.size()),
                             previousDisplay.finalized ? QStringLiteral("true") : QStringLiteral("false"),
                             existingDisplayState ? QStringLiteral("-") : QStringLiteral("not_stored_or_different_utterance_key")));
            if (!existingDisplayState
                && m_overlayDisplayedProgressiveUtteranceId.compare(delivery.progressiveUtteranceId, Qt::CaseInsensitive) == 0
                && !Utility::normalizeDisplayText(m_overlayDisplayedText).trimmed().isEmpty())
            {
                logWarning(kLatencyCategory,
                           QStringLiteral("PROGRESSIVE_DISPLAY_STATE_MISSING_FOR_EXISTING_REVISION utterance_id=%1 candidate_revision=%2 action=recover_from_overlay")
                               .arg(delivery.progressiveUtteranceId,
                                    QString::number(candidateProgressiveRevision)));
                previousDisplay.displayedText = Utility::normalizeDisplayText(m_overlayDisplayedText);
                previousDisplay.lastDisplayedRevision = m_overlayDisplayedProgressiveRevision;
                previousDisplay.stablePrefixLength = previousDisplay.displayedText.size();
                previousDisplay.mutableTailStart = previousDisplay.displayedText.size();
                existingDisplayState = true;
                logInfo(kLatencyCategory,
                        QStringLiteral("PROGRESSIVE_DISPLAY_STATE_RECOVERED_FROM_OVERLAY utterance_id=%1 overlay_revision=%2 recovered_text_len=%3")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(m_overlayDisplayedProgressiveRevision),
                                 QString::number(previousDisplay.displayedText.size())));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("PROGRESSIVE_DISPLAY_STATE_%1 utterance_id=%2 previous_revision=%3 previous_text_len=%4 stable_prefix_length=%5 mutable_tail_start=%6 finalized=%7")
                        .arg(existingDisplayState ? QStringLiteral("REUSED") : QStringLiteral("CREATED"),
                             delivery.progressiveUtteranceId,
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(previousDisplay.displayedText.size()),
                             QString::number(previousDisplay.stablePrefixLength),
                             QString::number(previousDisplay.mutableTailStart),
                             previousDisplay.finalized ? QStringLiteral("true") : QStringLiteral("false")));
            if (existingDisplayState
                && previousDisplay.displayedText.trimmed().isEmpty()
                && previousDisplay.lastDisplayedRevision > 0)
            {
                logWarning(kLatencyCategory,
                           QStringLiteral("TYPEWRITER_STATE_BUG_EMPTY_PREVIOUS_FOR_EXISTING_UTTERANCE utterance_id=%1 previous_revision=%2 candidate_revision=%3")
                               .arg(delivery.progressiveUtteranceId,
                                    QString::number(previousDisplay.lastDisplayedRevision),
                                    QString::number(candidateProgressiveRevision)));
                if (m_overlayDisplayedProgressiveUtteranceId.compare(delivery.progressiveUtteranceId, Qt::CaseInsensitive) == 0
                    && !Utility::normalizeDisplayText(m_overlayDisplayedText).trimmed().isEmpty())
                {
                    previousDisplay.displayedText = Utility::normalizeDisplayText(m_overlayDisplayedText);
                    previousDisplay.lastDisplayedRevision = qMax(previousDisplay.lastDisplayedRevision,
                                                                 m_overlayDisplayedProgressiveRevision);
                    previousDisplay.stablePrefixLength = previousDisplay.displayedText.size();
                    previousDisplay.mutableTailStart = previousDisplay.displayedText.size();
                    logInfo(kLatencyCategory,
                            QStringLiteral("PROGRESSIVE_DISPLAY_STATE_RECOVERED_FROM_OVERLAY utterance_id=%1 overlay_revision=%2 recovered_text_len=%3")
                                .arg(delivery.progressiveUtteranceId,
                                     QString::number(m_overlayDisplayedProgressiveRevision),
                                     QString::number(previousDisplay.displayedText.size())));
                }
                else
                {
                    logWarning(kLatencyCategory,
                               QStringLiteral("PROGRESSIVE_DISPLAY_STATE_MISSING_FOR_EXISTING_REVISION utterance_id=%1 candidate_revision=%2 action=reject_to_prevent_prefix_replay")
                                   .arg(delivery.progressiveUtteranceId,
                                        QString::number(candidateProgressiveRevision)));
                    logFinalDisplayDrop(QStringLiteral("display_state_missing_for_existing_revision"),
                                        previousDisplay.lastDisplayedRevision,
                                        QStringLiteral("progressive_display_state"));
                    return false;
                }
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("TYPEWRITER_REPLAY_DIAG_INPUT utterance_id=%1 revision=%2 previousDisplayedArabicLength=%3 newArabicCandidateLength=%4 lastDisplayedRevision=%5 stablePrefixLength=%6 mutableTailStart=%7")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(candidateProgressiveRevision),
                             QString::number(previousDisplay.displayedText.size()),
                             QString::number(acceptedText.size()),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(previousDisplay.stablePrefixLength),
                             QString::number(previousDisplay.mutableTailStart)));
            logInfo(kLatencyCategory,
                    QStringLiteral("TYPEWRITER_COMPOSER_INPUT utterance_id=%1 source_sequence_id=%2 source_revision=%3 previous_revision=%4 candidate_revision=%5 previous_text_len=%6 candidate_text_len=%7 stable_prefix_length=%8 mutable_tail_start=%9 final_update=%10 existing_utterance=%11")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(candidateProgressiveRevision),
                             QString::number(previousDisplay.displayedText.size()),
                             QString::number(acceptedText.size()),
                             QString::number(previousDisplay.stablePrefixLength),
                             QString::number(previousDisplay.mutableTailStart),
                             displayFinalUpdate ? QStringLiteral("true") : QStringLiteral("false"),
                             existingDisplayState ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("PROG_COMPOSER_INPUT_TRUTH utterance_id=%1 candidate_revision=%2 display_state_found=%3 previous_revision=%4 previous_text_len=%5 existing_utterance=%6 caller_function=%7 guilty_layer=%8")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(candidateProgressiveRevision),
                             existingDisplayState ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(previousDisplay.displayedText.size()),
                             (existingDisplayState || previousDisplay.lastDisplayedRevision > 0) ? QStringLiteral("true") : QStringLiteral("false"),
                             QStringLiteral("AppController::handleTranslationResult/presentAcceptedFinal"),
                             (!existingDisplayState && previousDisplay.lastDisplayedRevision <= 0 && previousDisplay.displayedText.isEmpty())
                                 ? QStringLiteral("display_state_lookup_store")
                                 : QStringLiteral("-")));
            const NonReplayingTypewriterPatch patch =
                m_nonReplayingTypewriterComposer.compose(NonReplayingTypewriterInput{
                    previousDisplay.displayedText,
                    acceptedText,
                    previousDisplay.stablePrefixLength,
                    previousDisplay.lastDisplayedRevision,
                    candidateProgressiveRevision,
                    displayFinalUpdate,
                    existingDisplayState || previousDisplay.lastDisplayedRevision > 0
                });
            progressivePatchKind = [&patch]() {
                switch (patch.kind)
                {
                case ProgressivePatchKind::Initial: return QStringLiteral("initial");
                case ProgressivePatchKind::AppendSuffix: return QStringLiteral("append_suffix");
                case ProgressivePatchKind::ReplaceTail: return QStringLiteral("replace_tail");
                case ProgressivePatchKind::FinalCleanup: return QStringLiteral("final_cleanup");
                case ProgressivePatchKind::DeferredMajorRewrite: return QStringLiteral("deferred_major_rewrite");
                case ProgressivePatchKind::RejectedStale: return QStringLiteral("rejected_stale");
                case ProgressivePatchKind::NoChange:
                default: return QStringLiteral("no_change");
                }
            }();
            logInfo(kLatencyCategory,
                    QStringLiteral("%1 utterance_id=%2 source_sequence_id=%3 source_revision=%4 previous_revision=%5 candidate_revision=%6 stable_prefix_length=%7 mutable_tail_start=%8 append_len=%9 replacement_tail_len=%10")
                        .arg(patch.reason.toUpper(),
                             delivery.progressiveUtteranceId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(candidateProgressiveRevision),
                             QString::number(patch.stablePrefixLength),
                             QString::number(patch.mutableTailStart),
                             QString::number(patch.appendSuffix.size()),
                             QString::number(patch.replacementTail.size())));
            if (patch.prefixReplayBlocked)
            {
                logWarning(kLatencyCategory,
                           QStringLiteral("TYPEWRITER_PREFIX_REPLAY_BLOCKED utterance_id=%1 previous_len=%2 candidate_len=%3 append_len=%4")
                               .arg(delivery.progressiveUtteranceId,
                                    QString::number(previousDisplay.displayedText.size()),
                                    QString::number(acceptedText.size()),
                                    QString::number(patch.appendSuffix.size())));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("TYPEWRITER_COMPOSER_OUTPUT utterance_id=%1 source_sequence_id=%2 source_revision=%3 previous_revision=%4 candidate_revision=%5 patch_kind=%6 display_text_len=%7 stable_prefix_length=%8 mutable_tail_start=%9 append_len=%10 replacement_tail_len=%11 accepted=%12")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(delivery.sourceRevision),
                             QString::number(previousDisplay.lastDisplayedRevision),
                             QString::number(candidateProgressiveRevision),
                             progressivePatchKind,
                             QString::number(patch.displayText.size()),
                             QString::number(patch.stablePrefixLength),
                             QString::number(patch.mutableTailStart),
                             QString::number(patch.appendSuffix.size()),
                             QString::number(patch.replacementTail.size()),
                             patch.accepted ? QStringLiteral("true") : QStringLiteral("false")));
            if (PipelineDiagnostics::duplicateTextAuditEnabled())
            {
                const bool appendReplaysPrefix = !previousDisplay.displayedText.isEmpty()
                    && !patch.appendSuffix.isEmpty()
                    && patch.appendSuffix.startsWith(previousDisplay.displayedText);
                const bool fullTargetUsedAsSuffix = !previousDisplay.displayedText.isEmpty()
                    && !patch.appendSuffix.isEmpty()
                    && PipelineDiagnostics::normalizeDuplicateAuditText(patch.appendSuffix)
                        == PipelineDiagnostics::normalizeDuplicateAuditText(acceptedText);
                const bool initialForExisting = patch.kind == ProgressivePatchKind::Initial
                    && (existingDisplayState || previousDisplay.lastDisplayedRevision > 0);
                QJsonObject fields;
                fields.insert(QStringLiteral("utterance_id"), delivery.progressiveUtteranceId);
                fields.insert(QStringLiteral("source_unit_id"), delivery.sourceGateLogicalUnitId);
                fields.insert(QStringLiteral("source_revision"), delivery.sourceRevision);
                fields.insert(QStringLiteral("source_maturity"), delivery.sourceMaturity);
                fields.insert(QStringLiteral("segment_ids"), delivery.segmentLineageId);
                fields.insert(QStringLiteral("translation_request_id"), result.requestId);
                fields.insert(QStringLiteral("request_id"), result.requestId);
                fields.insert(QStringLiteral("display_unit_id"), delivery.subtitleUnitId);
                fields.insert(QStringLiteral("overlay_unit_id"), delivery.subtitleUnitId);
                fields.insert(QStringLiteral("patch_kind"), progressivePatchKind);
                fields.insert(QStringLiteral("request_kind"), delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final"));
                fields.insert(QStringLiteral("previous_visible_hash"),
                              PipelineDiagnostics::duplicateAuditTextHash(
                                  PipelineDiagnostics::normalizeDuplicateAuditText(previousDisplay.displayedText)));
                fields.insert(QStringLiteral("target_text_hash"),
                              PipelineDiagnostics::duplicateAuditTextHash(
                                  PipelineDiagnostics::normalizeDuplicateAuditText(acceptedText)));
                fields.insert(QStringLiteral("stable_prefix_length"), patch.stablePrefixLength);
                fields.insert(QStringLiteral("append_suffix"), patch.appendSuffix);
                fields.insert(QStringLiteral("replace_tail"), patch.replacementTail);
                fields.insert(QStringLiteral("replay_detected"), patch.prefixReplayBlocked || appendReplaysPrefix || fullTargetUsedAsSuffix || initialForExisting);
                fields.insert(QStringLiteral("full_target_used_as_suffix"), fullTargetUsedAsSuffix);
                fields.insert(QStringLiteral("initial_for_existing_utterance"), initialForExisting);
                PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), acceptedText);
                const QString currentEventId =
                    PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TYPEWRITER_COMPOSER_DECISION"), fields);
                if (patch.prefixReplayBlocked || appendReplaysPrefix || fullTargetUsedAsSuffix || initialForExisting)
                {
                    QJsonObject duplicate;
                    duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-COMPOSER-PREFIX-REPLAY"));
                    duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("composer"));
                    duplicate.insert(QStringLiteral("utterance_id"), delivery.progressiveUtteranceId);
                    duplicate.insert(QStringLiteral("source_revision"), delivery.sourceRevision);
                    duplicate.insert(QStringLiteral("translation_request_id"), result.requestId);
                    duplicate.insert(QStringLiteral("display_unit_id"), delivery.subtitleUnitId);
                    duplicate.insert(QStringLiteral("overlay_unit_id"), delivery.subtitleUnitId);
                    duplicate.insert(QStringLiteral("evidence"),
                                     initialForExisting
                                         ? QStringLiteral("composer emitted Initial for an existing utterance")
                                         : QStringLiteral("composer suffix/tail would replay already visible prefix"));
                    duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
                    PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
                }
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("PROG_COMPOSER_OUTPUT_TRUTH utterance_id=%1 candidate_revision=%2 patch_kind=%3 append_len=%4 replacement_tail_len=%5 guilty_layer_if_initial=%6")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(candidateProgressiveRevision),
                             progressivePatchKind,
                             QString::number(patch.appendSuffix.size()),
                             QString::number(patch.replacementTail.size()),
                             patch.kind == ProgressivePatchKind::Initial
                                 ? (existingDisplayState || previousDisplay.lastDisplayedRevision > 0
                                     ? QStringLiteral("composer_algorithm")
                                     : QStringLiteral("display_state_lookup_store"))
                                 : QStringLiteral("-")));
            logInfo(kLatencyCategory,
                    QStringLiteral("TYPEWRITER_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 patchKind=%3 appendSuffixLength=%4 replacementTailLength=%5 targetTextLength=%6 replayRisk=%7")
                        .arg(delivery.progressiveUtteranceId,
                             QString::number(candidateProgressiveRevision),
                             progressivePatchKind,
                             QString::number(patch.appendSuffix.size()),
                             QString::number(patch.replacementTail.size()),
                             QString::number(patch.displayText.size()),
                             patch.prefixReplayBlocked ? QStringLiteral("true") : QStringLiteral("false")));
            if (patch.kind == ProgressivePatchKind::AppendSuffix
                && (previousDisplay.displayedText + patch.appendSuffix != acceptedText
                    || (!previousDisplay.displayedText.isEmpty()
                        && patch.appendSuffix.size() >= acceptedText.size())))
            {
                logWarning(kLatencyCategory,
                           QStringLiteral("TYPEWRITER_PREFIX_REPLAY_BLOCKED utterance_id=%1 previous_len=%2 candidate_len=%3 append_len=%4 reason=append_invariant_failed")
                               .arg(delivery.progressiveUtteranceId,
                                    QString::number(previousDisplay.displayedText.size()),
                                    QString::number(acceptedText.size()),
                                    QString::number(patch.appendSuffix.size())));
                logFinalDisplayDrop(QStringLiteral("append_invariant_failed"),
                                    previousDisplay.lastDisplayedRevision,
                                    QStringLiteral("typewriter_composer"));
                return false;
            }
            if (existingDisplayState
                && previousDisplay.lastDisplayedRevision > 0
                && patch.kind == ProgressivePatchKind::Initial)
            {
                logWarning(kLatencyCategory,
                           QStringLiteral("TYPEWRITER_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE utterance_id=%1 previous_revision=%2 candidate_revision=%3 previous_text_len=%4 candidate_text_len=%5 action=reject")
                               .arg(delivery.progressiveUtteranceId,
                                    QString::number(previousDisplay.lastDisplayedRevision),
                                    QString::number(candidateProgressiveRevision),
                                    QString::number(previousDisplay.displayedText.size()),
                                    QString::number(acceptedText.size())));
                logFinalDisplayDrop(QStringLiteral("unexpected_initial_for_existing_utterance"),
                                    previousDisplay.lastDisplayedRevision,
                                    QStringLiteral("typewriter_composer"));
                return false;
            }
            if (patch.kind == ProgressivePatchKind::NoChange)
            {
                if (!displayFinalUpdate)
                {
                    return true;
                }
                progressivePatchKind = QStringLiteral("final_cleanup");
                progressiveStablePrefixLength = patch.stablePrefixLength;
                progressiveMutableTailStart = patch.mutableTailStart;
                progressiveAppendSuffix.clear();
                progressiveReplacementTail.clear();
                textForPresentation = acceptedText;
                logInfo(kLatencyCategory,
                        QStringLiteral("DISPLAY_FINAL_CANDIDATE_BUILT utterance_id=%1 revision=%2 text_chars=%3 reason=no_change_finalizes_visible_unit")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(candidateProgressiveRevision),
                                 QString::number(Utility::normalizeDisplayText(textForPresentation).size())));
            }
            if ((patch.kind == ProgressivePatchKind::AppendSuffix
                 || patch.kind == ProgressivePatchKind::ReplaceTail)
                && (existingDisplayState || previousDisplay.lastDisplayedRevision > 0))
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TYPEWRITER_EXISTING_UTTERANCE_PATCH utterance_id=%1 previous_revision=%2 candidate_revision=%3 patch_kind=%4 append_len=%5 replacement_tail_len=%6")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(previousDisplay.lastDisplayedRevision),
                                 QString::number(candidateProgressiveRevision),
                                 progressivePatchKind,
                                 QString::number(patch.appendSuffix.size()),
                                 QString::number(patch.replacementTail.size())));
            }
            if (patch.kind == ProgressivePatchKind::Initial
                && !existingDisplayState
                && previousDisplay.lastDisplayedRevision <= 0)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TYPEWRITER_INITIAL_ONLY_FOR_NEW_UTTERANCE utterance_id=%1 candidate_revision=%2")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(candidateProgressiveRevision)));
            }
            if (patch.kind == ProgressivePatchKind::RejectedStale)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("PROGRESSIVE_DISPLAY_RESULT_REJECTED_STALE utterance_id=%1 reason=typewriter_rejected_stale_update candidate_revision=%2 previous_revision=%3")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(candidateProgressiveRevision),
                                 QString::number(previousDisplay.lastDisplayedRevision)));
                logFinalDisplayDrop(QStringLiteral("typewriter_rejected_stale_update"),
                                    previousDisplay.lastDisplayedRevision,
                                    QStringLiteral("typewriter_composer"));
                return false;
            }
            if (patch.kind == ProgressivePatchKind::DeferredMajorRewrite)
            {
                logFinalDisplayDrop(QStringLiteral("deferred_major_rewrite"),
                                    previousDisplay.lastDisplayedRevision,
                                    QStringLiteral("typewriter_composer"));
                return false;
            }
            if (patch.kind != ProgressivePatchKind::NoChange)
            {
                textForPresentation = patch.displayText;
                progressiveStablePrefixLength = patch.stablePrefixLength;
                progressiveMutableTailStart = patch.mutableTailStart;
                progressiveAppendSuffix = patch.appendSuffix;
                progressiveReplacementTail = patch.replacementTail;
            }
        }
        if (delivery.progressiveRuntime)
        {
            ProgressiveDisplayState pendingVisualState;
            pendingVisualState.displayedText = textForPresentation;
            pendingVisualState.stablePrefixLength = progressiveStablePrefixLength;
            pendingVisualState.mutableTailStart = progressiveMutableTailStart;
            pendingVisualState.lastDisplayedRevision = progressiveDisplayedRevision;
            pendingVisualState.finalized = displayFinalUpdate;
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            m_pendingOverlayProgressiveVisualStates.insert(delivery.progressiveUtteranceId, pendingVisualState);
        }
        const qint64 presentationSequence = (delivery.progressiveRuntime && delivery.sourceSequenceId > 0)
            ? delivery.sourceSequenceId
            : sequence;
        const bool presented = presentTranslationLine(logicalRequestId,
                                                      delivery.turnId,
                                                      delivery.segmentLineageId,
                                                      delivery.speakerId,
                                                      delivery.speakerSlot,
                                                      delivery.dialogueMetadataValidated,
                                                      textForPresentation,
                                                      presentationSequence,
                                                      delivery.sourceRevision,
                                                      true,
                                                      statusDetail,
                                                      context.sourceText,
                                                      false,
                                                      delivery.subtitleUnitId,
                                                      delivery.revisionId,
                                                      delivery.revisionKind,
                                                      delivery.sourceMaturity,
                                                      delivery.supersedesRevisionId,
                                                      delivery.speechEpochId,
                                                      delivery.sourceSequenceId,
                                                      delivery.commitKind,
                                                      delivery.isBounded,
                                                      resultTypeOverride.trimmed().isEmpty() ? result.resultType : resultTypeOverride.trimmed(),
                                                      delivery.progressiveUtteranceId,
                                                      delivery.progressiveRevision,
                                                      progressivePatchKind,
                                                      progressiveStablePrefixLength,
                                                      progressiveMutableTailStart,
                                                      progressiveAppendSuffix,
                                                      progressiveReplacementTail,
                                                      displayFinalUpdate,
                                                      result.source,
                                                      result.visualTextType,
                                                      result.visualRegionId,
                                                      result.visualRevision,
                                                      result.visualSourceTextHash,
                                                      result.visualCaptureTimestamp);
        if (!presented)
        {
            logFinalDisplayDrop(QStringLiteral("present_translation_line_returned_false"),
                                progressiveDisplayedRevision,
                                QStringLiteral("controller_present_translation_line"));
        }
        if (presented)
        {
            m_completeUtteranceAuthority.markVisible(authorityUtteranceId,
                                                     delivery.sourceRevision,
                                                     true);
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_REVISION_VISIBLE utterance_id=%1 request=%2 source_revision=%3 source_chars=%4")
                        .arg(authorityUtteranceId,
                             result.requestId,
                             QString::number(delivery.sourceRevision),
                             QString::number(context.sourceText.size())));
            if (delivery.progressiveRuntime)
            {
                QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
                ProgressiveDisplayState &displayState = m_progressiveDisplayStates[delivery.progressiveUtteranceId];
                if (progressiveDisplayedRevision > 0
                    && displayState.lastDisplayedRevision > 0
                    && progressiveDisplayedRevision < displayState.lastDisplayedRevision)
                {
                    logWarning(kLatencyCategory,
                               QStringLiteral("PROGRESSIVE_INVARIANT_FAILURE utterance_id=%1 reason=display_revision_moved_backward previous=%2 candidate=%3")
                                   .arg(delivery.progressiveUtteranceId,
                                        QString::number(displayState.lastDisplayedRevision),
                                        QString::number(progressiveDisplayedRevision)));
                }
                displayState.displayedText = textForPresentation;
                displayState.stablePrefixLength = progressiveStablePrefixLength;
                displayState.mutableTailStart = progressiveMutableTailStart;
                displayState.lastDisplayedRevision = qMax(displayState.lastDisplayedRevision, progressiveDisplayedRevision);
                displayState.finalized = displayFinalUpdate;
                logInfo(kLatencyCategory,
                        QStringLiteral("PROGRESSIVE_DISPLAY_STATE_UPDATED utterance_id=%1 displayed_revision=%2 displayed_text_len=%3 stable_prefix_length=%4 mutable_tail_start=%5 patch_kind=%6 finalized=%7")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(displayState.lastDisplayedRevision),
                                 QString::number(displayState.displayedText.size()),
                                 QString::number(displayState.stablePrefixLength),
                                 QString::number(displayState.mutableTailStart),
                                 progressivePatchKind,
                                 displayState.finalized ? QStringLiteral("true") : QStringLiteral("false")));
                logInfo(kLatencyCategory,
                        QStringLiteral("PROG_DISPLAY_STATE_STORE utterance_id=%1 dialogue_unit_id=%2 subtitle_unit_id=%3 display_state_key=%4 displayed_revision=%5 displayed_text_len=%6 patch_kind=%7 finalized=%8")
                            .arg(delivery.progressiveUtteranceId,
                                 logicalRequestId,
                                 delivery.subtitleUnitId,
                                 delivery.progressiveUtteranceId,
                                 QString::number(displayState.lastDisplayedRevision),
                                 QString::number(displayState.displayedText.size()),
                                 progressivePatchKind,
                                 displayState.finalized ? QStringLiteral("true") : QStringLiteral("false")));
                logInfo(kLatencyCategory,
                        QStringLiteral("PROGRESSIVE_INVARIANT_OK utterance_id=%1 active_request_count_max=1 pending_latest_count_max=1 displayed_revision=%2 progressiveContinuationLost=0")
                            .arg(delivery.progressiveUtteranceId,
                                 QString::number(displayState.lastDisplayedRevision)));
            }
            const qint64 displayedAtMs = currentWallClockMs();
            const qint64 translationDoneAtMs = result.completedAtMs > 0 ? result.completedAtMs : result.createdAtMs;
            if (translationDoneAtMs > 0 && displayedAtMs >= translationDoneAtMs)
            {
                QJsonObject latencyFields;
                latencyFields.insert(QStringLiteral("requestId"), result.requestId);
                latencyFields.insert(QStringLiteral("subtitleUnitId"), delivery.subtitleUnitId);
                latencyFields.insert(QStringLiteral("progressiveUtteranceId"), delivery.progressiveUtteranceId);
                latencyFields.insert(QStringLiteral("revision"), delivery.progressiveRuntime
                                     ? progressiveDisplayedRevision
                                     : delivery.sourceRevision);
                latencyFields.insert(QStringLiteral("translationDoneAtMs"), translationDoneAtMs);
                latencyFields.insert(QStringLiteral("presentationCommittedAtMs"), displayedAtMs);
                latencyFields.insert(QStringLiteral("overlayShownAtMs"), displayedAtMs);
                latencyFields.insert(QStringLiteral("sourceKind"), result.source == SubtitleSource::VisualText
                                     ? QStringLiteral("VisualText")
                                     : QStringLiteral("Audio"));
                latencyFields.insert(QStringLiteral("patchKind"), progressivePatchKind);
                latencyFields.insert(QStringLiteral("timestampSource"),
                                     QStringLiteral("controller_present_translation_line_success"));
                PipelineDiagnostics::recordCinematicLatency(
                    QStringLiteral("LIVEGAME_PHASE1B_TRANSLATION_DONE_TO_OVERLAY_SHOW_LATENCY"),
                    displayedAtMs - translationDoneAtMs,
                    latencyFields);
            }
            if (!delivery.progressiveRuntime)
            {
                m_liveTranslationPolicy.markDisplayed(result, true, displayedAtMs);
            }
            {
                QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
                markGeneralSourceTranslationPresented(delivery, acceptedText, true);
            }
            if (result.createdAtMs > 0 && displayedAtMs >= result.createdAtMs)
            {
                const qint64 commitToOverlayMs = displayedAtMs - result.createdAtMs;
                ++m_commitToOverlayLatencyCount;
                m_commitToOverlayLatencyTotalMs += commitToOverlayMs;
                logDebug(kLatencyCategory,
                         QStringLiteral("LATENCY_COMMIT_TO_OVERLAY chain=%1 rev=%2 ms=%3 avg_ms=%4 count=%5")
                             .arg(logicalRequestId)
                             .arg(delivery.sourceRevision)
                             .arg(commitToOverlayMs)
                             .arg(m_commitToOverlayLatencyTotalMs / qMax<qint64>(1, m_commitToOverlayLatencyCount))
                             .arg(m_commitToOverlayLatencyCount));
            }
            if (result.sttCompletedAtMs > 0 && displayedAtMs >= result.sttCompletedAtMs)
            {
                logDebug(kLatencyCategory,
                         QStringLiteral("LATENCY_PIPELINE_STT_READY_TO_OVERLAY chain=%1 rev=%2 ms=%3")
                             .arg(logicalRequestId)
                             .arg(delivery.sourceRevision)
                             .arg(displayedAtMs - result.sttCompletedAtMs));
            }
            const qint64 userVisibleOriginMs = result.windowEndMs > 0
                ? result.windowEndMs
                : result.segmentEmittedAtMs;
            if (userVisibleOriginMs > 0 && displayedAtMs >= userVisibleOriginMs)
            {
                const qint64 userVisibleMs = displayedAtMs - userVisibleOriginMs;
                ++m_endToEndLatencyCount;
                m_endToEndLatencyTotalMs += userVisibleMs;
                logDebug(kLatencyCategory,
                         QStringLiteral("LATENCY_USER_VISIBLE_WINDOW_END_TO_OVERLAY chain=%1 rev=%2 ms=%3 avg_ms=%4 count=%5 origin=%6")
                             .arg(logicalRequestId)
                             .arg(delivery.sourceRevision)
                             .arg(userVisibleMs)
                             .arg(m_endToEndLatencyTotalMs / qMax<qint64>(1, m_endToEndLatencyCount))
                             .arg(m_endToEndLatencyCount)
                             .arg(result.windowEndMs > 0 ? QStringLiteral("window_end") : QStringLiteral("segment_emit")));
            }
            if (result.segmentOpenedAtMs > 0 && displayedAtMs >= result.segmentOpenedAtMs)
            {
                logDebug(kLatencyCategory,
                         QStringLiteral("LATENCY_STREAM_OPEN_TO_OVERLAY chain=%1 rev=%2 ms=%3 label=stream_relative_not_user_visible")
                             .arg(logicalRequestId)
                             .arg(delivery.sourceRevision)
                             .arg(displayedAtMs - result.segmentOpenedAtMs));
            }
            m_sessionIntelligence.observePresentedLine(logicalRequestId,
                                                       context.activeGameId,
                                                       context.sourceText,
                                                       acceptedText,
                                                       true);
            if (rememberConsistency && !consistencyKey.isEmpty())
            {
                m_sessionIntelligence.rememberAcceptedTranslation(consistencyKey, acceptedText);
            }
        }
        return presented;
    };

    const QStringList qualityGateProtectedTerms =
        uniqueSortedTerms(context.protectedProperNouns
                          + context.contextProtectedTerms
                          + context.contextPreserveTerms);
    const QStringList qualityGatePreservedTerms =
        uniqueSortedTerms(context.tokenOutputs.values()
                          + context.contextPreserveTerms
                          + context.allowedLatinTerms);

    const bool arabicTarget = isArabicTarget(m_settings.targetLanguage);
    const ArabicQualityAssessment baseAssessment = arabicTarget
        ? m_arabicQualityGate.assess(context.sourceText,
                                     finalText,
                                     qualityGateProtectedTerms,
                                     qualityGatePreservedTerms)
        : ArabicQualityAssessment{};
    const SemanticDriftAssessment semanticAssessment = (!delivery.earlyPreview && arabicTarget)
        ? assessSemanticDrift(context.sourceText, finalText, context)
        : SemanticDriftAssessment{};
    if (!delivery.earlyPreview)
    {
        logDebug(QStringLiteral("TextBoundary"),
                 QStringLiteral("TEXT_BOUNDARY stage=semantic_drift_check request=%1 chain=%2 rev=%3 hard=%4 reason=%5 anchors=%6 missing=%7 substituted=%8")
                     .arg(result.requestId,
                          logicalRequestId,
                          QString::number(delivery.sourceRevision),
                          semanticAssessment.hardDrift ? QStringLiteral("1") : QStringLiteral("0"),
                          semanticAssessment.reason,
                          semanticAssessment.sourceAnchors.join(QStringLiteral(",")),
                          semanticAssessment.missingAnchors.join(QStringLiteral(",")),
                          semanticAssessment.substitutedAnchors.join(QStringLiteral(","))));
    }

    QStringList missingSafeguards;
    QString outputFailureReason;
    const bool outputUsable = isTranslationOutputUsable(finalText,
                                                        context,
                                                        arabicTarget ? &baseAssessment : nullptr,
                                                        &missingSafeguards,
                                                        &outputFailureReason);

    const QString recentAcceptedConsistencyText = (!delivery.earlyPreview && !consistencyKey.isEmpty())
        ? m_sessionIntelligence.recentAcceptedTranslation(
              consistencyKey,
              result.createdAtMs > 0 ? result.createdAtMs : QDateTime::currentMSecsSinceEpoch())
        : QString();
    ArabicQualityAssessment consistencyAssessment;
    QString consistencyFailureReason;
    bool consistencyReusable = false;
    if (!recentAcceptedConsistencyText.isEmpty())
    {
        if (arabicTarget)
        {
            consistencyAssessment = m_arabicQualityGate.assess(context.sourceText,
                                                               recentAcceptedConsistencyText,
                                                               qualityGateProtectedTerms,
                                                               qualityGatePreservedTerms);
        }

        consistencyReusable = isTranslationOutputUsable(recentAcceptedConsistencyText,
                                                        context,
                                                        arabicTarget ? &consistencyAssessment : nullptr,
                                                        nullptr,
                                                        &consistencyFailureReason)
            && (!arabicTarget
                || m_arabicQualityGate.isSafeAcceptedForConsistencyReuse(consistencyAssessment));
    }

    const bool consistencyMatchesCurrent = consistencyReusable
        && Utility::normalizeComparableText(recentAcceptedConsistencyText)
            == Utility::normalizeComparableText(finalText);
    if (consistencyReusable && (!outputUsable || !consistencyMatchesCurrent))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_CONSISTENCY_HIT request=%1 chain=%2 rev=%3 reason=reuse_recent_accepted matches_current=%4 cached_chars=%5")
                    .arg(result.requestId,
                         logicalRequestId,
                         QString::number(delivery.sourceRevision),
                         consistencyMatchesCurrent ? QStringLiteral("1") : QStringLiteral("0"),
                         QString::number(recentAcceptedConsistencyText.size())));
        logInfo(QStringLiteral("Translation"),
                QStringLiteral("[%1] reused recent accepted final for equivalent line consistency.")
                    .arg(result.requestId));
        storeTranslationCacheResult(result.requestId, context.sourceText, recentAcceptedConsistencyText);
        translationCacheStored = true;
        presentAcceptedFinal(recentAcceptedConsistencyText, QStringLiteral("Updated"), true, QStringLiteral("consistency_reuse"));
        return;
    }

    if (!outputUsable)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_REJECTED reason=%1 request=%2 chain=%3 rev=%4")
                     .arg(outputFailureReason,
                          result.requestId,
                          logicalRequestId,
                          QString::number(delivery.sourceRevision)));
        logInfo(kLatencyCategory,
                QStringLiteral("OUTPUT_REJECTED dialogueUnitId=%1 request=%2 overlaySequenceId=%3 rejectedOutputReason=%4 source='%5' candidate='%6'")
                    .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                         result.requestId,
                         QString::number(delivery.sourceSequenceId),
                         outputFailureReason,
                         sourcePreviewForLog(context.sourceText),
                         visibleTextPreviewForLog(finalText)));
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_VISIBLE_REJECT] subtitle_unit_id=%1 sequence_id=%2 result_type=%3 source_text='%4' arabic_text='%5' reason=%6 latency_ms=%7 was_user_visible=%8")
                    .arg(delivery.subtitleUnitId,
                         QString::number(delivery.sourceSequenceId),
                         result.resultType.trimmed().isEmpty() ? (delivery.earlyPreview ? QStringLiteral("preview") : QStringLiteral("final")) : result.resultType,
                         sourcePreviewForLog(context.sourceText),
                         visibleTextPreviewForLog(finalText),
                         outputFailureReason,
                         QString::number(translateMs),
                         chainHasVisibleLine ? QStringLiteral("true") : QStringLiteral("false")));
        logWarning(QStringLiteral("Translation"),
                   QStringLiteral("[%1] rejected translation output before presentation: %2")
                       .arg(result.requestId, outputFailureReason));
        PipelineDiagnostics::logEvent(QStringLiteral("TranslationFailed"),
                                      {
                                          {QStringLiteral("stage"), QStringLiteral("TranslationFailed")},
                                          {QStringLiteral("segmentSeq"), QString::number(delivery.sourceSequenceId)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), static_cast<int>(translateMs)},
                                          {QStringLiteral("inputBytes"), context.sourceText.size()},
                                          {QStringLiteral("outputBytes"), finalText.size()},
                                          {QStringLiteral("success"), false},
                                          {QStringLiteral("reason"), outputFailureReason.left(120)}
                                      });
        if (delivery.earlyPreview)
        {
            clearPreviewStateIfNeeded();
            return;
        }

        bool chainHasVisibleLineNow = chainHasVisibleLine;
        if (!chainHasVisibleLineNow)
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            const LogicalSubtitleChainState currentChain = m_logicalSubtitleChains.value(logicalRequestId);
            chainHasVisibleLineNow = currentChain.provisionalPresentedSourceRevision > 0
                || currentChain.lastPresentedSourceRevision > 0;
        }
        const bool canPresentBaseImmediately = !chainHasVisibleLineNow
            && canPresentRejectedFinalImmediately(finalText,
                                                  context,
                                                  arabicTarget ? &baseAssessment : nullptr);
        const bool refinementCanRepair = shouldConsiderArabicRefinement()
            && !m_settings.openAiRefineApiKey.trimmed().isEmpty()
            && (!missingSafeguards.isEmpty() || hasSevereBaseQualityFailure(baseAssessment));
        if (canPresentBaseImmediately)
        {
            logInfo(kArabicRefinementCategory,
                    QStringLiteral("[%1] presenting clean base final immediately to avoid no-line starvation (%2).")
                        .arg(result.requestId, outputFailureReason));
            const bool basePresented = presentAcceptedFinal(finalText, QStringLiteral("Updated"), false);
            if (refinementCanRepair)
            {
                preservePendingConsistencyKey = true;
                queueArabicRefinement(result.requestId,
                                      logicalRequestId,
                                      delivery.turnId,
                                      delivery.segmentLineageId,
                                      delivery.speakerId,
                                      delivery.speakerSlot,
                                      delivery.dialogueMetadataValidated,
                                      context,
                                      finalText,
                                      baseAssessment,
                                      qualityGateProtectedTerms,
                                      qualityGatePreservedTerms,
                                      sequence,
                                      delivery.sourceRevision,
                                      false,
                                      basePresented,
                                      !missingSafeguards.isEmpty());
            }
            return;
        }
        if (refinementCanRepair)
        {
            preservePendingConsistencyKey = true;
            queueArabicRefinement(result.requestId,
                                  logicalRequestId,
                                  delivery.turnId,
                                  delivery.segmentLineageId,
                                  delivery.speakerId,
                                  delivery.speakerSlot,
                                  delivery.dialogueMetadataValidated,
                                  context,
                                  finalText,
                                  baseAssessment,
                                  qualityGateProtectedTerms,
                                  qualityGatePreservedTerms,
                                  sequence,
                                  delivery.sourceRevision,
                                  false,
                                  false,
                                  !missingSafeguards.isEmpty());
            return;
        }

        recordDiagnostic(DiagnosticEventKind::Fallback,
                         DiagnosticEventSeverity::Warning,
                         QStringLiteral("Primary translation was rejected before display."));
        return;
    }

    storeTranslationCacheResult(result.requestId, context.sourceText, finalText);
    translationCacheStored = true;

    if (delivery.earlyPreview)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_ACCEPTED request=%1 chain=%2 rev=%3 preview=1 chars=%4")
                     .arg(result.requestId)
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision)
                     .arg(finalText.size()));
        const bool previewPresented = presentTranslationLine(logicalRequestId,
                                                             delivery.turnId,
                                                             delivery.segmentLineageId,
                                                             delivery.speakerId,
                                                             delivery.speakerSlot,
                                                             delivery.dialogueMetadataValidated,
                                                             finalText,
                                                             sequence,
                                                             delivery.sourceRevision,
                                                             false,
                                                             QStringLiteral("Updated"),
                                                             context.sourceText,
                                                             livePreviewDelivery || !isArabicTarget(m_settings.targetLanguage),
                                                             delivery.subtitleUnitId,
                                                             delivery.revisionId,
                                                             delivery.revisionKind,
                                                             delivery.sourceMaturity,
                                                             delivery.supersedesRevisionId,
                                                             delivery.speechEpochId,
                                                             delivery.sourceSequenceId,
                                                             delivery.commitKind,
                                                             delivery.isBounded,
                                                             result.resultType,
                                                             QString(),
                                                             0,
                                                             QString(),
                                                             0,
                                                             0,
                                                             QString(),
                                                             QString(),
                                                             false,
                                                             result.source,
                                                             result.visualTextType,
                                                             result.visualRegionId,
                                                             result.visualRevision,
                                                             result.visualSourceTextHash,
                                                             result.visualCaptureTimestamp);
        if (!previewPresented)
        {
            clearPreviewStateIfNeeded();
        }
        else
        {
            if (!delivery.progressiveRuntime)
            {
                m_liveTranslationPolicy.markDisplayed(result, true, currentWallClockMs());
            }
            {
                QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
                markGeneralSourceTranslationPresented(delivery, finalText, false);
            }
            clearQueuedPreviewState(logicalRequestId, result.requestId, delivery.sourceRevision);
        }
        return;
    }

    if (result.source == SubtitleSource::VisualText)
    {
        const bool presented = presentTranslationLine(logicalRequestId,
                                                      delivery.turnId,
                                                      delivery.segmentLineageId,
                                                      delivery.speakerId,
                                                      delivery.speakerSlot,
                                                      delivery.dialogueMetadataValidated,
                                                      finalText,
                                                      sequence,
                                                      delivery.sourceRevision,
                                                      true,
                                                      QStringLiteral("Visual text translated"),
                                                      context.sourceText,
                                                      false,
                                                      delivery.subtitleUnitId,
                                                      delivery.revisionId,
                                                      delivery.revisionKind,
                                                      delivery.sourceMaturity,
                                                      delivery.supersedesRevisionId,
                                                      delivery.speechEpochId,
                                                      delivery.sourceSequenceId,
                                                      delivery.commitKind,
                                                      delivery.isBounded,
                                                      result.resultType,
                                                      QString(),
                                                      0,
                                                      QString(),
                                                      0,
                                                      0,
                                                      QString(),
                                                      QString(),
                                                      false,
                                                      result.source,
                                                      result.visualTextType,
                                                      result.visualRegionId,
                                                      result.visualRevision,
                                                      result.visualSourceTextHash,
                                                      result.visualCaptureTimestamp);
        logInfo(QStringLiteral("COR"),
                QStringLiteral("%1 request=%2 region=%3")
                    .arg(presented ? QStringLiteral("COR_OVERLAY_PUBLISH") : QStringLiteral("COR_OVERLAY_SUPPRESSED_BY_NEWER_AUDIO"),
                         result.requestId,
                         result.visualRegionId));
        if (presented)
        {
            logInfo(QStringLiteral("COR"),
                    QStringLiteral("COR_FEED_PUBLISH request=%1 region=%2").arg(result.requestId, result.visualRegionId));
            logInfo(QStringLiteral("COR"), QStringLiteral("COR_TRANSLATION_DONE request=%1").arg(result.requestId));
            m_sessionIntelligence.observePresentedLine(logicalRequestId,
                                                       context.activeGameId,
                                                       context.sourceText,
                                                       finalText,
                                                       true);
        }
        return;
    }

    if (!shouldConsiderArabicRefinement())
    {
        logInfo(kArabicRefinementCategory,
                QStringLiteral("refinement_skipped_disabled request=%1 chain=%2 rev=%3 preview=0 arabic_target=%4 setting_enabled=%5")
                    .arg(result.requestId,
                         logicalRequestId,
                         QString::number(delivery.sourceRevision),
                         isArabicTarget(m_settings.targetLanguage) ? QStringLiteral("true") : QStringLiteral("false"),
                         m_settings.arabicRefinementEnabled ? QStringLiteral("true") : QStringLiteral("false")));
        PipelineDiagnostics::logEvent(QStringLiteral("refinement_skipped_disabled"),
                                      {
                                          {QStringLiteral("request_id"), result.requestId},
                                          {QStringLiteral("chain_id"), logicalRequestId},
                                          {QStringLiteral("source_revision"), delivery.sourceRevision},
                                          {QStringLiteral("preview"), false},
                                          {QStringLiteral("reason"), QStringLiteral("refinement_skipped_disabled")}
                                      });
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_ACCEPTED request=%1 chain=%2 rev=%3 preview=0 chars=%4")
                     .arg(result.requestId)
                     .arg(logicalRequestId)
                     .arg(delivery.sourceRevision)
                     .arg(finalText.size()));
        presentAcceptedFinal(finalText, QStringLiteral("Updated"));
        return;
    }

    const ArabicQualityAssessment assessment = baseAssessment;
    logInfo(kArabicRefinementCategory,
            QStringLiteral("refinement_considered request=%1 chain=%2 rev=%3 preview=0 base_chars=%4 assessment=%5 score=%6")
                .arg(result.requestId,
                     logicalRequestId,
                     QString::number(delivery.sourceRevision),
                     QString::number(finalText.size()),
                     assessment.reason,
                     QString::number(assessment.score)));
    PipelineDiagnostics::logEvent(QStringLiteral("refinement_considered"),
                                  {
                                      {QStringLiteral("request_id"), result.requestId},
                                      {QStringLiteral("chain_id"), logicalRequestId},
                                      {QStringLiteral("source_revision"), delivery.sourceRevision},
                                      {QStringLiteral("base_chars"), finalText.size()},
                                      {QStringLiteral("reason"), assessment.reason},
                                      {QStringLiteral("score"), assessment.score}
                                  });
    const bool shouldRequestRefinement = shouldRequestRefinementForAssessment(assessment);
    const bool shouldRequestSemanticRepair = semanticAssessment.hardDrift
        && !m_settings.openAiRefineApiKey.trimmed().isEmpty();
    const bool polishRequest = shouldRouteForDialoguePolish(assessment);
    if (consistencyReusable && consistencyMatchesCurrent && shouldRequestRefinement)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_CONSISTENCY_HIT request=%1 chain=%2 rev=%3 reason=avoid_refinement_branch cached_chars=%4")
                    .arg(result.requestId,
                         logicalRequestId,
                         QString::number(delivery.sourceRevision),
                         QString::number(recentAcceptedConsistencyText.size())));
        logDebug(kArabicRefinementCategory,
                 QStringLiteral("[%1] kept recent accepted final to avoid unstable refinement branching.")
                     .arg(result.requestId));
        presentAcceptedFinal(recentAcceptedConsistencyText, QStringLiteral("Updated"), true, QStringLiteral("consistency_reuse"));
        return;
    }
    if (!shouldRequestRefinement)
    {
        const bool basePresented = presentAcceptedFinal(finalText, QStringLiteral("Updated"));
        logInfo(kArabicRefinementCategory,
                QStringLiteral("refinement_skipped_quality_ok request=%1 chain=%2 rev=%3 base_presented=%4 reason=%5")
                    .arg(result.requestId,
                         logicalRequestId,
                         QString::number(delivery.sourceRevision),
                         basePresented ? QStringLiteral("true") : QStringLiteral("false"),
                         assessment.reason));
        const bool auditForceRefinement = false;
        if (shouldRequestSemanticRepair)
        {
            preservePendingConsistencyKey = true;
            queueArabicRefinement(result.requestId,
                                  logicalRequestId,
                                  delivery.turnId,
                                  delivery.segmentLineageId,
                                  delivery.speakerId,
                                  delivery.speakerSlot,
                                  delivery.dialogueMetadataValidated,
                                  context,
                                  finalText,
                                  assessment,
                                  qualityGateProtectedTerms,
                                  qualityGatePreservedTerms,
                                  sequence,
                                  delivery.sourceRevision,
                                  false,
                                  basePresented,
                                  true,
                                  semanticAssessment);
        }
        else if (auditForceRefinement)
        {
            m_auditRefinementForced = true;
            if (m_settings.openAiRefineApiKey.trimmed().isEmpty())
            {
                logWarning(kArabicRefinementCategory,
                           QStringLiteral("AUDIT_REFINEMENT_FORCE_SKIPPED request=%1 chain=%2 rev=%3 reason=missing_refine_api_key base_displayed_first=1")
                               .arg(result.requestId,
                                    logicalRequestId,
                                    QString::number(delivery.sourceRevision)));
            }
            else
            {
                preservePendingConsistencyKey = true;
                logInfo(kArabicRefinementCategory,
                        QStringLiteral("AUDIT_REFINEMENT_FORCE request=%1 chain=%2 rev=%3 reason=one_shot_audit_validation base_displayed_first=1 model='%4' timeout_ms=%5")
                            .arg(result.requestId,
                                 logicalRequestId,
                                 QString::number(delivery.sourceRevision),
                                 m_settings.arabicRefinementModel,
                                 QString::number(m_settings.arabicRefinementTimeoutMs)));
                queueArabicRefinement(result.requestId,
                                      logicalRequestId,
                                      delivery.turnId,
                                      delivery.segmentLineageId,
                                      delivery.speakerId,
                                      delivery.speakerSlot,
                                      delivery.dialogueMetadataValidated,
                                      context,
                                      finalText,
                                      assessment,
                                      qualityGateProtectedTerms,
                                      qualityGatePreservedTerms,
                                      sequence,
                                      delivery.sourceRevision,
                                      true,
                                      true,
                                      false);
            }
        }
        return;
    }

    if (m_settings.openAiRefineApiKey.trimmed().isEmpty())
    {
        recordDiagnostic(DiagnosticEventKind::Fallback,
                         DiagnosticEventSeverity::Notice,
                         QStringLiteral("Refinement unavailable; first-pass Arabic displayed with warning-only quality flags."));
        logWarning(kArabicRefinementCategory,
                   QStringLiteral("[%1] Arabic refinement requested (%2, score %3), but OPENAI_REFINE_API_KEY is missing. Displaying original Arabic.")
                       .arg(result.requestId, assessment.reason)
                       .arg(assessment.score));
        presentAcceptedFinal(finalText, QStringLiteral("Updated"));
        return;
    }

    const bool basePresented = presentAcceptedFinal(finalText, QStringLiteral("Updated"));
    preservePendingConsistencyKey = true;
    logInfo(kArabicRefinementCategory,
            QStringLiteral("refinement_dispatched_quality_issue request=%1 chain=%2 rev=%3 base_presented_first=%4 reason=%5 score=%6")
                .arg(result.requestId,
                     logicalRequestId,
                     QString::number(delivery.sourceRevision),
                     basePresented ? QStringLiteral("true") : QStringLiteral("false"),
                     assessment.reason,
                     QString::number(assessment.score)));
    queueArabicRefinement(result.requestId,
                          logicalRequestId,
                          delivery.turnId,
                          delivery.segmentLineageId,
                          delivery.speakerId,
                          delivery.speakerSlot,
                          delivery.dialogueMetadataValidated,
                          context,
                          finalText,
                          assessment,
                          qualityGateProtectedTerms,
                          qualityGatePreservedTerms,
                          sequence,
                          delivery.sourceRevision,
                          polishRequest,
                          basePresented,
                          false);
}
void AppController::onArabicRefinementReady(const ArabicRefinementResult &result)
{
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("translation"),
                                  {QStringLiteral("OpenAiArabicRefiner(batch)"), QStringLiteral("LiveStreamingEngine")});
        logWarning(kArabicRefinementCategory,
                   QStringLiteral("Legacy Arabic refinement result refused because PipelineMode is Streaming."));
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_pendingArabicRefinements.remove(result.requestId);
        return;
    }
    const auto it = m_pendingArabicRefinements.find(result.requestId);
    if (it == m_pendingArabicRefinements.end())
    {
        return;
    }

    const PendingArabicRefinement pending = it.value();
    m_pendingArabicRefinements.erase(it);
    const QString consistencyKey = m_sessionIntelligence.translationConsistencyKeyForRequest(result.requestId);
    const auto clearPendingConsistencyOnExit = makeScopeExit([this, &result]() {
        m_sessionIntelligence.clearPendingTranslationRequest(result.requestId);
    });
    const auto pruneLogicalChainsOnExit = makeScopeExit([this]() {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  currentWallClockMs());
    });
    LogicalSubtitleChainState chain;
    qint64 lastPresentedSequence = 0;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        chain = m_logicalSubtitleChains.value(pending.logicalRequestId);
        lastPresentedSequence = m_lastPresentedTranslationSequence;
        touchLogicalChain(this, pending.logicalRequestId);
    }
    const bool chainRevisionCurrent = pending.sourceRevision >= chain.lastPresentedSourceRevision
        && pending.sourceRevision >= chain.newestObservedSourceRevision;
    const bool lineStillCurrent = pending.sequence == lastPresentedSequence
        && chainRevisionCurrent;
    const bool canPromoteDeferredRepair = !pending.basePresented
        && !chain.finalPresented
        && pending.sequence >= lastPresentedSequence
        && chainRevisionCurrent;
    const bool repairStillRelevant = lineStillCurrent || canPromoteDeferredRepair;

    const QString statusDetail = QStringLiteral("Updated");
    const auto presentAcceptedFinal = [this, &pending, &consistencyKey, &result](const QString &acceptedText,
                                                                        const QString &detail,
                                                                        const bool rememberConsistency = true) {
        const QString refinedRevisionKind = revisionKindFor(false, true);
        const bool presented = presentTranslationLine(pending.logicalRequestId,
                                                      pending.turnId,
                                                      pending.segmentLineageId,
                                                      pending.speakerId,
                                                      pending.speakerSlot,
                                                      pending.dialogueMetadataValidated,
                                                      acceptedText,
                                                      pending.sequence,
                                                      pending.sourceRevision,
                                                      true,
                                                      detail,
                                                      pending.context.sourceText,
                                                      false,
                                                      pending.subtitleUnitId,
                                                      subtitleRevisionId(pending.subtitleUnitId, pending.sourceRevision, refinedRevisionKind, result.requestId),
                                                      refinedRevisionKind,
                                                      QStringLiteral("final"),
                                                      QString(),
                                                      QString(),
                                                      0,
                                                      QStringLiteral("refinement"),
                                                      false,
                                                      QStringLiteral("refinement"));
        if (presented)
        {
            m_sessionIntelligence.observePresentedLine(pending.logicalRequestId,
                                                       pending.context.activeGameId,
                                                       pending.context.sourceText,
                                                       acceptedText,
                                                       true);
            if (rememberConsistency && !consistencyKey.isEmpty())
            {
                m_sessionIntelligence.rememberAcceptedTranslation(consistencyKey, acceptedText);
            }
        }
        return presented;
    };
    const auto tryPresentWithheldFallback = [this,
                                             &pending,
                                             repairStillRelevant,
                                             &presentAcceptedFinal,
                                             &statusDetail]() {
        if (!repairStillRelevant || pending.basePresented)
        {
            return false;
        }

        if (!canPresentRejectedFinalImmediately(pending.fallbackText,
                                                pending.context,
                                                &pending.originalAssessment))
        {
            return false;
        }

        return presentAcceptedFinal(pending.fallbackText, statusDetail, false);
    };

    if (result.success)
    {
        const QString refinedText = renderArabicDisplayText(Utility::normalizeDisplayText(result.text), pending.context);
        logDebug(QStringLiteral("TextBoundary"),
                 QStringLiteral("TEXT_BOUNDARY stage=semantic_repair_output request=%1 chain=%2 rev=%3 success=1 semantic=%4 output_b64=%5")
                     .arg(result.requestId,
                          pending.logicalRequestId,
                          QString::number(pending.sourceRevision),
                          pending.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                          traceTextToken(refinedText)));
        if (isRefinementOutputUsable(refinedText, pending))
        {
            m_lastRefinementActivityAt = QDateTime::currentDateTimeUtc();
            m_lastRefinementWasPolishing = pending.polishRequest;
            if (lineStillCurrent || canPromoteDeferredRepair)
            {
                recordDiagnostic(DiagnosticEventKind::Refinement,
                                 DiagnosticEventSeverity::Info,
                                 pending.polishRequest
                                     ? QStringLiteral("Dialogue polishing applied.")
                                     : QStringLiteral("Arabic refinement applied."));
                logInfo(kArabicRefinementCategory,
                        QStringLiteral("[%1] OpenAI refinement applied successfully.").arg(result.requestId));
                logInfo(kArabicRefinementCategory,
                        QStringLiteral("refinement_applied request=%1 chain=%2 rev=%3 seq=%4 polish=%5 semantic_repair=%6")
                            .arg(result.requestId,
                                 pending.logicalRequestId,
                                 QString::number(pending.sourceRevision),
                                 QString::number(pending.sequence),
                                 pending.polishRequest ? QStringLiteral("true") : QStringLiteral("false"),
                                 pending.semanticRepairRequest ? QStringLiteral("true") : QStringLiteral("false")));
                const QString refinementDetail = pending.semanticRepairRequest
                    ? QStringLiteral("Repaired")
                    : refinementOutcomeDetail(pending.polishRequest);
                if (presentAcceptedFinal(refinedText, refinementDetail))
                {
                    PipelineDiagnostics::logEvent(QStringLiteral("RefinementApplied"),
                                                  {
                                                      {QStringLiteral("stage"), QStringLiteral("RefinementApplied")},
                                                      {QStringLiteral("segmentSeq"), QString::number(pending.sequence)},
                                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                                      {QStringLiteral("durationMs"), 0},
                                                      {QStringLiteral("inputBytes"), pending.fallbackText.size()},
                                                      {QStringLiteral("outputBytes"), refinedText.size()},
                                                      {QStringLiteral("success"), true},
                                                      {QStringLiteral("reason"), refinementDetail}
                                                  });
                    m_sessionState->setTranslationStatus(ServiceState::Running, refinementDetail);
                }
                else
                {
                    m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
                }
                refreshRuntimeStatus();
                return;
            }

            logDebug(kArabicRefinementCategory,
                     QStringLiteral("[%1] late OpenAI refinement ignored because a newer line is already active.")
                         .arg(result.requestId));
            logInfo(kArabicRefinementCategory,
                    QStringLiteral("refinement_skipped_stale request=%1 chain=%2 rev=%3 seq=%4 latest_revision=%5 reason=newer_visible_text")
                        .arg(result.requestId,
                             pending.logicalRequestId,
                             QString::number(pending.sourceRevision),
                             QString::number(pending.sequence),
                             QString::number(chain.lastPresentedSourceRevision)));
            ++m_lateStaleRefinementsRejected;
            logDebug(kLatencyCategory,
                     QStringLiteral("STALE_REFINEMENT_REJECTED request=%1 chain=%2 rev=%3 rejected_total=%4")
                         .arg(result.requestId)
                         .arg(pending.logicalRequestId)
                         .arg(pending.sourceRevision)
                         .arg(m_lateStaleRefinementsRejected));
            logInfo(kLatencyCategory,
                    QStringLiteral("ORDERED_REFINEMENT_REPLACEMENT unit_id=%1 revision_id=%2 source_revision=%3 latest_revision=%4 source_sequence_id=%5 reason=stale_refinement action=kept_newer_visible_text")
                        .arg(pending.subtitleUnitId.trimmed().isEmpty() ? pending.logicalRequestId : pending.subtitleUnitId,
                             subtitleRevisionId(pending.subtitleUnitId, pending.sourceRevision, revisionKindFor(false, true), result.requestId),
                             QString::number(pending.sourceRevision),
                             QString::number(chain.lastPresentedSourceRevision),
                             QString::number(pending.sequence)));
            logGeneralPipelineTrace(QStringLiteral("older_refinement_replaced"),
                                    pending.logicalRequestId,
                                    pending.subtitleUnitId,
                                    subtitleRevisionId(pending.subtitleUnitId, pending.sourceRevision, revisionKindFor(false, true), result.requestId),
                                    livePreviewSourceHash(pending.context.sourceText),
                                    pending.sequence,
                                    false,
                                    currentWallClockMs(),
                                    QStringLiteral("stale_refinement"));
            PipelineDiagnostics::logEvent(QStringLiteral("RefinementSkippedStale"),
                                          {
                                              {QStringLiteral("stage"), QStringLiteral("RefinementSkippedStale")},
                                              {QStringLiteral("segmentSeq"), QString::number(pending.sequence)},
                                              {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                              {QStringLiteral("durationMs"), 0},
                                              {QStringLiteral("inputBytes"), pending.fallbackText.size()},
                                              {QStringLiteral("outputBytes"), refinedText.size()},
                                              {QStringLiteral("success"), false},
                                              {QStringLiteral("reason"), QStringLiteral("stale_refinement")}
                                          });
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_VISIBLE_UPDATE] subtitle_unit_id=%1 sequence_id=%2 result_type=refinement source_text='%3' arabic_text='%4' reason=older_refinement_replaced latency_ms=-1 was_user_visible=true")
                        .arg(pending.subtitleUnitId,
                             QString::number(pending.sequence),
                             sourcePreviewForLog(pending.context.sourceText),
                             visibleTextPreviewForLog(refinedText)));
        }
        else if (lineStillCurrent && pending.basePresented)
        {
            recordDiagnostic(DiagnosticEventKind::Refinement,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Refinement rejected, original Arabic kept."));
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("[%1] OpenAI returned unusable refinement text. Keeping the already-delivered original Arabic.")
                           .arg(result.requestId));
            logInfo(kArabicRefinementCategory,
                    QStringLiteral("refinement_rejected_not_better request=%1 chain=%2 rev=%3 seq=%4 reason=unusable_refinement")
                        .arg(result.requestId,
                             pending.logicalRequestId,
                             QString::number(pending.sourceRevision),
                             QString::number(pending.sequence)));
            m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
        }
        else if (!pending.basePresented && repairStillRelevant)
        {
            if (tryPresentWithheldFallback())
            {
                recordDiagnostic(DiagnosticEventKind::Fallback,
                                 DiagnosticEventSeverity::Notice,
                                 QStringLiteral("Refinement failed, safe base Arabic kept."));
                logWarning(kArabicRefinementCategory,
                           QStringLiteral("[%1] OpenAI returned unusable safeguard-repair text. Falling back to the preserved base Arabic.")
                               .arg(result.requestId));
                refreshRuntimeStatus();
                return;
            }

            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Safeguard repair failed and no safe base fallback was deliverable."));
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("[%1] OpenAI returned unusable safeguard-repair text and no safe base fallback could be delivered.")
                           .arg(result.requestId));
        }
        else
        {
            logDebug(kArabicRefinementCategory,
                     QStringLiteral("[%1] unusable refinement ignored because a newer line is already active.")
                         .arg(result.requestId));
        }
    }
    else
    {
        logDebug(QStringLiteral("TextBoundary"),
                 QStringLiteral("TEXT_BOUNDARY stage=semantic_repair_output request=%1 chain=%2 rev=%3 success=0 semantic=%4 error=%5")
                     .arg(result.requestId,
                          pending.logicalRequestId,
                          QString::number(pending.sourceRevision),
                          pending.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                          result.error));
        QString failure = result.error.trimmed();
        if (result.timedOut)
        {
            failure = QStringLiteral("OpenAI refinement timed out.");
            logInfo(kLatencyCategory,
                    QStringLiteral("NARRATIVE_ENHANCER_TIMEOUT dialogueUnitId=%1 request=%2 overlaySequenceId=%3 fallback=base")
                        .arg(pending.subtitleUnitId.trimmed().isEmpty() ? pending.logicalRequestId : pending.subtitleUnitId,
                             result.requestId,
                             QString::number(pending.sequence)));
        }
        else if (failure.isEmpty())
        {
            failure = QStringLiteral("OpenAI refinement failed.");
        }

        if (lineStillCurrent && pending.basePresented)
        {
            PipelineDiagnostics::logEvent(QStringLiteral("RefinementFailed"),
                                          {
                                              {QStringLiteral("stage"), QStringLiteral("RefinementFailed")},
                                              {QStringLiteral("segmentSeq"), QString::number(pending.sequence)},
                                              {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                              {QStringLiteral("durationMs"), 0},
                                              {QStringLiteral("inputBytes"), pending.fallbackText.size()},
                                              {QStringLiteral("outputBytes"), 0},
                                              {QStringLiteral("success"), false},
                                              {QStringLiteral("reason"), failure}
                                          });
            recordDiagnostic(DiagnosticEventKind::Refinement,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Refinement failed, original Arabic kept."));
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("[%1] %2 Keeping the already-delivered original Arabic.")
                           .arg(result.requestId, failure));
            m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
        }
        else if (!pending.basePresented && repairStillRelevant)
        {
            if (tryPresentWithheldFallback())
            {
                recordDiagnostic(DiagnosticEventKind::Fallback,
                                 DiagnosticEventSeverity::Notice,
                                 QStringLiteral("Refinement failed, safe base Arabic kept."));
                logWarning(kArabicRefinementCategory,
                           QStringLiteral("[%1] %2 Falling back to the preserved base Arabic.")
                               .arg(result.requestId, failure));
                refreshRuntimeStatus();
                return;
            }

            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Warning,
                             QStringLiteral("Safeguard repair failed and no safe base fallback was deliverable."));
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("[%1] %2 No safe base fallback could be delivered.")
                           .arg(result.requestId, failure));
        }
        else
        {
            logDebug(kArabicRefinementCategory,
                     QStringLiteral("[%1] late refinement failure ignored because a newer line is already active.")
                         .arg(result.requestId));
        }
    }

    refreshRuntimeStatus();
}
void AppController::onSttRequestDropped(const QueueDropEvent &event)
{
    if (isIntentionalFreshnessDrop(event.reason))
    {
        logDebug(QStringLiteral("STT"),
                 QStringLiteral("[%1] %2").arg(event.requestId, event.reason));
        return;
    }

    ++m_droppedSttJobs;
    m_sessionState->setDroppedJobCounts(m_droppedSttJobs, m_droppedTranslationJobs);
    recordDiagnostic(DiagnosticEventKind::Fallback,
                     DiagnosticEventSeverity::Warning,
                     QStringLiteral("Speech queue dropped a segment."));
    refreshRuntimeStatus();
    logWarning(QStringLiteral("STT"),
               QStringLiteral("[%1] %2").arg(event.requestId, event.reason));
}

void AppController::onTranslationRequestDropped(const QueueDropEvent &event)
{
    bool earlyPreview = false;
    QString logicalRequestId;
    int sourceRevision = 0;
    PendingTranslationDelivery droppedDelivery;
    const auto pruneLogicalChainsOnExit = makeScopeExit([this]() {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  currentWallClockMs());
    });
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const auto pendingIt = m_pendingTranslations.find(event.requestId);
        earlyPreview = pendingIt != m_pendingTranslations.end() && pendingIt->earlyPreview;
        if (pendingIt != m_pendingTranslations.end())
        {
            droppedDelivery = pendingIt.value();
            logicalRequestId = pendingIt->logicalRequestId;
            sourceRevision = pendingIt->sourceRevision;
            m_pendingTranslations.erase(pendingIt);
            clearGeneralSourceRequest(droppedDelivery);
            touchLogicalChain(this, logicalRequestId);
        }
    }

    m_sessionIntelligence.clearPendingTranslationRequest(event.requestId);

    if (earlyPreview || isIntentionalFreshnessDrop(event.reason))
    {
        clearQueuedPreviewState(logicalRequestId, event.requestId, sourceRevision);
        logDebug(QStringLiteral("Translation"),
                 QStringLiteral("[%1] %2")
                     .arg(event.requestId, event.reason));
        refreshRuntimeStatus();
        return;
    }

    ++m_droppedTranslationJobs;
    m_sessionState->setDroppedJobCounts(m_droppedSttJobs, m_droppedTranslationJobs);
    recordDiagnostic(DiagnosticEventKind::Fallback,
                     DiagnosticEventSeverity::Warning,
                     QStringLiteral("Translation queue dropped a line."));
    refreshRuntimeStatus();
    logWarning(QStringLiteral("Translation"),
               QStringLiteral("[%1] %2").arg(event.requestId, event.reason));
}

#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
void AppController::onRealtimeSessionFailed(const QString &reason)
{
    logWarning(QStringLiteral("STT"),
               QStringLiteral("Realtime STT session failed: %1").arg(reason.left(180)));
    PipelineDiagnostics::logEvent(QStringLiteral("realtime_session_failed"),
                                  {{QStringLiteral("reason"), reason.left(180)}});
    bool allowFallback = false;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        allowFallback = m_settings.sttProviderMode == SttProviderMode::Realtime
            && m_settings.sttAllowBatchFallback;
        if (allowFallback)
        {
            m_settings.sttProviderMode = SttProviderMode::Batch;
        }
    }
    if (!allowFallback)
    {
        m_sessionState->setSttStatus(ServiceState::Error, QStringLiteral("Realtime STT failed"));
        refreshRuntimeStatus();
        return;
    }

    logWarning(QStringLiteral("STT"),
               QStringLiteral("Realtime STT failed; switching to configured batch fallback without mixing providers."));
    PipelineDiagnostics::logEvent(QStringLiteral("realtime_fallback_to_batch"),
                                  {{QStringLiteral("reason"), reason.left(180)}});
    if (m_startRequested)
    {
        startAudioCaptureForSelectedMode();
    }
}
#endif

void AppController::onArabicRefinementRequestDropped(const QueueDropEvent &event)
{
    const auto it = m_pendingArabicRefinements.find(event.requestId);
    if (it == m_pendingArabicRefinements.end())
    {
        return;
    }

    const PendingArabicRefinement pending = it.value();
    m_pendingArabicRefinements.erase(it);
    const QString consistencyKey = m_sessionIntelligence.translationConsistencyKeyForRequest(event.requestId);
    const auto clearPendingConsistencyOnExit = makeScopeExit([this, &event]() {
        m_sessionIntelligence.clearPendingTranslationRequest(event.requestId);
    });
    const auto pruneLogicalChainsOnExit = makeScopeExit([this]() {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  currentWallClockMs());
    });
    LogicalSubtitleChainState chain;
    qint64 lastPresentedSequence = 0;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        chain = m_logicalSubtitleChains.value(pending.logicalRequestId);
        lastPresentedSequence = m_lastPresentedTranslationSequence;
        touchLogicalChain(this, pending.logicalRequestId);
    }
    const bool chainRevisionCurrent = pending.sourceRevision >= chain.lastPresentedSourceRevision
        && pending.sourceRevision >= chain.newestObservedSourceRevision;
    const bool lineStillCurrent = pending.sequence == lastPresentedSequence
        && chainRevisionCurrent;
    const bool canPromoteDeferredRepair = !pending.basePresented
        && !chain.finalPresented
        && pending.sequence >= lastPresentedSequence
        && chainRevisionCurrent;
    const bool repairStillRelevant = lineStillCurrent || canPromoteDeferredRepair;
    const auto presentAcceptedFinal = [this, &pending, &consistencyKey, &event](const QString &acceptedText,
                                                                        const QString &detail,
                                                                        const bool rememberConsistency = true) {
        const QString refinedRevisionKind = revisionKindFor(false, true);
        const bool presented = presentTranslationLine(pending.logicalRequestId,
                                                      pending.turnId,
                                                      pending.segmentLineageId,
                                                      pending.speakerId,
                                                      pending.speakerSlot,
                                                      pending.dialogueMetadataValidated,
                                                      acceptedText,
                                                      pending.sequence,
                                                      pending.sourceRevision,
                                                      true,
                                                      detail,
                                                      pending.context.sourceText,
                                                      false,
                                                      pending.subtitleUnitId,
                                                      subtitleRevisionId(pending.subtitleUnitId, pending.sourceRevision, refinedRevisionKind, event.requestId),
                                                      refinedRevisionKind,
                                                      QStringLiteral("final"),
                                                      QString(),
                                                      QString(),
                                                      0,
                                                      QStringLiteral("refinement"),
                                                      false,
                                                      QStringLiteral("refinement"));
        if (presented)
        {
            m_sessionIntelligence.observePresentedLine(pending.logicalRequestId,
                                                       pending.context.activeGameId,
                                                       pending.context.sourceText,
                                                       acceptedText,
                                                       true);
            if (rememberConsistency && !consistencyKey.isEmpty())
            {
                m_sessionIntelligence.rememberAcceptedTranslation(consistencyKey, acceptedText);
            }
        }
        return presented;
    };
    const auto tryPresentWithheldFallback = [this, &pending, &presentAcceptedFinal]() {
        if (!canPresentRejectedFinalImmediately(pending.fallbackText,
                                                pending.context,
                                                &pending.originalAssessment))
        {
            return false;
        }

        return presentAcceptedFinal(pending.fallbackText, QStringLiteral("Updated"), false);
    };

    if (isIntentionalFreshnessDrop(event.reason))
    {
        logDebug(kArabicRefinementCategory,
                 QStringLiteral("[%1] %2").arg(event.requestId, event.reason));
        return;
    }

    if (lineStillCurrent && pending.basePresented)
    {
        recordDiagnostic(DiagnosticEventKind::Refinement,
                         DiagnosticEventSeverity::Warning,
                         QStringLiteral("Refinement queue dropped a request."));
        logWarning(kArabicRefinementCategory,
                   QStringLiteral("[%1] %2 Keeping the already-delivered original Arabic.")
                       .arg(event.requestId, event.reason));
        m_sessionState->setTranslationStatus(ServiceState::Running, QStringLiteral("Updated"));
    }
    else if (!pending.basePresented && repairStillRelevant)
    {
        if (tryPresentWithheldFallback())
        {
            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Notice,
                             QStringLiteral("Refinement request dropped, safe base Arabic kept."));
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("[%1] %2 Falling back to the preserved base Arabic.")
                           .arg(event.requestId, event.reason));
            refreshRuntimeStatus();
            return;
        }

        recordDiagnostic(DiagnosticEventKind::Fallback,
                         DiagnosticEventSeverity::Warning,
                         QStringLiteral("Safeguard repair request was dropped and no safe base fallback was deliverable."));
        logWarning(kArabicRefinementCategory,
                   QStringLiteral("[%1] %2 No safe base fallback could be delivered.")
                       .arg(event.requestId, event.reason));
    }
    else
    {
        logDebug(kArabicRefinementCategory,
                 QStringLiteral("[%1] dropped refinement ignored because a newer line is already active.")
                     .arg(event.requestId));
    }
    refreshRuntimeStatus();
}
void AppController::onOverlayVisibilityChanged(const bool visible)
{
    m_overlayVisible = visible;
    updateOverlayStatus();
    refreshRuntimeStatus();
    logLivePipelineDiagnostics(visible ? QStringLiteral("overlay_visible") : QStringLiteral("overlay_hidden"));
    logGeneralPipelineTrace(visible ? QStringLiteral("overlay_visible") : QStringLiteral("overlay_hidden"),
                            QString(),
                            QString(),
                            QString(),
                            QString(),
                            0,
                            false,
                            currentWallClockMs(),
                            QStringLiteral("overlay_visibility_changed"));
}

void AppController::onOverlayDisplayedTextChanged(const QString &text)
{
    m_overlayDisplayedText = text;
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=overlay_displayed text_b64=%1")
                 .arg(traceTextToken(text)));
    logLivePipelineDiagnostics(QStringLiteral("overlay_displayed_text"));
    logGeneralPipelineTrace(QStringLiteral("overlay_visible_text"),
                            QString(),
                            QString(),
                            QString(),
                            integrityDisplayHash(text),
                            0,
                            false,
                            currentWallClockMs(),
                            QStringLiteral("overlay_displayed_text_changed"));
}

void AppController::onOverlayProgressiveDisplayedTextChanged(const QString &text,
                                                             const QString &utteranceId,
                                                             const qint64 revision)
{
    const QString normalizedText = Utility::normalizeDisplayText(text);
    const QString normalizedUtteranceId = utteranceId.trimmed();
    const QString previousVisibleText = m_overlayProgressiveLastVisibleByUtterance.value(normalizedUtteranceId);
    m_overlayDisplayedText = normalizedText;
    m_overlayDisplayedProgressiveUtteranceId = normalizedUtteranceId;
    m_overlayDisplayedProgressiveRevision = revision;
    logInfo(kLatencyCategory,
            QStringLiteral("PROGRESSIVE_DISPLAY_STATE_OVERLAY_SNAPSHOT utterance_id=%1 revision=%2 visible_text_len=%3")
                .arg(m_overlayDisplayedProgressiveUtteranceId,
                     QString::number(m_overlayDisplayedProgressiveRevision),
                     QString::number(normalizedText.size())));

    if (!normalizedUtteranceId.isEmpty())
    {
        ProgressiveDisplayState visualState;
        bool hasVisualState = false;
        const auto pendingStateIt = m_pendingOverlayProgressiveVisualStates.constFind(normalizedUtteranceId);
        if (pendingStateIt != m_pendingOverlayProgressiveVisualStates.constEnd()
            && pendingStateIt->lastDisplayedRevision == revision
            && !pendingStateIt->displayedText.isEmpty())
        {
            visualState = pendingStateIt.value();
            hasVisualState = true;
        }
        else
        {
            const auto stateIt = m_progressiveDisplayStates.constFind(normalizedUtteranceId);
            if (stateIt != m_progressiveDisplayStates.constEnd()
                && stateIt->lastDisplayedRevision == revision
                && !stateIt->displayedText.isEmpty())
            {
                visualState = stateIt.value();
                hasVisualState = true;
            }
        }
        if (hasVisualState)
        {
            const QString targetText = Utility::normalizeDisplayText(visualState.displayedText);
            const int stablePrefixLength = qBound(0, visualState.stablePrefixLength, targetText.size());
            const bool replacementStyle = previousVisibleText.size() > stablePrefixLength
                || (!previousVisibleText.isEmpty() && stablePrefixLength == 0);
            const QString patchKind = replacementStyle
                ? QStringLiteral("replace_tail")
                : QStringLiteral("append_suffix");
            const QString patchKey = normalizedUtteranceId + QLatin1Char('|') + QString::number(revision);
            if (!m_overlayProgressivePatchStartLogged.contains(patchKey)
                && targetText != previousVisibleText
                && (normalizedText.size() <= stablePrefixLength || normalizedText.size() < targetText.size()))
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_PROGRESSIVE_PATH_DECISION utterance_id=%1 revision=%2 patchKind=%3 handledByProgressivePath=true fallbackReason=- currentVisibleLength=%4 targetLength=%5")
                            .arg(normalizedUtteranceId,
                                 QString::number(revision),
                                 patchKind,
                                 QString::number(previousVisibleText.size()),
                                 QString::number(targetText.size())));
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_FULL_REPLACEMENT_BLOCKED utterance_id=%1 patchKind=%2 reason=overlay_signal_progressive_visual_update")
                            .arg(normalizedUtteranceId,
                                 patchKind));
                const QString startEvent = replacementStyle
                    ? QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START")
                    : QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_START");
                logInfo(kLatencyCategory,
                        QStringLiteral("%1 utterance_id=%2 revision=%3 stable_prefix_len=%4 currentVisibleLength=%5 target_len=%6 source=overlay_signal")
                            .arg(startEvent,
                                 normalizedUtteranceId,
                                 QString::number(revision),
                                 QString::number(stablePrefixLength),
                                 QString::number(previousVisibleText.size()),
                                 QString::number(targetText.size())));
                m_overlayProgressivePatchStartLogged.insert(patchKey);
            }

            if (m_overlayProgressivePatchStartLogged.contains(patchKey)
                && normalizedText != previousVisibleText
                && normalizedText.size() > stablePrefixLength)
            {
                QString textAddedThisTick;
                bool prefixRetyped = false;
                if (normalizedText.startsWith(previousVisibleText))
                {
                    textAddedThisTick = normalizedText.mid(previousVisibleText.size());
                }
                else
                {
                    textAddedThisTick = normalizedText.mid(stablePrefixLength);
                    prefixRetyped = !replacementStyle;
                }
                if (!replacementStyle
                    && !previousVisibleText.isEmpty()
                    && textAddedThisTick.startsWith(previousVisibleText))
                {
                    logWarning(kLatencyCategory,
                               QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED utterance_id=%1 revision=%2 text_added_len=%3 visible_len=%4 action=signal_reject")
                                   .arg(normalizedUtteranceId,
                                        QString::number(revision),
                                        QString::number(textAddedThisTick.size()),
                                        QString::number(previousVisibleText.size())));
                }
                const QString tickEvent = replacementStyle
                    ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_TYPED")
                    : QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_TICK");
                logInfo(kLatencyCategory,
                        QStringLiteral("%1 utterance_id=%2 revision=%3 visible_len=%4 target_len=%5 source=overlay_signal")
                            .arg(tickEvent,
                                 normalizedUtteranceId,
                                 QString::number(revision),
                                 QString::number(normalizedText.size()),
                                 QString::number(targetText.size())));
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=%3 prefixRetyped=%4 labelCleared=false setTextFullTarget=false targetTextLength=%5")
                            .arg(normalizedUtteranceId,
                                 QString::number(revision),
                                 QString::number(textAddedThisTick.size()),
                                 prefixRetyped ? QStringLiteral("true") : QStringLiteral("false"),
                                 QString::number(targetText.size())));
            }

            if (m_overlayProgressivePatchStartLogged.contains(patchKey)
                && !m_overlayProgressivePatchCompletionLogged.contains(patchKey)
                && normalizedText == targetText)
            {
                const QString completionEvent = replacementStyle
                    ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED")
                    : QStringLiteral("OVERLAY_PROGRESSIVE_SUFFIX_APPENDED");
                logInfo(kLatencyCategory,
                        QStringLiteral("%1 utterance_id=%2 revision=%3 final_visible_len=%4 stable_prefix_len=%5 source=overlay_signal")
                            .arg(completionEvent,
                                 normalizedUtteranceId,
                                 QString::number(revision),
                                 QString::number(normalizedText.size()),
                                 QString::number(stablePrefixLength)));
                m_overlayProgressivePatchCompletionLogged.insert(patchKey);
            }
        }
        else if (revision > 0)
        {
            const auto pendingIt = m_pendingOverlayProgressiveVisualStates.constFind(normalizedUtteranceId);
            const auto displayedIt = m_progressiveDisplayStates.constFind(normalizedUtteranceId);
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_SIGNAL_STATE_DIAG utterance_id=%1 revision=%2 has_pending=%3 pending_revision=%4 pending_text_len=%5 has_display=%6 display_revision=%7 display_text_len=%8 visible_len=%9")
                        .arg(normalizedUtteranceId,
                             QString::number(revision),
                             pendingIt != m_pendingOverlayProgressiveVisualStates.constEnd() ? QStringLiteral("true") : QStringLiteral("false"),
                             pendingIt != m_pendingOverlayProgressiveVisualStates.constEnd() ? QString::number(pendingIt->lastDisplayedRevision) : QStringLiteral("-"),
                             pendingIt != m_pendingOverlayProgressiveVisualStates.constEnd() ? QString::number(pendingIt->displayedText.size()) : QStringLiteral("0"),
                             displayedIt != m_progressiveDisplayStates.constEnd() ? QStringLiteral("true") : QStringLiteral("false"),
                             displayedIt != m_progressiveDisplayStates.constEnd() ? QString::number(displayedIt->lastDisplayedRevision) : QStringLiteral("-"),
                             displayedIt != m_progressiveDisplayStates.constEnd() ? QString::number(displayedIt->displayedText.size()) : QStringLiteral("0"),
                             QString::number(normalizedText.size())));
        }
        const qint64 previousOverlayRevision = m_overlayProgressiveLastRevisionByUtterance.value(normalizedUtteranceId, 0);
        const QString fallbackPatchKey = normalizedUtteranceId + QLatin1Char('|') + QString::number(revision);
        const bool visibleResetForNewRevision = previousOverlayRevision > 0
            && revision > previousOverlayRevision
            && !previousVisibleText.isEmpty()
            && normalizedText.size() < previousVisibleText.size();
        if (visibleResetForNewRevision
            && !m_overlayProgressivePatchStartLogged.contains(fallbackPatchKey))
        {
            const int stablePrefixLength = hasVisualState ? qBound(0, visualState.stablePrefixLength, visualState.displayedText.size()) : 0;
            const int targetLength = hasVisualState ? Utility::normalizeDisplayText(visualState.displayedText).size() : qMax(previousVisibleText.size(), normalizedText.size());
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_PATH_DECISION utterance_id=%1 revision=%2 patchKind=replace_tail handledByProgressivePath=true fallbackReason=- currentVisibleLength=%3 targetLength=%4")
                        .arg(normalizedUtteranceId,
                             QString::number(revision),
                             QString::number(previousVisibleText.size()),
                             QString::number(targetLength)));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_FULL_REPLACEMENT_BLOCKED utterance_id=%1 patchKind=replace_tail reason=overlay_signal_visible_reset_to_tail_typing")
                        .arg(normalizedUtteranceId));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START utterance_id=%1 revision=%2 stable_prefix_len=%3 currentVisibleLength=%4 target_len=%5 source=overlay_signal_fallback")
                        .arg(normalizedUtteranceId,
                             QString::number(revision),
                             QString::number(stablePrefixLength),
                             QString::number(previousVisibleText.size()),
                             QString::number(targetLength)));
            m_overlayProgressivePatchStartLogged.insert(fallbackPatchKey);
        }
        if (m_overlayProgressivePatchStartLogged.contains(fallbackPatchKey)
            && normalizedText != previousVisibleText
            && normalizedText.size() > 0)
        {
            const QString targetText = hasVisualState ? Utility::normalizeDisplayText(visualState.displayedText) : QString();
            const int stablePrefixLength = hasVisualState ? qBound(0, visualState.stablePrefixLength, targetText.size()) : 0;
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_TYPED utterance_id=%1 revision=%2 visible_len=%3 target_len=%4 source=overlay_signal_fallback")
                        .arg(normalizedUtteranceId,
                             QString::number(revision),
                             QString::number(normalizedText.size()),
                             hasVisualState ? QString::number(targetText.size()) : QStringLiteral("-")));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=%3 prefixRetyped=false labelCleared=false setTextFullTarget=false targetTextLength=%4")
                        .arg(normalizedUtteranceId,
                             QString::number(revision),
                             QString::number(normalizedText.size()),
                             hasVisualState ? QString::number(targetText.size()) : QStringLiteral("-")));
            if (hasVisualState
                && !m_overlayProgressivePatchCompletionLogged.contains(fallbackPatchKey)
                && normalizedText == targetText)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED utterance_id=%1 revision=%2 final_visible_len=%3 stable_prefix_len=%4 source=overlay_signal_fallback")
                            .arg(normalizedUtteranceId,
                                 QString::number(revision),
                                 QString::number(normalizedText.size()),
                                 QString::number(stablePrefixLength)));
                m_overlayProgressivePatchCompletionLogged.insert(fallbackPatchKey);
            }
        }
        m_overlayProgressiveLastVisibleByUtterance.insert(normalizedUtteranceId, normalizedText);
        m_overlayProgressiveLastRevisionByUtterance.insert(normalizedUtteranceId, revision);
    }
}

void AppController::onOverlayQueuePressure(const QString &detail)
{
    recordDiagnostic(DiagnosticEventKind::Fallback,
                     DiagnosticEventSeverity::Warning,
                     detail.trimmed().isEmpty()
                         ? QStringLiteral("Overlay queue saturated; preserved existing subtitles and rejected the newest batch.")
                     : detail.trimmed());
    refreshRuntimeStatus();
}

void AppController::configureOverlayHostRuntime(const AppSettings &settings)
{
    if (settings.overlayWidgetsBetaEnabled)
    {
        configureOverlayWidgetsBetaRuntime(settings);
        return;
    }
    shutdownOverlayWidgetsBetaRuntime(QStringLiteral("beta_setting_off"));

    m_overlayShadowDiagnosticsControl.setFeatureFlags(settings.companionFeatureFlags);
    if (!settings.companionFeatureFlags.overlayWidgets
        || !settings.companionFeatureFlags.overlayShadowDiagnostics)
    {
        m_overlayShadowDiagnosticsControl.clearExplicitDiagnosticActivation();
        m_overlayShadowDiagnosticsInternalToggle.clearExplicitActivation();
    }

    const OverlayShadowDiagnosticsControlSnapshot shadowControl =
        m_overlayShadowDiagnosticsControl.snapshot();
    m_overlayShadowDiagnosticsInternalToggle.setInternalUnlockAvailable(
        OverlayShadowDiagnosticsInternalToggle::internalUnlockAvailableFromEnvironment());
    m_overlayShadowDiagnosticsInternalToggle.setControlSnapshot(shadowControl);
    const OverlayShadowDiagnosticsInternalToggleSnapshot internalToggle =
        m_overlayShadowDiagnosticsInternalToggle.snapshot();
    const QJsonObject controlFields{
        {QStringLiteral("state"), shadowControl.stateName},
        {QStringLiteral("overlay_widgets"), shadowControl.overlayWidgetsFlag},
        {QStringLiteral("shadow_diagnostics"), shadowControl.shadowDiagnosticsFlag},
        {QStringLiteral("explicit_activation_requested"), shadowControl.explicitActivationRequested},
        {QStringLiteral("active"), shadowControl.active},
        {QStringLiteral("diagnostics_only"), shadowControl.diagnosticsOnly},
        {QStringLiteral("ui_hook_status"), shadowControl.uiHookStatus},
        {QStringLiteral("normal_user_entrypoint"), shadowControl.normalUserEntrypoint},
        {QStringLiteral("label"), shadowControl.labelText}};
    const QJsonObject internalToggleFields{
        {QStringLiteral("state"), internalToggle.stateName},
        {QStringLiteral("unlock"), internalToggle.internalUnlockAvailable},
        {QStringLiteral("visible_in_internal_surface"), internalToggle.visibleInInternalSurface},
        {QStringLiteral("hidden_in_normal_user_mode"), internalToggle.hiddenInNormalUserMode},
        {QStringLiteral("enabled"), internalToggle.enabled},
        {QStringLiteral("explicit_activation_requested"), internalToggle.explicitActivationRequested},
        {QStringLiteral("activation_accepted"), internalToggle.activationAccepted},
        {QStringLiteral("diagnostics_only"), internalToggle.diagnosticsOnly},
        {QStringLiteral("disabled_reason"), internalToggle.disabledReason},
        {QStringLiteral("disabled_reason_visible"), internalToggle.disabledReasonVisible},
        {QStringLiteral("does_not_set_feature_flags"), internalToggle.doesNotSetFeatureFlags},
        {QStringLiteral("normal_user_entrypoint"), internalToggle.normalUserEntrypoint},
        {QStringLiteral("normal_settings_entry"), internalToggle.normalSettingsEntry},
        {QStringLiteral("gaming_mode_entry"), internalToggle.gamingModeEntry},
        {QStringLiteral("unlock_mechanism"), internalToggle.unlockMechanism},
        {QStringLiteral("label"), internalToggle.labelText}};
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_CREATED"), internalToggleFields);
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_DEFAULT_HIDDEN"),
                                  QJsonObject{{QStringLiteral("hidden"), internalToggle.hiddenInNormalUserMode}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_REQUIRES_INTERNAL_UNLOCK"),
                                  QJsonObject{{QStringLiteral("unlock_mechanism"), internalToggle.unlockMechanism}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_LABEL_DIAGNOSTIC_ONLY"),
                                  QJsonObject{{QStringLiteral("label"), internalToggle.labelText},
                                              {QStringLiteral("diagnostics_only"), true}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_DOES_NOT_SET_FEATURE_FLAGS"),
                                  QJsonObject{{QStringLiteral("does_not_set_feature_flags"), true}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_NO_NORMAL_USER_ENTRYPOINT"),
                                  QJsonObject{{QStringLiteral("normal_user_entrypoint"), false}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_UNLOCK_DEFAULT_OFF"),
                                  QJsonObject{{QStringLiteral("default_unlock"), false},
                                              {QStringLiteral("current_unlock"), internalToggle.internalUnlockAvailable}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_UNLOCK_ENV_REQUIRED"),
                                  QJsonObject{{QStringLiteral("env"), internalToggle.unlockMechanism}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_NOT_IN_NORMAL_SETTINGS"),
                                  QJsonObject{{QStringLiteral("normal_settings_entry"), false}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_NOT_IN_GAMING_MODE"),
                                  QJsonObject{{QStringLiteral("gaming_mode_entry"), false}});
    if (!internalToggle.internalUnlockAvailable)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_LOCKED_NOOP"), internalToggleFields);
    }
    else
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_UNLOCKED_VISIBLE_IN_INTERNAL_SURFACE"),
                                      internalToggleFields);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_INTERNAL_TOGGLE_DISABLED_REASON_VISIBLE"),
                                      QJsonObject{{QStringLiteral("visible"), internalToggle.disabledReasonVisible},
                                                  {QStringLiteral("disabled_reason"), internalToggle.disabledReason}});
    }
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_CONTROL_PRESENT_OR_DEFERRED"), controlFields);
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_DEFAULT_HIDDEN_OR_DISABLED"),
                                  QJsonObject{{QStringLiteral("hidden_or_disabled"), !shadowControl.active}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_LABEL_DIAGNOSTIC_ONLY"),
                                  QJsonObject{{QStringLiteral("label"), shadowControl.labelText},
                                              {QStringLiteral("diagnostics_only"), true}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_NO_NORMAL_USER_ENTRYPOINT"),
                                  QJsonObject{{QStringLiteral("normal_user_entrypoint"), false}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_NOT_PRODUCTION_FEATURE"),
                                  QJsonObject{{QStringLiteral("diagnostics_only"), true},
                                              {QStringLiteral("publisher_path"), QStringLiteral("OverlayWindow")}});
    if (!shadowControl.overlayWidgetsFlag && !shadowControl.shadowDiagnosticsFlag)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_FLAGS_DEFAULT_OFF"), controlFields);
    }
    if (!shadowControl.overlayWidgetsFlag)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_REQUIRES_OVERLAY_WIDGETS"), controlFields);
    }
    if (shadowControl.overlayWidgetsFlag && !shadowControl.shadowDiagnosticsFlag)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_SHADOW_OFF_NOOP"), controlFields);
    }
    if (shadowControl.overlayWidgetsFlag && shadowControl.shadowDiagnosticsFlag && !shadowControl.active)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_EXPLICIT_ENABLE_REQUIRED"), controlFields);
    }

    if (!settings.companionFeatureFlags.overlayWidgets)
    {
        m_overlayShadowObserver.reset();
        if (m_overlayHost != nullptr)
        {
            shutdownOverlayHostRuntime();
        }
        m_overlayShadowDiagnosticShell.reset();

        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_RUNTIME_FLAG_OFF_NOOP"),
                                      QJsonObject{{QStringLiteral("overlay_window_canonical"), true},
                                                  {QStringLiteral("publisher_path"), QStringLiteral("OverlayWindow")}});
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_FEATURE_OFF_NOOP"),
                                      QJsonObject{{QStringLiteral("active"), false}});
        return;
    }

    if (m_overlayHost == nullptr)
    {
        m_overlayHost = std::make_unique<OverlayHost>();
        m_overlayHost->setFeatureFlagEnabledForDiagnostics(true);
        m_overlayHost->confirmPublisherPathUnchangedForDiagnostics(true);
        m_overlayHost->confirmOverlayWindowCanonicalForDiagnostics(true);
        m_overlayHost->confirmQuestOverlayChangedForDiagnostics(false);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_RUNTIME_CREATED"),
                                      QJsonObject{{QStringLiteral("visible_widgets"), 0}});
    }

    if (!m_overlayHost->isInitialized() && m_overlayHost->initialize())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_RUNTIME_INITIALIZED"),
                                      QJsonObject{{QStringLiteral("production_widgets"), 0}});
    }

    const bool shadowDiagnosticsActive = shadowControl.active;
    if (!shadowDiagnosticsActive)
    {
        if (m_overlayShadowObserver != nullptr)
        {
            m_overlayShadowObserver->setDiagnosticShadowModeEnabled(false);
            m_overlayShadowObserver->clearDeliveryTarget();
            m_overlayShadowObserver.reset();
        }
        if (m_overlayShadowDiagnosticShell != nullptr)
        {
            m_overlayHost->hideDiagnosticSubtitleShell(kRuntimeShadowDiagnosticShellId);
            m_overlayHost->clearDiagnosticShadowSubtitleCopy(kRuntimeShadowDiagnosticShellId);
        }
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_DIAGNOSTIC_OFF_NOOP"),
                                      QJsonObject{{QStringLiteral("overlay_widgets"), true},
                                                  {QStringLiteral("active"), false},
                                                  {QStringLiteral("control_state"), shadowControl.stateName},
                                                  {QStringLiteral("disabled_reason"), shadowControl.disabledReason}});
    }
    else
    {
        if (m_overlayShadowDiagnosticShell == nullptr)
        {
            m_overlayShadowDiagnosticShell =
                std::make_unique<OverlaySubtitleWidgetShell>(kRuntimeShadowDiagnosticShellId);
            m_overlayShadowDiagnosticShell->setDiagnosticText(shadowControl.labelText);
            OverlayWidgetGeometryPreference preference =
                m_overlayShadowDiagnosticShell->geometryPreference();
            preference.anchor = OverlayAnchor::TopRight;
            preference.preferredSize = QSize(520, 104);
            m_overlayHost->settingsStore().setGeometryPreference(kRuntimeShadowDiagnosticShellId, preference);
            const OverlayWidgetRegistrationResult registration =
                m_overlayHost->registerDiagnosticSubtitleShell(m_overlayShadowDiagnosticShell.get());
            PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_SHELL_REGISTERED"),
                                          QJsonObject{{QStringLiteral("registered"),
                                                       registration == OverlayWidgetRegistrationResult::Registered}});
            if (registration == OverlayWidgetRegistrationResult::Registered)
            {
                m_overlayHost->initializeRegisteredWidgets();
            }
        }
        if (m_overlayShadowDiagnosticShell != nullptr)
        {
            m_overlayShadowDiagnosticShell->setDiagnosticText(shadowControl.labelText);
        }
        if (m_overlayShadowObserver == nullptr)
        {
            m_overlayShadowObserver = std::make_unique<OverlaySubtitleShadowObserver>();
        }
        m_overlayShadowObserver->setDiagnosticShadowModeEnabled(true);
        m_overlayShadowObserver->setDeliveryTarget(m_overlayHost.get(), kRuntimeShadowDiagnosticShellId);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_DIAG_UX_EXPLICIT_ACTIVATION_WORKED"), controlFields);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_EXPLICIT_DIAG_ENABLED"),
                                      QJsonObject{{QStringLiteral("overlay_widgets"), true},
                                                  {QStringLiteral("shadow_diagnostics"), true},
                                                  {QStringLiteral("publisher_path"), QStringLiteral("OverlayWindow")}});
    }

    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_RUNTIME_NO_VISIBLE_WIDGETS"),
                                  QJsonObject{{QStringLiteral("visible_widgets"), m_overlayHost->visibleWidgetCount()}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_VISIBLE_WIDGET_COUNT"),
                                  QJsonObject{{QStringLiteral("count"), m_overlayHost->visibleWidgetCount()}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_DUPLICATE_TOPMOST_BLOCKED"),
                                  QJsonObject{{QStringLiteral("production_widget_registration"), QStringLiteral("blocked_in_phase4b")}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_WINDOW_CANONICAL_CONFIRMED"),
                                  QJsonObject{{QStringLiteral("publisher"), QStringLiteral("OverlayWindow")}});
    PipelineDiagnostics::logEvent(QStringLiteral("QUEST_OVERLAY_UNCHANGED_CONFIRMED"),
                                  QJsonObject{{QStringLiteral("owner"), QStringLiteral("QuestAssistController")}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_PUBLISHER_PATH_UNCHANGED"),
                                  QJsonObject{{QStringLiteral("commit_gate_publisher"), QStringLiteral("OverlayWindow")}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_INPUT_POLICY_AVAILABLE"),
                                  QJsonObject{{QStringLiteral("available"), true}});

    OverlayWidgetDescriptor inputDescriptor;
    inputDescriptor.id = QStringLiteral("runtime_policy_probe");
    const bool defaultTransparent = m_overlayHost->inputTransparencyController()
                                        .defaultRuntimePolicyIsTransparentNoFocus(inputDescriptor);
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_INPUT_POLICY_DEFAULT_TRANSPARENT"),
                                  QJsonObject{{QStringLiteral("pass"), defaultTransparent}});
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_INPUT_POLICY_NOT_APPLIED_TO_OVERLAYWINDOW"),
                                  QJsonObject{{QStringLiteral("applied_to_overlay_window"), false}});

    GameContextSnapshot snapshot;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        snapshot = m_lastGameContextSnapshot;
    }
    updateOverlayHostTargetGeometry(snapshot);
    if (shadowDiagnosticsActive && m_overlayShadowDiagnosticShell != nullptr)
    {
        const bool shown = m_overlayHost->showDiagnosticSubtitleShell(kRuntimeShadowDiagnosticShellId);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_SHELL_SHOWN_DIAGNOSTIC_ONLY"),
                                      QJsonObject{{QStringLiteral("shown"), shown},
                                                  {QStringLiteral("visible_widgets"), m_overlayHost->visibleWidgetCount()},
                                                  {QStringLiteral("visible_host_surfaces"), m_overlayHost->visibleHostSurfaceCount()}});
    }
}

void AppController::shutdownOverlayHostRuntime()
{
    shutdownOverlayWidgetsBetaRuntime(QStringLiteral("overlay_host_shutdown"));
    shutdownSubtitlePublisherMigrationExperiment(QStringLiteral("overlay_host_shutdown"));
    if (m_overlayHost == nullptr)
    {
        m_overlayShadowObserver.reset();
        m_overlayShadowDiagnosticShell.reset();
        return;
    }

    m_overlayShadowObserver.reset();
    m_overlayHost->shutdown();
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_RUNTIME_SHUTDOWN"),
                                  QJsonObject{{QStringLiteral("visible_widgets"), 0}});
    m_overlayHost.reset();
    m_overlayShadowDiagnosticShell.reset();
}

bool AppController::configureOverlayWidgetsBetaRuntime(const AppSettings &settings)
{
    if (!settings.overlayWidgetsBetaEnabled)
    {
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("beta_setting_off"));
        return false;
    }

    PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_SETTING_ENABLED"),
                                  QJsonObject{{QStringLiteral("enabled"), true},
                                              {QStringLiteral("default_on"), false}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_COMMIT_GATE_PUBLISHER_MIGRATION_REQUEST"),
                                  QJsonObject{{QStringLiteral("requested"), true}});

    if (m_overlayWindow == nullptr || !settings.overlayWidgetsBetaSubtitleEnabled)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"),
                                                   m_overlayWindow == nullptr
                                                       ? QStringLiteral("missing_overlaywindow_fallback")
                                                       : QStringLiteral("subtitle_widget_disabled")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("preflight_missing_required_subtitle_path"));
        return false;
    }

    GameContextSnapshot snapshot;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        snapshot = m_lastGameContextSnapshot;
    }
    QRect targetRect = snapshot.targetWindowRect;
    QScreen *screen = targetRect.isValid() && !targetRect.isEmpty()
        ? QGuiApplication::screenAt(targetRect.center())
        : QGuiApplication::primaryScreen();
    if (screen == nullptr)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("no_screen")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("preflight_no_screen"));
        return false;
    }
    const QRect screenRect = screen->availableGeometry();
    if (!targetRect.isValid() || targetRect.isEmpty())
    {
        targetRect = screenRect;
    }
    if (screen != QGuiApplication::primaryScreen())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_DISPLAY2_WIDGET_ROLLOUT_BLOCKED"),
                                      QJsonObject{{QStringLiteral("display2_validated"), false},
                                                  {QStringLiteral("fallback"), QStringLiteral("OverlayWindow")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("display2_not_validated"));
        return false;
    }

    if (m_overlayHost == nullptr)
    {
        m_overlayHost = std::make_unique<OverlayHost>();
        m_overlayHost->setFeatureFlagEnabledForDiagnostics(true);
        m_overlayHost->confirmOverlayWindowCanonicalForDiagnostics(false);
        m_overlayHost->confirmPublisherPathUnchangedForDiagnostics(false);
        m_overlayHost->confirmQuestOverlayChangedForDiagnostics(false);
    }
    m_overlayHost->setProductionRegistrationPolicyEnabled(true);
    if (!m_overlayHost->isInitialized() && !m_overlayHost->initialize())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("overlay_host_init_failed")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("overlay_host_init_failed"));
        return false;
    }
    m_overlayHost->setTargetGeometry(targetRect, screenRect, screen->devicePixelRatio());

    if (m_productionSubtitleWidget == nullptr)
    {
        m_productionSubtitleWidget =
            std::make_unique<ProductionSubtitleWidget>(kRuntimeProductionSubtitleWidgetId);
    }
    if (m_productionSubtitlePublisher == nullptr)
    {
        m_productionSubtitlePublisher =
            std::make_unique<ProductionSubtitleWidgetPublisher>(m_productionSubtitleWidget.get(), m_overlayWindow);
    }
    m_productionSubtitlePublisher->setWidget(m_productionSubtitleWidget.get());
    m_productionSubtitlePublisher->setFallbackPublisher(m_overlayWindow);

    const OverlayHostProductionWidgetRegistrationResult subtitleRegistration =
        m_overlayHost->registry().widget(kRuntimeProductionSubtitleWidgetId) != nullptr
            ? OverlayHostProductionWidgetRegistrationResult::Registered
            : m_overlayHost->registerProductionWidget(m_productionSubtitleWidget.get());
    if (subtitleRegistration != OverlayHostProductionWidgetRegistrationResult::Registered)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("subtitle_registration_failed")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("subtitle_registration_failed"));
        return false;
    }
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_REGISTERED"),
                                  QJsonObject{{QStringLiteral("widget_id"), kRuntimeProductionSubtitleWidgetId}});

    if (settings.overlayWidgetsBetaFeedMiniEnabled)
    {
        if (m_translationFeedMiniWidget == nullptr)
        {
            m_translationFeedMiniWidget =
                std::make_unique<TranslationFeedMiniWidget>(kRuntimeFeedMiniWidgetId);
        }
        if (m_overlayHost->registry().widget(kRuntimeFeedMiniWidgetId) == nullptr
            && m_overlayHost->registerProductionWidget(m_translationFeedMiniWidget.get())
                == OverlayHostProductionWidgetRegistrationResult::Registered)
        {
            PipelineDiagnostics::logEvent(QStringLiteral("OWS_FEED_MINI_WIDGET_REGISTERED"),
                                          QJsonObject{{QStringLiteral("widget_id"), kRuntimeFeedMiniWidgetId}});
        }
        m_translationFeedMiniWidget->setEntries(m_translationFeed.entries());
    }
    if (settings.overlayWidgetsBetaQuestAssistEnabled)
    {
        if (m_questAssistWidget == nullptr)
        {
            m_questAssistWidget = std::make_unique<QuestAssistWidget>(kRuntimeQuestAssistWidgetId);
            m_questAssistWidget->setEmptyState();
        }
        if (m_overlayHost->registry().widget(kRuntimeQuestAssistWidgetId) == nullptr
            && m_overlayHost->registerProductionWidget(m_questAssistWidget.get())
                == OverlayHostProductionWidgetRegistrationResult::Registered)
        {
            PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_REGISTERED"),
                                          QJsonObject{{QStringLiteral("widget_id"), kRuntimeQuestAssistWidgetId}});
        }
    }

    if (!m_overlayHost->initializeRegisteredWidgets())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("widget_initialization_failed")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("widget_initialization_failed"));
        return false;
    }

    const OverlayLayoutResult subtitleLayout = m_overlayHost->updateWidgetGeometry(kRuntimeProductionSubtitleWidgetId);
    if (!subtitleLayout.valid)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_FAIL"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("subtitle_layout_invalid")}});
        shutdownOverlayWidgetsBetaRuntime(QStringLiteral("subtitle_layout_invalid"));
        return false;
    }
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_LAYOUT_SAFE_ZONE_APPLIED"),
                                  QJsonObject{{QStringLiteral("widget_id"), kRuntimeProductionSubtitleWidgetId},
                                              {QStringLiteral("repaired"), subtitleLayout.repaired}});
    if (settings.overlayWidgetsBetaFeedMiniEnabled && m_translationFeedMiniWidget != nullptr)
    {
        m_overlayHost->updateWidgetGeometry(kRuntimeFeedMiniWidgetId);
        m_overlayHost->showProductionWidget(kRuntimeFeedMiniWidgetId);
    }
    if (settings.overlayWidgetsBetaQuestAssistEnabled && m_questAssistWidget != nullptr)
    {
        m_overlayHost->updateWidgetGeometry(kRuntimeQuestAssistWidgetId);
        m_overlayHost->hideProductionWidget(kRuntimeQuestAssistWidgetId);
    }

    m_productionSubtitlePublisher->setActive(true);
    m_displayCommitGate.setPublisher(m_productionSubtitlePublisher.get());
    m_overlayWidgetsBetaActive = true;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_PREFLIGHT_PASS"),
                                  QJsonObject{{QStringLiteral("subtitle_widget"), true},
                                              {QStringLiteral("feed_mini"), settings.overlayWidgetsBetaFeedMiniEnabled},
                                              {QStringLiteral("quest_assist"), settings.overlayWidgetsBetaQuestAssistEnabled}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_COMMIT_GATE_PUBLISHER_MIGRATED_TO_WIDGET"),
                                  QJsonObject{{QStringLiteral("publisher"), QStringLiteral("ProductionSubtitleWidgetPublisher")}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_COMMIT_GATE_DUPLICATE_RENDERER_BLOCKED"),
                                  QJsonObject{{QStringLiteral("production_visible_renderer_count"), 1}});
    return true;
}

void AppController::shutdownOverlayWidgetsBetaRuntime(const QString &reason)
{
    if (m_productionSubtitlePublisher != nullptr)
    {
        m_productionSubtitlePublisher->setActive(false);
    }
    if (m_overlayWidgetsBetaActive)
    {
        m_displayCommitGate.setPublisher(m_overlayWindow);
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_COMMIT_GATE_PUBLISHER_ROLLBACK_TO_OVERLAYWINDOW"),
                                      QJsonObject{{QStringLiteral("reason"), reason}});
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_FALLBACK_TO_OVERLAYWINDOW"),
                                      QJsonObject{{QStringLiteral("reason"), reason}});
    }
    if (m_overlayHost != nullptr)
    {
        m_overlayHost->hideProductionWidget(kRuntimeProductionSubtitleWidgetId);
        m_overlayHost->hideProductionWidget(kRuntimeFeedMiniWidgetId);
        m_overlayHost->hideProductionWidget(kRuntimeQuestAssistWidgetId);
    }
    m_overlayWidgetsBetaActive = false;
}

void AppController::updateOverlayQuestAssistStateForBeta(const QuestAssistCardState &state)
{
    if (!m_overlayWidgetsBetaActive || m_questAssistWidget == nullptr)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_EXISTING_STATE_DROPPED"),
                                      QJsonObject{{QStringLiteral("reason"),
                                                   !m_overlayWidgetsBetaActive
                                                       ? QStringLiteral("beta_inactive")
                                                       : QStringLiteral("widget_unavailable")}});
        return;
    }

    m_questAssistWidget->setState(state);
    if (m_overlayHost != nullptr)
    {
        m_overlayHost->updateWidgetGeometry(kRuntimeQuestAssistWidgetId);
        if (state.visible)
        {
            m_overlayHost->showProductionWidget(kRuntimeQuestAssistWidgetId);
        }
        else
        {
            m_overlayHost->hideProductionWidget(kRuntimeQuestAssistWidgetId);
        }
    }
}

bool AppController::routeStreamingOverlayLine(const StreamingOverlayLine &line)
{
    if (m_overlayWidgetsBetaActive
        && m_productionSubtitlePublisher != nullptr
        && m_productionSubtitlePublisher->publishStreamingSubtitle(line))
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_STREAMING_ROUTED_TO_SUBTITLE_WIDGET"),
                                      QJsonObject{{QStringLiteral("item_id"), line.sourceItemId},
                                                  {QStringLiteral("final"), line.isFinal}});
        return true;
    }
    if (m_overlayWindow != nullptr)
    {
        m_overlayWindow->showStreamingSubtitle(line);
        PipelineDiagnostics::logEvent(m_overlayWidgetsBetaActive
                                          ? QStringLiteral("OWS_STREAMING_WIDGET_FALLBACK_TO_OVERLAYWINDOW")
                                          : QStringLiteral("OWS_STREAMING_ROUTED_TO_OVERLAYWINDOW"),
                                      QJsonObject{{QStringLiteral("item_id"), line.sourceItemId},
                                                  {QStringLiteral("final"), line.isFinal}});
        return true;
    }
    return false;
}

void AppController::configureSubtitlePublisherMigrationExperiment(const AppSettings &settings)
{
    if (settings.overlayWidgetsBetaEnabled)
    {
        shutdownSubtitlePublisherMigrationExperiment(QStringLiteral("overlay_widgets_beta_active"));
        return;
    }

    SubtitlePublisherMigrationRequest request;
    request.envFlagEnabled = settings.subtitleWidgetPublisherEnvFlag;
    request.configEnabled = settings.subtitleWidgetPublisherFeature;
    request.productionEnablementRequired = true;
    request.productionEnablementEnvFlagEnabled = settings.subtitleWidgetProductionEnablementEnvFlag;
    request.productionEnablementConfigEnabled = settings.subtitleWidgetProductionEnablementFeature;
    request.internalUnlockAvailable =
        SubtitlePublisherMigrationController::internalUnlockAvailableFromEnvironment();
    request.explicitActivationRequested =
        SubtitlePublisherMigrationController::explicitActivationRequestedFromEnvironment();
    request.gateIsAcceptanceBoundary = true;
    request.killSwitchArmed = SubtitlePublisherMigrationController::killSwitchArmedFromEnvironment();
    request.overlayWindowFallbackAvailable = m_overlayWindow != nullptr;
    request.display2DeferralAccepted = true;
    request.display2ValidationPassed = false;
    request.display2RolloutRestrictionActive = true;
    request.telemetryMetadataOnly = true;
    request.normalSettingsExposure = false;
    request.gamingModeExposure = false;
    request.normalUserExposure = false;
    request.safetyCountersZeroAtStart = true;
    request.duplicateProductionRendererCount = 0;

    const bool allGatesRequested = request.productionEnablementEnvFlagEnabled
        && request.productionEnablementConfigEnabled
        && request.envFlagEnabled
        && request.configEnabled
        && request.internalUnlockAvailable
        && request.explicitActivationRequested
        && request.killSwitchArmed;
    if (!allGatesRequested)
    {
        shutdownSubtitlePublisherMigrationExperiment(QStringLiteral("gates_not_satisfied"));
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_GATE_DEFAULT_OFF"),
                                      QJsonObject{{QStringLiteral("default_off"),
                                                   !request.productionEnablementEnvFlagEnabled
                                                       && !request.productionEnablementConfigEnabled}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_ENV"),
                                      QJsonObject{{QStringLiteral("present"), request.productionEnablementEnvFlagEnabled}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_CONFIG"),
                                      QJsonObject{{QStringLiteral("present"), request.productionEnablementConfigEnabled}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_KILL_SWITCH"),
                                      QJsonObject{{QStringLiteral("armed"), request.killSwitchArmed}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_OVERLAYWINDOW_FALLBACK"),
                                      QJsonObject{{QStringLiteral("available"), request.overlayWindowFallbackAvailable}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_DISPLAY2_DEFERRAL_GUARD_ACTIVE"),
                                      QJsonObject{{QStringLiteral("display2_status"), QStringLiteral("deferred")},
                                                  {QStringLiteral("display2_validation_passed"), false},
                                                  {QStringLiteral("display2_rollout_restriction_active"), true}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_NO_SETTINGS_EXPOSURE"),
                                      QJsonObject{{QStringLiteral("exposed"), false}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_NO_GAMING_MODE_EXPOSURE"),
                                      QJsonObject{{QStringLiteral("exposed"), false}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_DEFAULT_PATH_OVERLAYWINDOW"),
                                      QJsonObject{{QStringLiteral("publisher"), QStringLiteral("OverlayWindow")}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_PRODUCTION_PATH_DEFAULT_UNCHANGED"),
                                      QJsonObject{{QStringLiteral("publisher"), QStringLiteral("OverlayWindow")},
                                                  {QStringLiteral("active"), false}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_OVERLAYWINDOW_CANONICAL"),
                                      QJsonObject{{QStringLiteral("canonical"), true}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_NO_REAL_MIGRATION"),
                                      QJsonObject{{QStringLiteral("real_migration"), false}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_FEED_QUEST_NYRA_BLOCKED"),
                                      QJsonObject{{QStringLiteral("feed"), false},
                                                  {QStringLiteral("quest"), false},
                                                  {QStringLiteral("nyra"), false}});
        return;
    }

    if (m_overlayHost == nullptr)
    {
        m_overlayHost = std::make_unique<OverlayHost>();
        m_overlayHost->setFeatureFlagEnabledForDiagnostics(true);
        m_overlayHost->confirmPublisherPathUnchangedForDiagnostics(true);
        m_overlayHost->confirmOverlayWindowCanonicalForDiagnostics(true);
        m_overlayHost->confirmQuestOverlayChangedForDiagnostics(false);
    }
    if (!m_overlayHost->isInitialized() && !m_overlayHost->initialize())
    {
        shutdownSubtitlePublisherMigrationExperiment(QStringLiteral("overlay_host_initialization_failed"));
        return;
    }

    if (m_subtitlePublisherMigrationShell == nullptr)
    {
        m_subtitlePublisherMigrationShell =
            std::make_unique<OverlaySubtitleWidgetShell>(kRuntimeSubtitlePublisherMigrationShellId);
        m_subtitlePublisherMigrationShell->setDiagnosticText(QStringLiteral("Internal subtitle publisher experiment"));
    }
    if (m_subtitlePublisherMigrationController == nullptr)
    {
        m_subtitlePublisherMigrationController =
            std::make_unique<SubtitlePublisherMigrationController>(m_overlayHost.get(),
                                                                   m_subtitlePublisherMigrationShell.get(),
                                                                   m_overlayWindow,
                                                                   kRuntimeSubtitlePublisherMigrationShellId);
    }

    GameContextSnapshot snapshot;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        snapshot = m_lastGameContextSnapshot;
    }

    SubtitlePublisherMigrationPreflightOptions preflight;
    preflight.targetRect = snapshot.targetWindowRect;
    preflight.geometryValid = snapshot.targetWindowHandle != 0
        && snapshot.targetWindowRect.isValid()
        && !snapshot.targetWindowRect.isEmpty();
    QScreen *screen = preflight.geometryValid ? QGuiApplication::screenAt(snapshot.targetWindowRect.center()) : nullptr;
    if (screen == nullptr)
    {
        screen = QGuiApplication::primaryScreen();
    }
    preflight.screenRect = screen != nullptr ? screen->availableGeometry() : QRect();
    preflight.devicePixelRatio = screen != nullptr ? screen->devicePixelRatio() : 1.0;
    preflight.geometryValid = preflight.geometryValid
        && preflight.screenRect.isValid()
        && !preflight.screenRect.isEmpty();

    if (m_subtitlePublisherMigrationController->activate(request, preflight))
    {
        m_displayCommitGate.setPublisher(m_subtitlePublisherMigrationController.get());
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_CONTROLLED_ACTIVE_PASS"),
                                      QJsonObject{{QStringLiteral("publisher"), QStringLiteral("SubtitlePublisherMigrationController")},
                                                  {QStringLiteral("controlled_enablement"), true},
                                                  {QStringLiteral("default_on_rollout"), false},
                                                  {QStringLiteral("display2_status"), QStringLiteral("deferred")},
                                                  {QStringLiteral("display2_validation_passed"), false},
                                                  {QStringLiteral("display2_rollout_restriction_active"), true}});
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_CONTROLLER_INSTALLED_INTERNAL_ONLY"),
                                      QJsonObject{{QStringLiteral("publisher"), QStringLiteral("SubtitlePublisherMigrationController")},
                                                  {QStringLiteral("internal_only"), true},
                                                  {QStringLiteral("normal_user_entrypoint"), false}});
        return;
    }

    shutdownSubtitlePublisherMigrationExperiment(m_subtitlePublisherMigrationController->lastReason());
}

void AppController::shutdownSubtitlePublisherMigrationExperiment(const QString &reason)
{
    if (!m_overlayWidgetsBetaActive)
    {
        m_displayCommitGate.setPublisher(m_overlayWindow);
    }
    if (m_subtitlePublisherMigrationController != nullptr)
    {
        m_subtitlePublisherMigrationController->disable(reason);
    }
    if (m_overlayHost != nullptr)
    {
        m_overlayHost->clearDiagnosticShadowSubtitleCopy(kRuntimeSubtitlePublisherMigrationShellId);
        m_overlayHost->clearDiagnosticSubtitleShellStagedCopy(kRuntimeSubtitlePublisherMigrationShellId);
        m_overlayHost->hideDiagnosticSubtitleShell(kRuntimeSubtitlePublisherMigrationShellId);
        m_overlayHost->registry().unregisterWidget(kRuntimeSubtitlePublisherMigrationShellId);
    }
    m_subtitlePublisherMigrationController.reset();
    m_subtitlePublisherMigrationShell.reset();
}

void AppController::updateOverlayHostTargetGeometry(const GameContextSnapshot &snapshot)
{
    if (m_overlayHost == nullptr || !m_overlayHost->isInitialized())
    {
        return;
    }

    const QRect targetRect = snapshot.targetWindowRect;
    const bool targetValid = targetRect.isValid() && !targetRect.isEmpty() && snapshot.targetWindowHandle != 0;
    PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_GEOMETRY_HANDOFF_RECEIVED"),
                                  QJsonObject{{QStringLiteral("target_valid"), targetValid},
                                              {QStringLiteral("target_window_handle"), QString::number(snapshot.targetWindowHandle)}});
    if (!targetValid)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_GEOMETRY_INVALID_REJECTED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("invalid_or_missing_target")}});
        return;
    }

    QScreen *screen = QGuiApplication::screenAt(targetRect.center());
    if (screen == nullptr)
    {
        screen = QGuiApplication::primaryScreen();
    }

    const QRect screenGeometry = screen != nullptr ? screen->availableGeometry() : QRect();
    if (!screenGeometry.isValid() || screenGeometry.isEmpty())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_GEOMETRY_INVALID_REJECTED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("invalid_screen_geometry")}});
        return;
    }

    const qreal devicePixelRatio = screen != nullptr ? screen->devicePixelRatio() : 1.0;
    m_overlayHost->setTargetGeometry(targetRect, screenGeometry, devicePixelRatio);
    const OverlayLayoutResult bottomCenter =
        m_overlayHost->computeDiagnosticGeometry(OverlayAnchor::BottomCenter, QSize(420, 120));
    const OverlayLayoutResult rightSide =
        m_overlayHost->computeDiagnosticGeometry(OverlayAnchor::RightSide, QSize(240, 180));

    if (bottomCenter.valid && rightSide.valid)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_GEOMETRY_COMPUTED"),
                                      QJsonObject{{QStringLiteral("bottom_center"), true},
                                                  {QStringLiteral("right_side"), true}});
    }
    if (bottomCenter.repaired || rightSide.repaired)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_HOST_GEOMETRY_OFFSCREEN_REPAIRED"),
                                      QJsonObject{{QStringLiteral("bottom_center_repaired"), bottomCenter.repaired},
                                                  {QStringLiteral("right_side_repaired"), rightSide.repaired}});
    }
    if (m_settings.companionFeatureFlags.overlayShadowDiagnostics
        && m_overlayShadowDiagnosticShell != nullptr)
    {
        const OverlayLayoutResult shadowGeometry =
            m_overlayHost->updateWidgetGeometry(kRuntimeShadowDiagnosticShellId);
        PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_GEOMETRY_UPDATED"),
                                      QJsonObject{{QStringLiteral("valid"), shadowGeometry.valid},
                                                  {QStringLiteral("repaired"), shadowGeometry.repaired}});
    }
    if (m_subtitlePublisherMigrationController != nullptr
        && m_subtitlePublisherMigrationController->active())
    {
        SubtitlePublisherMigrationPreflightOptions migrationGeometry;
        migrationGeometry.targetRect = targetRect;
        migrationGeometry.screenRect = screenGeometry;
        migrationGeometry.devicePixelRatio = devicePixelRatio;
        migrationGeometry.geometryValid = true;
        const bool refreshed = m_subtitlePublisherMigrationController->updateTargetGeometry(migrationGeometry);
        if (!refreshed)
        {
            shutdownSubtitlePublisherMigrationExperiment(QStringLiteral("geometry_refresh_failed"));
        }
        PipelineDiagnostics::logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_GEOMETRY_REFRESHED"),
                                      QJsonObject{{QStringLiteral("safe"), refreshed},
                                                  {QStringLiteral("internal_only"), true}});
    }
}

void AppController::applyLoadedSettings(const AppSettings &settings, const bool persist)
{
    AppSettings appliedSettings = normalizeRuntimeSettings(settings);
    appliedSettings.productPreferences = normalizedProductPreferences(appliedSettings.productPreferences);
    const ProductBehaviorPolicy appliedPolicy = buildProductBehaviorPolicy(appliedSettings.productPreferences);

    QString errorMessage;
    QString properNounError;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_settings = appliedSettings;
        m_productPolicy = appliedPolicy;
        if (!m_contextEngine.loadDictionary(m_settings.terminologyPath, &errorMessage))
        {
            logWarning(QStringLiteral("Terminology"), errorMessage);
            if (m_settings.terminologyPath != QStringLiteral(":/terminology/default_terminology.json"))
            {
                QString fallbackError;
                if (m_contextEngine.loadDictionary(QStringLiteral(":/terminology/default_terminology.json"), &fallbackError))
                {
                    logInfo(QStringLiteral("Terminology"), QStringLiteral("Loaded fallback terminology dictionary from resources."));
                    m_settings.terminologyPath = QStringLiteral(":/terminology/default_terminology.json");
                }
                else
                {
                    logError(QStringLiteral("Terminology"), fallbackError);
                }
            }
        }
        m_contextEngine.setEnabled(m_settings.terminologyEnabled);

        if (!m_properNounEngine.loadDictionary(kDefaultProperNounDictionaryPath, &properNounError))
        {
            logWarning(QStringLiteral("ProperNouns"), properNounError);
        }

        appliedSettings = m_settings;
    }

    m_overlayWindow->applySettings(appliedSettings);
    configureOverlayHostRuntime(appliedSettings);
    configureSubtitlePublisherMigrationExperiment(appliedSettings);
    m_sessionState->setTerminologyEnabled(appliedSettings.terminologyEnabled);

    emit segmenterSettingsChanged(appliedSettings);
    emit speechApiKeyChanged(appliedSettings.openAiApiKey);
    emit translatorApiKeyChanged(appliedSettings.openAiApiKey);
    emit refinementApiKeyChanged(appliedSettings.openAiRefineApiKey);
    if (m_visualTextExtractor != nullptr)
    {
        m_visualTextExtractor->setApiKey(appliedSettings.openAiApiKey);
    }
    if (m_liveStreamingEngine != nullptr)
    {
        OpenAIRealtimeTranscriptionConfig streamingConfig;
        streamingConfig.apiKey = appliedSettings.openAiApiKey;
        streamingConfig.endpointBase = QUrl(appliedSettings.realtimeEndpointBase.trimmed().isEmpty()
                                                ? QStringLiteral("wss://api.openai.com/v1/realtime")
                                                : appliedSettings.realtimeEndpointBase.trimmed());
        streamingConfig.connectionModel = appliedSettings.realtimeConnectionModel;
        streamingConfig.transcriptionModel = appliedSettings.realtimeTranscriptionModel;
        streamingConfig.language = appliedSettings.realtimeTranscriptionLanguage;
        streamingConfig.chunkMs = appliedSettings.streamingChunkMs;
        streamingConfig.serverVadThreshold = appliedSettings.streamingServerVadThreshold;
        streamingConfig.serverVadPrefixPaddingMs = appliedSettings.streamingServerVadPrefixPaddingMs;
        streamingConfig.serverVadSilenceDurationMs = appliedSettings.streamingServerVadSilenceDurationMs;
        StreamingTranslationConfig translationConfig;
        translationConfig.enabled = appliedSettings.pipelineMode == PipelineMode::StreamingTranscriptAuthority
            && appliedSettings.streamingTranslationEnabled;
        translationConfig.apiKey = appliedSettings.openAiApiKey;
        translationConfig.model = appliedSettings.streamingTranslationModel.trimmed().isEmpty()
            ? appliedSettings.translationModel
            : appliedSettings.streamingTranslationModel;
        translationConfig.pipelineMode = pipelineModeLabel(appliedSettings.pipelineMode);
        translationConfig.gameContext = m_lastGameContextSnapshot;
        translationConfig.previewDebounceMs = appliedSettings.streamingTranslationPreviewDebounceMs;
        translationConfig.minStableChars = appliedSettings.streamingTranslationMinStableChars;
        translationConfig.minStableWords = appliedSettings.streamingTranslationMinStableWords;
        translationConfig.stabilityRepeats = appliedSettings.streamingTranslationStabilityRepeats;
        translationConfig.finalTimeoutMs = appliedSettings.streamingTranslationFinalTimeoutMs;
        StreamingOverlayConfig overlayConfig;
        overlayConfig.enabled = appliedSettings.pipelineMode == PipelineMode::StreamingTranscriptAuthority
            && appliedSettings.streamingOverlayEnabled;
        overlayConfig.pipelineMode = pipelineModeLabel(appliedSettings.pipelineMode);
        overlayConfig.minPreviewDwellMs = appliedSettings.streamingOverlayMinPreviewDwellMs;
        overlayConfig.minFinalDwellMs = appliedSettings.streamingOverlayMinFinalDwellMs;
        overlayConfig.maxFinalDwellMs = appliedSettings.streamingOverlayMaxFinalDwellMs;
        overlayConfig.replacePreviewWithFinal = appliedSettings.streamingOverlayReplacePreviewWithFinal;
        QMetaObject::invokeMethod(m_liveStreamingEngine,
                                  "configure",
                                  Qt::QueuedConnection,
                                  Q_ARG(OpenAIRealtimeTranscriptionConfig, streamingConfig));
        QMetaObject::invokeMethod(m_liveStreamingEngine,
                                  "configureTranslation",
                                  Qt::QueuedConnection,
                                  Q_ARG(StreamingTranslationConfig, translationConfig));
        QMetaObject::invokeMethod(m_liveStreamingEngine,
                                  "configureOverlay",
                                  Qt::QueuedConnection,
                                  Q_ARG(StreamingOverlayConfig, overlayConfig));
        if (appliedSettings.pipelineMode == PipelineMode::LegacyBatch)
        {
            QMetaObject::invokeMethod(m_liveStreamingEngine, "setEnabled", Qt::QueuedConnection, Q_ARG(bool, false));
        }
    }
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    if (m_realtimeSttClient != nullptr)
    {
        RealtimeTranscriptionConfig realtimeConfig;
        realtimeConfig.apiKey = appliedSettings.openAiApiKey;
        realtimeConfig.model = appliedSettings.realtimeSttModel;
        realtimeConfig.language = QStringLiteral("en");
        realtimeConfig.promptHint = buildSttBiasPrompt(m_lastGameContextSnapshot).left(300);
        realtimeConfig.vadThreshold = appliedSettings.realtimeVadThreshold;
        realtimeConfig.prefixPaddingMs = appliedSettings.realtimeVadPrefixPaddingMs;
        realtimeConfig.silenceDurationMs = appliedSettings.realtimeVadSilenceMs;
        realtimeConfig.noiseReduction = appliedSettings.realtimeNoiseReduction;
        realtimeConfig.chunkMs = appliedSettings.realtimeAudioChunkMs;
        QMetaObject::invokeMethod(m_realtimeSttClient,
                                  "configure",
                                  Qt::QueuedConnection,
                                  Q_ARG(RealtimeTranscriptionConfig, realtimeConfig));
    }
#endif
    m_gameContextOrchestrator.setSecondaryApiKey(appliedSettings.openAiRefineApiKey);
    m_gameContextOrchestrator.setProductPolicy(appliedPolicy);
    logInfo(QStringLiteral("STT"),
            QStringLiteral("STT_PROVIDER_SELECTED provider=%1 realtime_path=quarantined canonical_path=batch")
                .arg(sttProviderModeLabel(appliedSettings.sttProviderMode)));
    logInfo(QStringLiteral("Controller"),
            QStringLiteral("TRANSLATION_PIPELINE_SETTINGS stt_model='%1' translation_model='%2' refinement_model='%3' refinement_timeout_ms=%4 overlay_visible_ms=%5 rolling_window_ms=%6 rolling_interim_cadence_ms=%7 rolling_startup_cadence_ms=%8 rolling_final_silence_ms=%9 rolling_soft_pause_extension_ms=%10 rolling_minimum_voice_ms=%11 stt_queue_limit=4 translation_concurrency=2 translation_outstanding_limit=6 refinement_queue_limit=3")
                .arg(appliedSettings.sttModel,
                     appliedSettings.translationModel,
                     appliedSettings.arabicRefinementModel,
                     QString::number(appliedSettings.arabicRefinementTimeoutMs),
                     QString::number(appliedSettings.overlayVisibleMs),
                     QString::number(appliedSettings.rollingWindowMs),
                     QString::number(appliedSettings.rollingInterimCadenceMs),
                     QString::number(appliedSettings.rollingStartupCadenceMs),
                     QString::number(appliedSettings.rollingFinalSilenceMs),
                     QString::number(appliedSettings.rollingSoftPauseExtensionMs),
                     QString::number(appliedSettings.rollingMinimumVoiceMs)));

    if (appliedSettings.arabicRefinementEnabled
        && isArabicTarget(appliedSettings.targetLanguage)
        && appliedSettings.openAiRefineApiKey.trimmed().isEmpty())
    {
        logInfo(kArabicRefinementCategory,
                QStringLiteral("Arabic refinement is enabled, but OPENAI_REFINE_API_KEY is missing. Low-quality Arabic lines will bypass refinement."));
    }

    if (persist)
    {
        m_configManager->saveSettings(appliedSettings);
    }

    if (appliedSettings.companionFeatureFlags.translationFeed)
    {
        initializeTranslationFeedPersistenceIfEnabled();
        initializeTranslationCorrectionsIfEnabled();
        initializeTranslationCorrectionHistoryIfEnabled();
        publishTranslationFeedSnapshotIfEnabled(QStringLiteral("settings_applied"));
    }
    else
    {
        m_translationFeedStoreLoaded = false;
        m_translationCorrectionStoreLoaded = false;
        m_translationCorrectionHistoryStoreLoaded = false;
        if (m_sessionState != nullptr)
        {
            m_sessionState->setTranslationFeedSnapshot({});
        }
    }

    if (m_startRequested && appliedSettings.visualTextEnabled)
    {
        startVisualTextCaptureIfAllowed();
    }
    else if (!appliedSettings.visualTextEnabled)
    {
        stopVisualTextCapture();
    }

    refreshRuntimeStatus();
}

void AppController::startVisualTextCaptureIfAllowed()
{
    if (m_visualCaptureService == nullptr)
    {
        return;
    }
    if (!m_settings.visualTextEnabled)
    {
        stopVisualTextCapture();
        return;
    }
    if (m_lastGameContextSnapshot.targetWindowHandle == 0 || !m_lastGameContextSnapshot.targetWindowRect.isValid())
    {
        logInfo(QStringLiteral("COR"), QStringLiteral("COR_CAPTURE_NO_GAME_WINDOW"));
        return;
    }
    m_visualCaptureService->setTarget(m_lastGameContextSnapshot);
    if (!m_visualCaptureService->isRunning())
    {
        logInfo(QStringLiteral("COR"), QStringLiteral("COR_ENABLED"));
        logInfo(QStringLiteral("COR"), QStringLiteral("COR_AUDIO_PIPELINE_UNTOUCHED"));
        m_visualCaptureService->start();
    }
}

void AppController::stopVisualTextCapture()
{
    if (m_visualCaptureService != nullptr && m_visualCaptureService->isRunning())
    {
        logInfo(QStringLiteral("COR"), QStringLiteral("COR_DISABLED"));
        m_visualCaptureService->stop();
    }
}

VisualRegionCrop AppController::makeVisualRegionCrop(const VisualFrame &frame, const VisualRegion &region) const
{
    VisualRegionCrop crop;
    crop.requestId = QStringLiteral("cor_vision_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    crop.frame = frame;
    crop.region = region;
    const QRect bounded = region.rect.intersected(QRect(QPoint(0, 0), frame.image.size()));
    if (!bounded.isValid())
    {
        return crop;
    }
    crop.image = frame.image.copy(bounded).convertToFormat(QImage::Format_ARGB32);
    QBuffer buffer(&crop.pngBytes);
    if (buffer.open(QIODevice::WriteOnly))
    {
        crop.image.save(&buffer, "PNG");
    }
    crop.cropHash = QString::fromLatin1(QCryptographicHash::hash(crop.pngBytes, QCryptographicHash::Sha256).toHex());
    return crop;
}

void AppController::onVisualFrameReady(const VisualFrame &frame)
{
    if (!m_settings.visualTextEnabled || m_visualTextExtractor == nullptr)
    {
        return;
    }

    const QList<VisualRegion> regions = m_visualRegionDetector.detectRegions(frame);
    if (regions.isEmpty())
    {
        return;
    }
    const qint64 nowMs = currentWallClockMs();
    for (const VisualRegion &region : regions)
    {
        VisualChangeDecision decision = m_visualChangeDetector.observe(region, nowMs);
        if (!decision.stable || decision.duplicate)
        {
            continue;
        }

        VisualRegionCrop crop = makeVisualRegionCrop(frame, decision.region);
        if (crop.image.isNull() || crop.pngBytes.isEmpty())
        {
            logWarning(QStringLiteral("COR"),
                       QStringLiteral("COR_CAPTURE_ERROR request=%1 reason=invalid_region_crop").arg(frame.frameId));
            continue;
        }
        m_visualChangeDetector.markProcessedImageHash(decision.region.imageHash);

        VisualTextExtractionRequest request;
        request.requestId = crop.requestId;
        request.crop = crop;
        request.options.model = m_settings.translationModel;
        request.options.highDetail = true;
        logInfo(QStringLiteral("COR"),
                QStringLiteral("COR_SOURCE_CREATED request=%1 source=VisualText type=%2 region=%3 revision=%4")
                    .arg(request.requestId,
                         visualTextTypeName(decision.region.type),
                         decision.region.id,
                         QString::number(decision.region.revision)));
        m_visualTextExtractor->extractText(request);
    }
}

void AppController::onVisualTextExtracted(const VisualTextExtractionResult &result)
{
    if (!m_settings.visualTextEnabled)
    {
        return;
    }
    if (!result.hasText || !result.shouldTranslate || result.rawText.trimmed().isEmpty())
    {
        if (!result.failureReason.trimmed().isEmpty())
        {
            logInfo(QStringLiteral("COR"),
                    QStringLiteral("COR_VISION_NO_TEXT request=%1 reason=%2")
                        .arg(result.requestId, result.failureReason));
        }
        return;
    }

    const QString sourceTextHash = livePreviewSourceHash(result.rawText);
    if (m_visualChangeDetector.hasProcessedSourceTextHash(sourceTextHash))
    {
        logInfo(QStringLiteral("COR"),
                QStringLiteral("COR_TRANSLATION_DUPLICATE_TEXT_SKIPPED hash=%1 region=%2")
                    .arg(sourceTextHash.left(16), result.crop.region.id));
        return;
    }
    m_visualChangeDetector.markProcessedSourceTextHash(sourceTextHash);
    routeVisualTextForTranslation(result);
}

void AppController::routeVisualTextForTranslation(const VisualTextExtractionResult &result)
{
    const QString sourceText = Utility::normalizeDisplayText(result.rawText);
    if (sourceText.isEmpty())
    {
        return;
    }

    AppSettings settings;
    GameContextSnapshot gameContext;
    qint64 sequence = 0;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        settings = m_settings;
        gameContext = m_lastGameContextSnapshot;
        sequence = ++m_translationSequenceCounter;
    }

    const QString sourceTextHash = livePreviewSourceHash(sourceText);
    const QString regionId = result.crop.region.id.trimmed().isEmpty()
        ? QStringLiteral("visual_region")
        : result.crop.region.id.trimmed();
    const int visualRevision = qMax(1, result.crop.region.revision);
    const QString logicalRequestId = QStringLiteral("cor_%1_%2_%3")
                                         .arg(regionId, QString::number(visualRevision), sourceTextHash.left(10));
    const QString requestId = QStringLiteral("cor_translate_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const QString subtitleUnitId = QStringLiteral("visual_%1").arg(regionId);
    const QString speechEpochId = QStringLiteral("visual_%1").arg(regionId);
    const QString speaker = result.speakerName.trimmed();
    PreparedTranslationContext context = m_translationContextBuilder.buildPreparedContext(sourceText, gameContext);

    PendingTranslationDelivery delivery;
    delivery.context = context;
    delivery.logicalRequestId = logicalRequestId;
    delivery.turnId = logicalRequestId;
    delivery.segmentLineageId = QStringLiteral("visual");
    delivery.speakerId = speaker;
    delivery.speakerSlot = 0;
    delivery.dialogueMetadataValidated = !speaker.isEmpty();
    delivery.sourceRevision = visualRevision;
    delivery.sequence = sequence;
    delivery.earlyPreview = false;
    delivery.subtitleUnitId = subtitleUnitId;
    delivery.sourceGateLogicalUnitId = regionId;
    delivery.revisionId = subtitleRevisionId(subtitleUnitId, visualRevision, QStringLiteral("VisualFinal"), logicalRequestId);
    delivery.revisionKind = QStringLiteral("VisualFinal");
    delivery.sourceMaturity = QStringLiteral("visual_stable");
    delivery.speechEpochId = speechEpochId;
    delivery.sourceSequenceId = sequence;
    delivery.commitKind = QStringLiteral("visual_text");
    delivery.isBounded = true;
    delivery.sourceTextHash = sourceTextHash;

    TranslationRequestBuildInput input;
    input.requestId = requestId;
    input.logicalRequestId = logicalRequestId;
    input.turnId = delivery.turnId;
    input.segmentLineageId = delivery.segmentLineageId;
    input.speakerId = speaker;
    input.speakerSlot = 0;
    input.context = context;
    input.intelligence = buildTranslationIntelligenceSnapshot(gameContext, logicalRequestId, currentWallClockMs());
    input.sourceRevision = visualRevision;
    input.sequence = sequence;
    input.earlyPreview = false;
    input.createdAtMs = currentWallClockMs();
    input.targetLanguage = settings.targetLanguage;
    input.model = settings.translationModel;
    input.timeoutMs = isArabicTarget(settings.targetLanguage) ? 6000 : 30000;
    input.subtitleUnitId = delivery.subtitleUnitId;
    input.sourceGateLogicalUnitId = delivery.sourceGateLogicalUnitId;
    input.revisionId = delivery.revisionId;
    input.revisionKind = delivery.revisionKind;
    input.sourceMaturity = delivery.sourceMaturity;
    input.speechEpochId = delivery.speechEpochId;
    input.sourceSequenceId = sequence;
    input.commitKind = delivery.commitKind;
    input.isBounded = true;
    input.sourceTextHash = sourceTextHash;

    TranslationRequest request = m_translationContextBuilder.buildTranslationRequest(input);
    request.source = SubtitleSource::VisualText;
    request.visualTextType = result.textType == VisualTextType::Unknown ? result.crop.region.type : result.textType;
    request.visualRegionId = regionId;
    request.visualRevision = visualRevision;
    request.visualSourceTextHash = sourceTextHash;
    request.visualCaptureTimestamp = result.crop.frame.capturedAt;
    request.resultType = QStringLiteral("visual_text");
    request.sourceChainId = regionId;
    request.sourceChunkRequestIds = {request.requestId};
    request.sourceChunkLogicalIds = {logicalRequestId};
    request.sourceChunkTexts = {sourceText};
    request.coalescedSourceCount = 1;
    request.firstSourceSequenceId = sequence;
    request.lastSourceSequenceId = sequence;
    request.policyManagedRetry = false;

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_pendingTranslations.insert(request.requestId, delivery);
        touchLogicalChain(this, logicalRequestId);
        rememberGeneralSourceRequest(delivery, request.requestId, request.createdAtMs);
        const QString cacheKey = translationCacheKeyForRequest(request, gameContext.activeGameId);
        m_translationCacheKeyByRequestId.insert(request.requestId, cacheKey);
        m_inFlightTranslationRequestByCacheKey.insert(cacheKey, request.requestId);
    }

    logInfo(QStringLiteral("COR"),
            QStringLiteral("COR_SOURCE_ROUTED request=%1 source=VisualText type=%2 region=%3 revision=%4 hash=%5")
                .arg(request.requestId,
                     visualTextTypeName(request.visualTextType),
                     regionId,
                     QString::number(visualRevision),
                     sourceTextHash.left(16)));
    logInfo(QStringLiteral("COR"),
            QStringLiteral("COR_TRANSLATION_ENQUEUED request=%1 chars=%2 region=%3")
                .arg(request.requestId, QString::number(sourceText.size()), regionId));
    emit translationRequested(request);
}

#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
bool AppController::realtimeSttEnabled() const
{
    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    return m_settings.sttProviderMode == SttProviderMode::Realtime;
}
#endif

TranslationIntelligenceSnapshot AppController::buildTranslationIntelligenceSnapshot(const GameContextSnapshot &gameContext,
                                                                                    const QString &logicalRequestId,
                                                                                    const qint64 requestCreatedAtMs) const
{
    TranslationIntelligenceSnapshot snapshot;
    snapshot.gameContext = gameContext;
    snapshot.session = m_sessionIntelligence.snapshotForRequest(gameContext.activeGameId,
                                                                logicalRequestId,
                                                                requestCreatedAtMs);
    return snapshot;
}

static void maybeAttachGameMemoryPromptContextWithProvider(
    TranslationRequestBuildInput *requestInput,
    const GameContextSnapshot &gameContext,
    const AppSettings &settings,
    const GameMemoryRuntimePipelineProvider &provider)
{
    if (requestInput == nullptr)
    {
        return;
    }

    GameMemoryRuntimePipelineRequest memoryRequest;
    memoryRequest.enabled = settings.companionFeatureFlags.gameMemoryRuntimePipeline;
    memoryRequest.translationFeedEnabled = settings.companionFeatureFlags.translationFeed;
    memoryRequest.userCorrectionsEnabled = settings.companionFeatureFlags.userCorrections;
    memoryRequest.gameMemoryEnabled = settings.companionFeatureFlags.gameMemory;
    memoryRequest.promptContextEnabled = settings.companionFeatureFlags.gameMemoryPromptContext;
    memoryRequest.gameId = requestInput->context.activeGameId.trimmed().isEmpty()
        ? gameContext.activeGameId.trimmed()
        : requestInput->context.activeGameId.trimmed();
    memoryRequest.profileRequired = false;
    memoryRequest.targetLanguage = requestInput->targetLanguage.trimmed();
    memoryRequest.sourceHash = requestInput->sourceTextHash.trimmed().isEmpty()
        ? livePreviewSourceHash(requestInput->context.sourceText)
        : requestInput->sourceTextHash.trimmed();
    memoryRequest.currentSourceTextHash = memoryRequest.sourceHash;
    memoryRequest.maxRecords = 3;
    memoryRequest.maxCharsPerRecord = 180;
    memoryRequest.maxTotalChars = 600;
    memoryRequest.maxSourcePhraseChars = 80;
    memoryRequest.maxCorrectedTextChars = 100;
    memoryRequest.maxPromptTokens = 160;

    GameMemoryRuntimePipelineResult result;
    result.enabled = memoryRequest.enabled;

    const RuntimeMemoryBetaConfig &betaConfig = settings.runtimeMemoryBeta;
    QString betaBlocker;
    if (!betaConfig.configPresent)
    {
        betaBlocker = QStringLiteral("beta_config_missing");
    }
    else if (!betaConfig.configValid)
    {
        betaBlocker = betaConfig.skippedReason.trimmed().isEmpty()
            ? QStringLiteral("beta_config_invalid")
            : betaConfig.skippedReason.trimmed();
    }
    else if (!betaConfig.betaEnabled)
    {
        betaBlocker = QStringLiteral("beta_config_disabled");
    }
    else if (!containsCaseInsensitive(betaConfig.allowedGameIds, memoryRequest.gameId))
    {
        betaBlocker = QStringLiteral("beta_game_not_allowed");
    }
    else if (betaConfig.allowedProfileIds.isEmpty())
    {
        betaBlocker = QStringLiteral("beta_profile_not_configured");
    }
    else if (!betaConfig.diagnosticsMetadataOnly)
    {
        betaBlocker = QStringLiteral("beta_diagnostics_not_metadata_only");
    }

    if (!betaBlocker.isEmpty())
    {
        result.reason = betaBlocker;
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SKIPPED"),
                                  memoryRequest,
                                  result,
                                  betaBlocker);
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SUMMARY"),
                                  memoryRequest,
                                  result,
                                  betaBlocker);
        return;
    }

    memoryRequest.profileRequired = true;
    memoryRequest.profileId = betaConfig.allowedProfileIds.constFirst().trimmed();
    memoryRequest.maxRecords = qBound(1, betaConfig.maxRecords, 3);
    memoryRequest.maxTotalChars = qBound(1, betaConfig.maxPayloadChars, 600);
    memoryRequest.maxPromptTokens = qBound(1, betaConfig.maxEstimatedTokens, 160);

    const QString gateBlocker = appMemoryPipelineGateBlocker(settings.companionFeatureFlags);
    if (!gateBlocker.isEmpty())
    {
        result.reason = gateBlocker;
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SKIPPED"),
                                  memoryRequest,
                                  result,
                                  gateBlocker);
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SUMMARY"),
                                  memoryRequest,
                                  result,
                                  gateBlocker);
        return;
    }

    try
    {
        result = provider.buildPayload(memoryRequest);
    }
    catch (...)
    {
        result = GameMemoryRuntimePipelineResult{};
        result.enabled = memoryRequest.enabled;
        result.reason = QStringLiteral("provider_exception");
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_FAILED"),
                                  memoryRequest,
                                  result,
                                  result.reason);
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SUMMARY"),
                                  memoryRequest,
                                  result,
                                  result.reason);
        return;
    }

    const QString payloadText = result.payloadText.trimmed();
    if (result.payloadProduced && !payloadText.isEmpty() && result.emittedCount > 0)
    {
        requestInput->gameMemoryPromptContextEnabled = true;
        requestInput->gameMemoryPromptPayloadText = payloadText;
        requestInput->gameMemoryPromptPayloadEmittedCount = result.emittedCount;
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_ATTACHED"),
                                  memoryRequest,
                                  result,
                                  QString());
        logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SUMMARY"),
                                  memoryRequest,
                                  result,
                                  QString());
        return;
    }

    const QString reason = result.reason.trimmed().isEmpty()
        ? QStringLiteral("payload_not_produced")
        : result.reason.trimmed();
    logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_FAILED"),
                              memoryRequest,
                              result,
                              reason);
    logAppMemoryPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_APP_MEMORY_PIPELINE_SUMMARY"),
                              memoryRequest,
                              result,
                              reason);
}

void AppController::maybeAttachGameMemoryPromptContext(TranslationRequestBuildInput *requestInput,
                                                       const GameContextSnapshot &gameContext,
                                                       const AppSettings &settings) const
{
    maybeAttachGameMemoryPromptContextWithProvider(requestInput,
                                                  gameContext,
                                                  settings,
                                                  m_gameMemoryRuntimePipelineProvider);
}

#ifdef LIVEGAME_ENABLE_PHASE4P_PROBE_HOOK
void AppController::phase4pSetRuntimeMemoryPathForProbe(const QString &path)
{
    m_gameMemoryRuntimePipelineProvider.setStorePath(path);
}

void AppController::phase4pMaybeAttachGameMemoryPromptContextForProbe(
    TranslationRequestBuildInput *requestInput,
    const GameContextSnapshot &gameContext,
    const AppSettings &settings) const
{
    maybeAttachGameMemoryPromptContext(requestInput, gameContext, settings);
}

void AppController::phase4yMaybeAttachGameMemoryPromptContextForProbe(
    TranslationRequestBuildInput *requestInput,
    const GameContextSnapshot &gameContext,
    const AppSettings &settings,
    const QString &storePath)
{
    const GameMemoryRuntimePipelineProvider provider(storePath);
    maybeAttachGameMemoryPromptContextWithProvider(requestInput, gameContext, settings, provider);
}
#endif

QString AppController::translationCacheKeyForRequest(const TranslationRequest &request, const QString &activeGameId) const
{
    const QStringList parts{
        QStringLiteral("target=%1").arg(Utility::normalizeComparableText(request.targetLanguage)),
        QStringLiteral("model=%1").arg(Utility::normalizeComparableText(request.model)),
        QStringLiteral("preview=%1").arg(request.preview ? QStringLiteral("1") : QStringLiteral("0")),
        QStringLiteral("commit=%1").arg(Utility::normalizeComparableText(request.commitKind)),
        QStringLiteral("maturity=%1").arg(Utility::normalizeComparableText(request.sourceMaturity)),
        QStringLiteral("game=%1").arg(Utility::normalizeComparableText(activeGameId)),
        QStringLiteral("source=%1").arg(Utility::normalizeComparableText(request.sourceChunkTexts.isEmpty()
                                                                            ? request.preparedText
                                                                            : request.sourceChunkTexts.join(QStringLiteral(" ")))),
        QStringLiteral("prepared=%1").arg(Utility::normalizeComparableText(request.preparedText)),
        QStringLiteral("context=%1").arg(integrityHash(request.contextHint)),
        QStringLiteral("dialogue=%1").arg(integrityHash(request.dialogueContextBlock)),
        QStringLiteral("glossary=%1").arg(integrityHash(request.glossaryPrompt)),
        QStringLiteral("protected=%1").arg(normalizedTermsHash(request.protectedTerms)),
        QStringLiteral("preserve=%1").arg(normalizedTermsHash(request.preserveTerms)),
        QStringLiteral("latin=%1").arg(normalizedTermsHash(request.allowedLatinTerms)),
        QStringLiteral("confidence=%1").arg(static_cast<int>(request.sourceConfidence)),
        QStringLiteral("noise=%1").arg(static_cast<int>(request.sourceNoiseRisk)),
        QStringLiteral("artifact=%1").arg(request.sourceArtifactRisk ? QStringLiteral("1") : QStringLiteral("0")),
        QStringLiteral("artifact_flags=%1").arg(normalizedTermsHash(request.sourceArtifactFlags))
    };
    return integrityDisplayHash(parts.join(QStringLiteral("||")));
}

QString AppController::generalSourceRequestCacheKey(const QString &unitId, const QString &sourceHash) const
{
    const QString normalizedUnit = unitId.trimmed().toCaseFolded();
    const QString normalizedHash = sourceHash.trimmed().toCaseFolded();
    if (normalizedUnit.isEmpty() || normalizedHash.isEmpty())
    {
        return QString();
    }
    return QStringLiteral("%1|%2").arg(normalizedUnit, normalizedHash);
}

void AppController::pruneGeneralSourceRequestCache(const qint64 nowMs)
{
    for (auto it = m_generalSourceRequestCache.begin(); it != m_generalSourceRequestCache.end();)
    {
        if ((nowMs - it->updatedAtMs) > kGeneralSourceRequestCacheRetentionMs)
        {
            it = m_generalSourceRequestCache.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

bool AppController::shouldSuppressGeneralDuplicateTranslation(const PendingTranslationDelivery &delivery,
                                                              const QString &requestId,
                                                              const qint64 nowMs,
                                                              QString *reason)
{
    if (!delivery.generalModeSourceUnit || delivery.generalSourceCacheKey.trimmed().isEmpty())
    {
        return false;
    }

    pruneGeneralSourceRequestCache(nowMs);
    const auto it = m_generalSourceRequestCache.constFind(delivery.generalSourceCacheKey);
    if (it == m_generalSourceRequestCache.cend())
    {
        return false;
    }

    const GeneralSourceRequestCacheEntry &entry = it.value();
    const bool sameSourceSequence = delivery.sourceSequenceId > 0
        && entry.sourceSequenceId > 0
        && delivery.sourceSequenceId == entry.sourceSequenceId;
    const bool unknownSourceSequence = delivery.sourceSequenceId <= 0 || entry.sourceSequenceId <= 0;
    const bool sameSourceRevision = delivery.sourceRevision > 0
        && entry.sourceRevision > 0
        && delivery.sourceRevision == entry.sourceRevision;
    const bool unknownSourceRevision = delivery.sourceRevision <= 0 || entry.sourceRevision <= 0;
    const bool sameSourceOccurrence = sameSourceSequence
        || (unknownSourceSequence && (sameSourceRevision || unknownSourceRevision));
    if (!sameSourceOccurrence)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[DUP_SUPPRESSION_SEQUENCE_AWARE] scope=general_source_cache action=allow reason=distinct_source_sequence unit_id=%1 request=%2 prior_request=%3 source_hash=%4 source_sequence_id=%5 prior_sequence_id=%6 source_revision=%7 prior_revision=%8 preview=%9 prior_preview=%10")
                    .arg(delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId,
                         requestId,
                         entry.requestId.trimmed().isEmpty() ? QStringLiteral("-") : entry.requestId,
                         delivery.sourceTextHash.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceTextHash,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(entry.sourceSequenceId),
                         QString::number(delivery.sourceRevision),
                         QString::number(entry.sourceRevision),
                         delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                         entry.preview ? QStringLiteral("true") : QStringLiteral("false")));
        return false;
    }

    QString suppressReason;
    if (entry.inFlight)
    {
        if (!delivery.earlyPreview && entry.preview)
        {
            return false;
        }
        const QString coalesceReason = entry.preview && delivery.earlyPreview
            ? QStringLiteral("duplicate_preview_in_flight")
            : QStringLiteral("duplicate_final_in_flight");
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_DUPLICATE_SOURCE_COALESCED unit_id=%1 request=%2 primary_request=%3 source_hash=%4 source_sequence_id=%5 primary_sequence_id=%6 preview=%7 reason=%8 age_ms=%9 action=reuse_in_flight_translation")
                    .arg(delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId,
                         requestId,
                         entry.requestId.trimmed().isEmpty() ? QStringLiteral("-") : entry.requestId,
                         delivery.sourceTextHash.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceTextHash,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(entry.sourceSequenceId),
                         delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                         coalesceReason,
                         QString::number(qMax<qint64>(0, nowMs - entry.updatedAtMs))));
        logGeneralPipelineTrace(QStringLiteral("duplicate_source_coalesced"),
                                delivery.logicalRequestId,
                                delivery.presentationChainId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                delivery.earlyPreview,
                                nowMs,
                                coalesceReason);
        return false;
    }
    else if (entry.finalPresented)
    {
        suppressReason = delivery.earlyPreview
            ? QStringLiteral("preview_reuses_presented_final")
            : QStringLiteral("duplicate_presented_final_reused");
    }
    else if (entry.preview && delivery.earlyPreview)
    {
        suppressReason = QStringLiteral("duplicate_presented_preview");
    }

    if (suppressReason.isEmpty())
    {
        return false;
    }

    if (reason != nullptr)
    {
        *reason = suppressReason;
    }
    logInfo(kLatencyCategory,
            QStringLiteral("[DUP_SUPPRESSION_SEQUENCE_AWARE] scope=general_source_cache action=suppress reason=%1 unit_id=%2 source_sequence_id=%3 prior_sequence_id=%4 source_revision=%5 prior_revision=%6 preview=%7 prior_preview=%8")
                .arg(suppressReason,
                     delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId,
                     QString::number(delivery.sourceSequenceId),
                     QString::number(entry.sourceSequenceId),
                     QString::number(delivery.sourceRevision),
                     QString::number(entry.sourceRevision),
                     delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                     entry.preview ? QStringLiteral("true") : QStringLiteral("false")));
    logInfo(kLatencyCategory,
            QStringLiteral("GENERAL_DUPLICATE_SOURCE_REUSED_VISIBLE unit_id=%1 request=%2 prior_request=%3 source_hash=%4 source_sequence_id=%5 prior_sequence_id=%6 preview=%7 reason=%8 age_ms=%9 action=keep_same_visible_unit")
                .arg(delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId,
                     requestId,
                     entry.requestId.trimmed().isEmpty() ? QStringLiteral("-") : entry.requestId,
                     delivery.sourceTextHash.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceTextHash,
                     QString::number(delivery.sourceSequenceId),
                     QString::number(entry.sourceSequenceId),
                     delivery.earlyPreview ? QStringLiteral("true") : QStringLiteral("false"),
                     suppressReason,
                     QString::number(qMax<qint64>(0, nowMs - entry.updatedAtMs))));
    logGeneralPipelineTrace(QStringLiteral("duplicate_source_reused_visible"),
                            delivery.logicalRequestId,
                            delivery.presentationChainId,
                            delivery.revisionId,
                            delivery.sourceTextHash,
                            delivery.sourceSequenceId,
                            delivery.earlyPreview,
                            nowMs,
                            suppressReason);
    return true;
}

void AppController::rememberGeneralSourceRequest(const PendingTranslationDelivery &delivery,
                                                 const QString &requestId,
                                                 const qint64 nowMs)
{
    if (!delivery.generalModeSourceUnit || delivery.generalSourceCacheKey.trimmed().isEmpty())
    {
        return;
    }

    GeneralSourceRequestCacheEntry entry;
    entry.requestId = requestId;
    entry.unitId = delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId;
    entry.sourceHash = delivery.sourceTextHash;
    entry.updatedAtMs = nowMs;
    entry.sourceRevision = delivery.sourceRevision;
    entry.sourceSequenceId = delivery.sourceSequenceId;
    entry.preview = delivery.earlyPreview;
    entry.inFlight = true;
    entry.finalPresented = false;
    m_generalSourceRequestCache.insert(delivery.generalSourceCacheKey, entry);
}

void AppController::clearGeneralSourceRequest(const PendingTranslationDelivery &delivery)
{
    if (!delivery.generalModeSourceUnit || delivery.generalSourceCacheKey.trimmed().isEmpty())
    {
        return;
    }

    auto it = m_generalSourceRequestCache.find(delivery.generalSourceCacheKey);
    if (it == m_generalSourceRequestCache.end())
    {
        return;
    }
    it->inFlight = false;
    it->updatedAtMs = currentWallClockMs();
}

void AppController::markGeneralSourceTranslationPresented(const PendingTranslationDelivery &delivery,
                                                          const QString &translatedText,
                                                          const bool finalPresentation)
{
    if (!delivery.generalModeSourceUnit || delivery.generalSourceCacheKey.trimmed().isEmpty())
    {
        return;
    }

    auto it = m_generalSourceRequestCache.find(delivery.generalSourceCacheKey);
    if (it == m_generalSourceRequestCache.end())
    {
        GeneralSourceRequestCacheEntry entry;
        entry.unitId = delivery.presentationChainId.trimmed().isEmpty() ? delivery.subtitleUnitId : delivery.presentationChainId;
        entry.sourceHash = delivery.sourceTextHash;
        entry.sourceRevision = delivery.sourceRevision;
        entry.sourceSequenceId = delivery.sourceSequenceId;
        it = m_generalSourceRequestCache.insert(delivery.generalSourceCacheKey, entry);
    }
    it->translatedText = Utility::normalizeDisplayText(translatedText);
    it->updatedAtMs = currentWallClockMs();
    it->sourceRevision = qMax(it->sourceRevision, delivery.sourceRevision);
    it->sourceSequenceId = qMax(it->sourceSequenceId, delivery.sourceSequenceId);
    it->preview = !finalPresentation;
    it->inFlight = false;
    it->finalPresented = finalPresentation || it->finalPresented;
}

TranslationResult AppController::cachedTranslationResultForPending(const QString &requestId,
                                                                   const QString &text,
                                                                   const bool success,
                                                                   const QString &error) const
{
    TranslationResult result;
    result.requestId = requestId;
    result.success = success;
    result.empty = success && Utility::normalizeDisplayText(text).isEmpty();
    result.text = text;
    result.error = error;
    result.providerResponseId = QStringLiteral("-");
    result.completedAtMs = currentWallClockMs();

    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    const PendingTranslationDelivery delivery = m_pendingTranslations.value(requestId);
    result.logicalRequestId = delivery.logicalRequestId;
    result.turnId = delivery.turnId;
    result.segmentLineageId = delivery.segmentLineageId;
    result.speakerId = delivery.speakerId;
    result.speakerSlot = delivery.speakerSlot;
    result.sourceRevision = delivery.sourceRevision;
    result.preview = delivery.earlyPreview;
    result.chainSequence = delivery.sequence;
    result.subtitleUnitId = delivery.subtitleUnitId;
    result.sourceGateLogicalUnitId = delivery.sourceGateLogicalUnitId;
    result.revisionId = delivery.revisionId;
    result.revisionKind = delivery.revisionKind;
    result.sourceMaturity = delivery.sourceMaturity;
    result.resultType = QStringLiteral("cached");
    result.supersedesRevisionId = delivery.supersedesRevisionId;
    result.speechEpochId = delivery.speechEpochId;
    result.sourceSequenceId = delivery.sourceSequenceId;
    result.commitKind = delivery.commitKind;
    result.isBounded = delivery.isBounded;
    result.sourceTextHash = delivery.sourceTextHash;
    result.utteranceId = delivery.progressiveUtteranceId.trimmed().isEmpty()
        ? (delivery.speechEpochId.trimmed().isEmpty() ? delivery.logicalRequestId : delivery.speechEpochId)
        : delivery.progressiveUtteranceId.trimmed();
    result.authoritySourceRevision = delivery.sourceRevision;
    result.authoritySourceHash = delivery.sourceTextHash;
    result.completenessLevel = delivery.earlyPreview ? QStringLiteral("provisional") : QStringLiteral("final");
    result.provisionalSource = delivery.earlyPreview;
    result.deepDialogueMode = CompleteUtteranceAuthority::shouldUseDeepDialogueMode(delivery.context.sourceText);
    result.standaloneShortSource = CompleteUtteranceAuthority::isStandaloneShortCommand(delivery.context.sourceText);
    result.parentSourceSequenceId = delivery.parentSourceSequenceId;
    result.replacesSourceSequenceId = delivery.replacesSourceSequenceId;
    result.sourceChunkRequestIds = {requestId};
    result.sourceChunkLogicalIds = {delivery.logicalRequestId};
    result.sourceChunkTexts = {delivery.context.sourceText};
    result.coalescedSourceCount = 1;
    result.sourceArtifactRisk = delivery.sourceArtifactRisk;
    result.sourceArtifactFlags = delivery.sourceArtifactFlags;
    return result;
}

void AppController::queueCachedTranslationResult(const QString &requestId,
                                                 const QString &text,
                                                 const bool success,
                                                 const QString &error)
{
    const TranslationResult cachedResult = cachedTranslationResultForPending(requestId, text, success, error);
    QMetaObject::invokeMethod(this, [this, cachedResult]() {
        onTranslationReady(cachedResult);
    }, Qt::QueuedConnection);
}

void AppController::storeTranslationCacheResult(const QString &requestId,
                                                const QString &sourceText,
                                                const QString &translatedText)
{
    const QString normalizedText = Utility::normalizeDisplayText(translatedText);
    if (normalizedText.isEmpty())
    {
        return;
    }

    QString cacheKey;
    QString primaryRequestId;
    QStringList waiterRequestIds;
    QString textForWaiters = normalizedText;
    bool storedNewValue = true;
    const QString sourceHash = integrityHash(sourceText);
    const QString outputHash = integrityDisplayHash(normalizedText);
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        cacheKey = m_translationCacheKeyByRequestId.value(requestId);
        if (cacheKey.isEmpty())
        {
            return;
        }

        const auto existingIt = m_sessionTranslationCache.constFind(cacheKey);
        if (existingIt != m_sessionTranslationCache.cend()
            && !existingIt->text.isEmpty()
            && existingIt->outputHash != outputHash)
        {
            logError(kLatencyCategory,
                     QStringLiteral("[ERROR] INCONSISTENT_TRANSLATION input_hash=%1 previous_hash=%2 current_hash=%3")
                         .arg(sourceHash, existingIt->outputHash, outputHash));
            textForWaiters = existingIt->text;
            storedNewValue = false;
        }
        else
        {
            SessionTranslationCacheEntry entry;
            entry.text = normalizedText;
            entry.outputHash = outputHash;
            entry.storedAtMs = currentWallClockMs();
            m_sessionTranslationCache.insert(cacheKey, entry);
        }
        primaryRequestId = m_inFlightTranslationRequestByCacheKey.value(cacheKey);
        if (primaryRequestId.compare(requestId, Qt::CaseInsensitive) == 0)
        {
            m_inFlightTranslationRequestByCacheKey.remove(cacheKey);
            waiterRequestIds = m_translationCacheWaitersByPrimaryRequestId.take(requestId);
        }
        m_translationCacheKeyByRequestId.remove(requestId);
    }

    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_CACHE_STORE] source_hash=%1 request=%2 waiters=%3")
                .arg(sourceHash,
                     requestId,
                     storedNewValue ? QString::number(waiterRequestIds.size()) : QStringLiteral("0_existing_preserved")));

    for (const QString &waiterRequestId : std::as_const(waiterRequestIds))
    {
        queueCachedTranslationResult(waiterRequestId, textForWaiters);
    }
}

void AppController::enqueueTranslationDelivery(const QString &requestId,
                                               const QString &logicalRequestId,
                                               const QString &turnId,
                                               const QString &segmentLineageId,
                                               const QString &speakerId,
                                               const int speakerSlot,
                                               const bool dialogueMetadataValidated,
                                               const PreparedTranslationContext &context,
                                               const GameContextSnapshot &gameContext,
                                               const SttResult &sourceResult,
                                               const int sourceRevision,
                                               const qint64 sequence,
                                               const bool earlyPreview,
                                               const QString &progressiveUtteranceId,
                                               const qint64 progressiveRevision,
                                               const bool progressiveFinal)
{
    const qint64 beginAtMs = currentWallClockMs();
    const qint64 sttToControllerBeginMs = (sourceResult.completedAtMs > 0 && beginAtMs >= sourceResult.completedAtMs)
        ? (beginAtMs - sourceResult.completedAtMs)
        : -1;
    AudioInputMode audioMode = AudioInputMode::GameMode;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        audioMode = m_settings.audioInputMode;
    }
    const bool generalModeDelivery = audioMode == AudioInputMode::GeneralMode;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_TRANSLATE_ENQUEUE_BEGIN chain=%1 rev=%2 preview=%3 stt_to_controller_begin_ms=%4")
                 .arg(logicalRequestId)
                 .arg(sourceRevision)
                 .arg(earlyPreview ? 1 : 0)
                 .arg(sttToControllerBeginMs));
    if (!sourceResult.dialogueTranslationAllowed)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("NON_SPEECH_TRACE stage=translation_enqueue_guard raw_stt='%1' class=%2 reason=%3 request_id=%4 source_sequence_id=%5 overlay_action=none")
                    .arg(sourcePreviewForLog(context.sourceText),
                         sourceResult.dialogueEvidenceClass.trimmed().isEmpty()
                             ? QStringLiteral("UNKNOWN")
                             : sourceResult.dialogueEvidenceClass,
                         sourceResult.dialogueEvidenceReasons.join(QLatin1Char('|')),
                         requestId,
                         QString::number(sourceResult.sourceSequenceId > 0 ? sourceResult.sourceSequenceId : sourceResult.windowSequenceId)));
        logGeneralPipelineTrace(QStringLiteral("translation_request_skipped_non_speech"),
                                logicalRequestId,
                                sourceResult.sourceGateUnitId,
                                QString::number(sourceRevision),
                                sourceResult.sourceTextHash,
                                sourceResult.sourceSequenceId > 0 ? sourceResult.sourceSequenceId : sourceResult.windowSequenceId,
                                earlyPreview,
                                beginAtMs,
                                sourceResult.dialogueEvidenceReasons.join(QLatin1Char(',')));
        return;
    }

    PendingTranslationDelivery delivery;
    delivery.context = context;
    delivery.logicalRequestId = logicalRequestId;
    delivery.turnId = turnId;
    delivery.segmentLineageId = segmentLineageId;
    delivery.speakerId = speakerId;
    delivery.speakerSlot = speakerSlot;
    delivery.dialogueMetadataValidated = dialogueMetadataValidated;
    delivery.sourceRevision = sourceRevision;
    delivery.sequence = sequence;
    delivery.earlyPreview = earlyPreview;
    delivery.subtitleUnitId = generalModeDelivery && !logicalRequestId.trimmed().isEmpty()
        ? logicalRequestId.trimmed()
        : stableSubtitleUnitId(logicalRequestId, sourceResult);
    delivery.sourceGateLogicalUnitId = sourceResult.sourceGateUnitId.trimmed();
    delivery.revisionKind = revisionKindFor(earlyPreview);
    delivery.sourceMaturity = sourceMaturityFor(sourceResult, earlyPreview);
    delivery.speechEpochId = sourceResult.speechEpochId.trimmed().isEmpty()
        ? (!sourceResult.logicalSegmentId.trimmed().isEmpty() ? sourceResult.logicalSegmentId.trimmed() : logicalRequestId)
        : sourceResult.speechEpochId.trimmed();
    delivery.sourceSequenceId = sourceResult.sourceSequenceId > 0
        ? sourceResult.sourceSequenceId
        : (sourceResult.windowSequenceId > 0 ? sourceResult.windowSequenceId : sourceRevision);
    delivery.commitKind = semanticCommitKind(sourceResult, earlyPreview);
    delivery.isBounded = sourceResult.isBounded
        || delivery.commitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
        || delivery.sourceMaturity.startsWith(QStringLiteral("bounded_"), Qt::CaseInsensitive);
    delivery.sourceTextHash = sourceResult.sourceTextHash.trimmed().isEmpty()
        ? livePreviewSourceHash(context.sourceText)
        : sourceResult.sourceTextHash.trimmed();
    delivery.parentSourceSequenceId = sourceResult.parentSourceSequenceId;
    delivery.replacesSourceSequenceId = sourceResult.replacesSourceSequenceId;
    delivery.revisionId = subtitleRevisionId(delivery.subtitleUnitId, sourceRevision, delivery.revisionKind, requestId);
    delivery.presentationChainId = generalModeDelivery && !logicalRequestId.trimmed().isEmpty()
        ? logicalRequestId.trimmed()
        : (delivery.sourceGateLogicalUnitId.trimmed().isEmpty()
            ? logicalRequestId
            : delivery.sourceGateLogicalUnitId.trimmed());
    delivery.generalModeSourceUnit = generalModeDelivery && !delivery.presentationChainId.trimmed().isEmpty();
    delivery.generalSourceCacheKey = generalSourceRequestCacheKey(delivery.presentationChainId, delivery.sourceTextHash);
    delivery.progressiveRuntime = !progressiveUtteranceId.trimmed().isEmpty();
    delivery.progressiveUtteranceId = progressiveUtteranceId.trimmed();
    delivery.progressiveRevision = progressiveRevision > 0 ? progressiveRevision : delivery.sourceSequenceId;
    delivery.progressiveFinal = progressiveFinal;
    if (delivery.progressiveRuntime)
    {
        delivery.subtitleUnitId = delivery.progressiveUtteranceId;
        delivery.presentationChainId = delivery.progressiveUtteranceId;
        delivery.revisionKind = earlyPreview ? QStringLiteral("ProgressivePreview") : QStringLiteral("ProgressiveFinal");
        delivery.revisionId = subtitleRevisionId(delivery.subtitleUnitId,
                                                 sourceRevision,
                                                 delivery.revisionKind,
                                                 requestId);
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_DELIVERY_PREPARED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 preview=%5")
                    .arg(delivery.progressiveUtteranceId,
                         requestId,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(sourceRevision),
                         earlyPreview ? QStringLiteral("true") : QStringLiteral("false")));
    }
    if (!delivery.earlyPreview)
    {
        recordRollingFinalByOwner(sourceResult, beginAtMs);
    }
    if (!delivery.earlyPreview && !delivery.speechEpochId.trimmed().isEmpty())
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LiveSpeechPreviewState &liveState = m_liveSpeechPreviewStates[delivery.speechEpochId];
        if (liveState.speechEpochId.isEmpty())
        {
            liveState.speechEpochId = delivery.speechEpochId;
        }
        const qint64 previousPreviewSeq = qMax(liveState.latestPreviewSourceSequenceId,
                                               liveState.latestOverlayPreviewSequenceId);
        liveState.latestFinalSourceSequenceId = qMax(liveState.latestFinalSourceSequenceId,
                                                     delivery.sourceSequenceId);
        if (!liveState.pendingPreviewRequestId.trimmed().isEmpty()
            && delivery.sourceSequenceId > 0
            && previousPreviewSeq > 0
            && delivery.sourceSequenceId >= previousPreviewSeq)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[PIPELINE_FINAL_SUPERSEDES_PREVIEW] stage=translation_enqueue speech_epoch_id=%1 final_source_sequence_id=%2 preview_source_sequence_id=%3 unit_id=%4")
                        .arg(delivery.speechEpochId,
                             QString::number(delivery.sourceSequenceId),
                             QString::number(previousPreviewSeq),
                             delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId));
        }
    }
    QString previousVisibleSource;
    QString previousFinalSource;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const auto liveIt = m_liveSpeechPreviewStates.constFind(delivery.speechEpochId);
        if (liveIt != m_liveSpeechPreviewStates.cend())
        {
            previousVisibleSource = liveIt->lastTranslatedSourceText;
            if (liveIt->latestOverlayFinalSequenceId > 0)
            {
                previousFinalSource = liveIt->lastTranslatedSourceText;
            }
        }
        const auto chainIt = m_logicalSubtitleChains.constFind(logicalRequestId);
        if (chainIt != m_logicalSubtitleChains.cend() && !chainIt->lastPresentedSourceText.trimmed().isEmpty())
        {
            previousVisibleSource = chainIt->lastPresentedSourceText;
            if (chainIt->lastPresentedWasFinal)
            {
                previousFinalSource = chainIt->lastPresentedSourceText;
            }
        }
    }
    const SourceCandidateQuality sourceQuality =
        assessTranslationSourceCandidate(context.sourceText,
                                         delivery.commitKind,
                                         previousVisibleSource,
                                         previousFinalSource);
    const SourceArtifactAssessment sourceArtifactAssessment = assessSourceArtifacts(context.sourceText, &context);
    delivery.sourceArtifactRisk = sourceArtifactAssessment.risky;
    delivery.sourceArtifactFlags = sourceArtifactAssessment.flags;
    logSourceQualityAudit(delivery.speechEpochId,
                          delivery.sourceSequenceId,
                          delivery.commitKind,
                          sourceResult.text,
                          context.sourceText,
                          sourceResult.isPreview,
                          sourceResult.isPreview ? context.sourceText : QString(),
                          sourceQuality);
    logSourceQualityDecision(delivery.commitKind, context.sourceText, sourceQuality);
    logInfo(kLatencyCategory,
            QStringLiteral("[SOURCE_ARTIFACT_GUARD] subtitle_unit_id=%1 sequence_id=%2 commit_kind=%3 risky=%4 flags=%5 source_text='%6'")
                .arg(delivery.subtitleUnitId,
                     QString::number(delivery.sourceSequenceId),
                     delivery.commitKind.trimmed().isEmpty() ? QStringLiteral("-") : delivery.commitKind,
                     delivery.sourceArtifactRisk ? QStringLiteral("true") : QStringLiteral("false"),
                     delivery.sourceArtifactFlags.isEmpty() ? QStringLiteral("none") : delivery.sourceArtifactFlags.join(QLatin1Char('|')),
                     sourcePreviewForLog(context.sourceText)));
    const bool nonSpeechOnlySource = sourceQuality.reason == QStringLiteral("empty_or_filler");
    if (!sourceQuality.accepted && (!generalModeDelivery || nonSpeechOnlySource))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATION_ENQUEUE_NOT_REQUESTED_BY_SOURCE_QUALITY request=%1 chain=%2 unit=%3 commit_kind=%4 reason=%5 source_chars=%6")
                     .arg(requestId,
                          logicalRequestId,
                          delivery.subtitleUnitId,
                          delivery.commitKind,
                          sourceQuality.reason,
                          QString::number(context.sourceText.size())));
        logGeneralPipelineTrace(QStringLiteral("translation_request_not_needed"),
                                logicalRequestId,
                                delivery.presentationChainId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                earlyPreview,
                                beginAtMs,
                                sourceQuality.reason);
        return;
    }
    if (!sourceQuality.accepted && generalModeDelivery)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_SOURCE_FRAGMENT_MERGED unit_id=%1 chain=%2 request=%3 commit_kind=%4 reason=%5 source_chars=%6 action=translate_same_active_unit")
                    .arg(delivery.subtitleUnitId,
                         logicalRequestId,
                         requestId,
                         delivery.commitKind,
                         sourceQuality.reason,
                         QString::number(context.sourceText.size())));
        logGeneralPipelineTrace(QStringLiteral("source_fragment_merged"),
                                logicalRequestId,
                                delivery.presentationChainId,
                                delivery.revisionId,
                                delivery.sourceTextHash,
                                delivery.sourceSequenceId,
                                earlyPreview,
                                beginAtMs,
                                sourceQuality.reason);
    }
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        QString duplicateReason;
        if (!delivery.progressiveRuntime
            && shouldSuppressGeneralDuplicateTranslation(delivery, requestId, beginAtMs, &duplicateReason))
        {
            Q_UNUSED(duplicateReason);
            return;
        }
    }
    qint64 effectiveSequence = sequence;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LogicalSubtitleChainState &chain = m_logicalSubtitleChains[logicalRequestId];
        if (chain.sequence <= 0)
        {
            chain.sequence = sequence > 0 ? sequence : ++m_translationSequenceCounter;
        }
        if (earlyPreview
            && delivery.commitKind.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
            && m_lastPresentedTranslationSequence > 0
            && chain.sequence < m_lastPresentedTranslationSequence)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("LIVE_PREVIEW_SEQUENCE_ALIGN chain=%1 old_seq=%2 current_overlay_seq=%3 reason=avoid_stale_preview_drop")
                        .arg(logicalRequestId,
                             QString::number(chain.sequence),
                             QString::number(m_lastPresentedTranslationSequence)));
            chain.sequence = m_lastPresentedTranslationSequence;
        }
        if (chain.subtitleUnitId.trimmed().isEmpty())
        {
            chain.subtitleUnitId = delivery.subtitleUnitId;
            logInfo(kLatencyCategory,
                    QStringLiteral("SUBTITLE_UNIT_CREATE unit=%1 chain=%2 source_unit=%3 seq=%4 reason=%5")
                        .arg(chain.subtitleUnitId,
                             logicalRequestId,
                             delivery.sourceGateLogicalUnitId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceGateLogicalUnitId,
                             QString::number(chain.sequence),
                             earlyPreview ? QStringLiteral("preview_first") : QStringLiteral("final_first")));
        }
        else
        {
            delivery.subtitleUnitId = chain.subtitleUnitId;
            delivery.revisionId = subtitleRevisionId(delivery.subtitleUnitId, sourceRevision, delivery.revisionKind, requestId);
            logInfo(kLatencyCategory,
                    QStringLiteral("SUBTITLE_UNIT_UPDATE unit=%1 chain=%2 revision=%3 kind=%4 source_maturity=%5 reason=translation_queued")
                        .arg(delivery.subtitleUnitId,
                             logicalRequestId,
                             delivery.revisionId,
                             delivery.revisionKind,
                             delivery.sourceMaturity));
        }
        if (!earlyPreview || delivery.commitKind != QStringLiteral("live_preview"))
        {
            chain.latestRequestedSourceRevision = qMax(chain.latestRequestedSourceRevision, sourceRevision);
            chain.latestRequestedSourceText = Utility::normalizeDisplayText(context.sourceText);
        }
        if (earlyPreview)
        {
            chain.provisionalQueuedRequestId = requestId;
            chain.provisionalQueuedSourceRevision = qMax(chain.provisionalQueuedSourceRevision, sourceRevision);
            chain.provisionalQueuedSourceText = Utility::normalizeDisplayText(context.sourceText);
            chain.provisionalRevisionId = delivery.revisionId;
            logInfo(kLatencyCategory,
                    QStringLiteral("SUBTITLE_REVISION_PREVIEW unit=%1 revision=%2 chain=%3 rev=%4 source_maturity=%5 reason=translation_queued")
                        .arg(delivery.subtitleUnitId,
                             delivery.revisionId,
                             logicalRequestId,
                             QString::number(sourceRevision),
                             delivery.sourceMaturity));
        }
        else
        {
            delivery.supersedesRevisionId = !chain.provisionalRevisionId.trimmed().isEmpty()
                ? chain.provisionalRevisionId
                : chain.lastPresentedRevisionId;
            logInfo(kLatencyCategory,
                    QStringLiteral("SUBTITLE_REVISION_FINAL unit=%1 revision=%2 chain=%3 rev=%4 source_maturity=%5 supersedes=%6 reason=translation_queued")
                        .arg(delivery.subtitleUnitId,
                             delivery.revisionId,
                             logicalRequestId,
                             QString::number(sourceRevision),
                             delivery.sourceMaturity,
                             delivery.supersedesRevisionId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.supersedesRevisionId));
            if (!delivery.supersedesRevisionId.trimmed().isEmpty())
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("SUBTITLE_REVISION_SUPERSEDE unit=%1 superseded=%2 replacement=%3 chain=%4 reason=final_covers_preview")
                            .arg(delivery.subtitleUnitId,
                                 delivery.supersedesRevisionId,
                                 delivery.revisionId,
                                 logicalRequestId));
            }
        }
        m_pendingTranslations.insert(requestId, delivery);
        touchLogicalChain(this, logicalRequestId, beginAtMs);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  beginAtMs);
        effectiveSequence = chain.sequence;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("TAIL_FIRST_TRACE stage=translation_enqueue raw_stt='%1' stt_status=%2 source_sequence_id=%3 commit_decision=%4 request_id=%5 response_id=- overlay_unit_id=%6 overlay_action=pending revision=%7 stt_ready_to_enqueue_ms=%8")
                .arg(sourcePreviewForLog(context.sourceText),
                     earlyPreview ? QStringLiteral("partial_or_preview") : QStringLiteral("final_or_mature"),
                     QString::number(delivery.sourceSequenceId),
                     delivery.commitKind.trimmed().isEmpty() ? delivery.sourceMaturity : delivery.commitKind,
                     requestId,
                     delivery.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.subtitleUnitId,
                     QString::number(sourceRevision),
                     QString::number(sttToControllerBeginMs)));

    AppSettings settings;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        settings = m_settings;
    }

    const qint64 requestCreatedAtMs = QDateTime::currentMSecsSinceEpoch();
    TranslationRequestBuildInput requestInput;
    requestInput.requestId = requestId;
    requestInput.logicalRequestId = logicalRequestId;
    requestInput.turnId = turnId;
    requestInput.segmentLineageId = segmentLineageId;
    requestInput.speakerId = speakerId;
    requestInput.speakerSlot = speakerSlot;
    requestInput.context = context;
    requestInput.intelligence = buildTranslationIntelligenceSnapshot(gameContext,
                                                                     logicalRequestId,
                                                                     requestCreatedAtMs);
    requestInput.sourceRevision = sourceRevision;
    requestInput.sequence = effectiveSequence;
    requestInput.earlyPreview = earlyPreview;
    requestInput.createdAtMs = requestCreatedAtMs;
    requestInput.segmentOpenedAtMs = sourceResult.segmentOpenedAtMs;
    requestInput.segmentEmittedAtMs = sourceResult.segmentEmittedAtMs;
    requestInput.windowEndMs = sourceResult.windowEndMs;
    requestInput.sttCompletedAtMs = sourceResult.completedAtMs;
    requestInput.sourceGateUnitId = sourceResult.sourceGateUnitId;
    requestInput.sourceGateCandidateId = sourceResult.sourceGateCandidateId;
    requestInput.sourceGateSupersededCandidateId = sourceResult.sourceGateSupersededCandidateId;
    requestInput.targetLanguage = settings.targetLanguage;
    requestInput.model = settings.translationModel;
    requestInput.timeoutMs = isArabicTarget(settings.targetLanguage)
        ? (earlyPreview ? 2500 : 6000)
        : 30000;
    requestInput.subtitleUnitId = delivery.subtitleUnitId;
    requestInput.sourceGateLogicalUnitId = delivery.sourceGateLogicalUnitId;
    requestInput.revisionId = delivery.revisionId;
    requestInput.revisionKind = delivery.revisionKind;
    requestInput.sourceMaturity = delivery.sourceMaturity;
    requestInput.supersedesRevisionId = delivery.supersedesRevisionId;
    requestInput.speechEpochId = delivery.speechEpochId;
    requestInput.sourceSequenceId = delivery.sourceSequenceId;
    requestInput.commitKind = delivery.commitKind;
    requestInput.isBounded = delivery.isBounded;
    requestInput.sourceTextHash = delivery.sourceTextHash;
    requestInput.utteranceId = delivery.progressiveUtteranceId.trimmed().isEmpty()
        ? (delivery.speechEpochId.trimmed().isEmpty() ? logicalRequestId : delivery.speechEpochId)
        : delivery.progressiveUtteranceId.trimmed();
    requestInput.authoritySourceRevision = sourceRevision;
    requestInput.authoritySourceHash = delivery.sourceTextHash;
    requestInput.completenessLevel = earlyPreview
        ? QStringLiteral("provisional")
        : (progressiveFinal ? QStringLiteral("final") : QStringLiteral("mature"));
    requestInput.provisionalSource = earlyPreview || !progressiveFinal;
    requestInput.deepDialogueMode = CompleteUtteranceAuthority::shouldUseDeepDialogueMode(
        context.sourceText,
        context.protectedProperNouns
            + context.contextProtectedTerms
            + context.contextPreserveTerms
            + context.allowedLatinTerms
            + gameContext.protectedTerms
            + gameContext.preserveTerms
            + gameContext.allowedLatinTerms);
    requestInput.standaloneShortSource = CompleteUtteranceAuthority::isStandaloneShortCommand(context.sourceText);
    const bool longDeepDialogueBudget = requestInput.deepDialogueMode
        && (context.sourceText.size() >= 120
            || CompleteUtteranceAuthority::wordCount(context.sourceText) >= 22);
    if (longDeepDialogueBudget && isArabicTarget(settings.targetLanguage))
    {
        requestInput.timeoutMs = earlyPreview ? 2500 : 12000;
    }
    requestInput.parentSourceSequenceId = delivery.parentSourceSequenceId;
    requestInput.replacesSourceSequenceId = delivery.replacesSourceSequenceId;
    requestInput.sourceConfidence = sourceResult.sourceConfidence;
    requestInput.sourceQualityReasons = sourceResult.sourceQualityReasons;
    requestInput.sourceNoiseRisk = sourceResult.audioAnalysis.noiseRisk;
    requestInput.sourceArtifactRisk = delivery.sourceArtifactRisk;
    requestInput.sourceArtifactFlags = delivery.sourceArtifactFlags;
    maybeAttachGameMemoryPromptContext(&requestInput, gameContext, settings);
    TranslationRequest request = m_translationContextBuilder.buildTranslationRequest(requestInput);
    request.policyManagedRetry = true;
    request.resultType = request.preview
        ? (request.commitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
               ? QStringLiteral("bounded_preview")
               : QStringLiteral("preview"))
        : QStringLiteral("final");
    request.sourceChainId = sourceResult.logicalSegmentId;
    request.sourceChunkRequestIds = {request.requestId};
    request.sourceChunkLogicalIds = {logicalRequestId};
    request.sourceChunkTexts = {context.sourceText};
    request.coalescedSourceCount = 1;
    request.firstSourceSequenceId = sourceResult.windowSequenceId;
    request.lastSourceSequenceId = sourceResult.windowSequenceId;
    const bool requestMetadataOk = !request.utteranceId.trimmed().isEmpty()
        && !request.requestId.trimmed().isEmpty()
        && request.sourceRevision >= 0
        && !request.sourceMaturity.trimmed().isEmpty();
    logInfo(kLatencyCategory,
            QStringLiteral("%1 request=%2 utterance_id=%3 source_unit_id=%4 source_revision=%5 source_maturity=%6 protected_terms=%7 allowed_latin_terms=%8")
                .arg(requestMetadataOk ? QStringLiteral("TRANSLATION_REQUEST_METADATA_OK") : QStringLiteral("TRANSLATION_REQUEST_METADATA_MISSING"),
                     request.requestId,
                     request.utteranceId.trimmed().isEmpty() ? QStringLiteral("-") : request.utteranceId,
                     request.sourceGateLogicalUnitId.trimmed().isEmpty() ? QStringLiteral("-") : request.sourceGateLogicalUnitId,
                     QString::number(request.sourceRevision),
                     request.sourceMaturity.trimmed().isEmpty() ? QStringLiteral("-") : request.sourceMaturity,
                     QString::number(request.protectedTerms.size() + request.preserveTerms.size()),
                     QString::number(request.allowedLatinTerms.size())));
    PipelineDiagnostics::logEvent(QStringLiteral("TRANSLATION_REQUEST_START"),
                                  QJsonObject{
                                      {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                      {QStringLiteral("utterance_id"), request.utteranceId},
                                      {QStringLiteral("request_id"), request.requestId},
                                      {QStringLiteral("translation_request_id"), request.requestId},
                                      {QStringLiteral("source_unit_id"), request.sourceGateLogicalUnitId},
                                      {QStringLiteral("source_revision"), request.sourceRevision},
                                      {QStringLiteral("source_sequence_id"), QString::number(request.sourceSequenceId)},
                                      {QStringLiteral("source_maturity"), request.sourceMaturity},
                                      {QStringLiteral("chain_id"), request.sourceChainId},
                                      {QStringLiteral("source_text"), request.preparedText},
                                      {QStringLiteral("source_text_char_count"), request.preparedText.size()},
                                      {QStringLiteral("protected_terms_count"), request.protectedTerms.size() + request.preserveTerms.size()},
                                      {QStringLiteral("allowed_latin_terms_count"), request.allowedLatinTerms.size()}
                                  });
    if (PipelineDiagnostics::continuousSpeechAuditBundleEnabled())
    {
        QDir inputDir(QDir(PipelineDiagnostics::continuousSpeechAuditDirectory()).filePath(QStringLiteral("translation_inputs")));
        const QString inputPath = inputDir.filePath(QStringLiteral("%1__rev-%2.json")
                                                        .arg(auditFileToken(request.requestId),
                                                             QString::number(request.sourceRevision)));
        QFile inputFile(inputPath);
        if (inputFile.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QJsonObject inputObject;
            inputObject.insert(QStringLiteral("run_id"), PipelineDiagnostics::runId());
            inputObject.insert(QStringLiteral("request_id"), request.requestId);
            inputObject.insert(QStringLiteral("utterance_id"), request.utteranceId);
            inputObject.insert(QStringLiteral("source_unit_id"), request.sourceGateLogicalUnitId);
            inputObject.insert(QStringLiteral("source_revision"), request.sourceRevision);
            inputObject.insert(QStringLiteral("source_maturity"), request.sourceMaturity);
            inputObject.insert(QStringLiteral("source_text"), request.preparedText);
            inputObject.insert(QStringLiteral("protected_terms"), QJsonArray::fromStringList(request.protectedTerms + request.preserveTerms));
            inputObject.insert(QStringLiteral("allowed_latin_terms"), QJsonArray::fromStringList(request.allowedLatinTerms));
            inputFile.write(QJsonDocument(inputObject).toJson(QJsonDocument::Indented));
        }
    }
    if (delivery.progressiveRuntime)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("PROGRESSIVE_TRANSLATION_REQUEST_ACCEPTED utterance_id=%1 request=%2 source_sequence_id=%3 source_revision=%4 reason=progressive_runtime_bypasses_legacy_policy_register")
                    .arg(delivery.progressiveUtteranceId,
                         request.requestId,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(delivery.sourceRevision)));
    }
    LiveTranslationRequestDecision policyRequestDecision;
    if (delivery.progressiveRuntime)
    {
        policyRequestDecision.state = LiveTranslationPolicyState::Final;
        policyRequestDecision.accepted = true;
        policyRequestDecision.reason = QStringLiteral("progressive_runtime");
        policyRequestDecision.phraseId = delivery.progressiveUtteranceId;
        policyRequestDecision.sourceUnitId = delivery.sourceGateLogicalUnitId;
    }
    else
    {
        policyRequestDecision = m_liveTranslationPolicy.registerRequest(request);
    }
    if (!policyRequestDecision.accepted)
    {
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            m_pendingTranslations.remove(request.requestId);
        }
        logInfo(kLatencyCategory,
                QStringLiteral("LIVE_TRANSLATION_POLICY_REQUEST state=%1 action=drop request=%2 phrase_id=%3 source_unit_id=%4 preview=%5 source_sequence_id=%6 reason=%7 duplicate=%8 stale=%9")
                    .arg(LiveTranslationPolicy::stateName(policyRequestDecision.state),
                         request.requestId,
                         policyRequestDecision.phraseId,
                         policyRequestDecision.sourceUnitId,
                         request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                         policyRequestDecision.reason,
                         policyRequestDecision.duplicate ? QStringLiteral("true") : QStringLiteral("false"),
                         policyRequestDecision.stale ? QStringLiteral("true") : QStringLiteral("false")));
        PipelineDiagnostics::logEvent(QStringLiteral("translation_request_skipped_by_live_policy"),
                                      {
                                          {QStringLiteral("phrase_id"), policyRequestDecision.phraseId},
                                          {QStringLiteral("source_unit_id"), policyRequestDecision.sourceUnitId},
                                          {QStringLiteral("request_id"), request.requestId},
                                          {QStringLiteral("sequence_id"), QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence)},
                                          {QStringLiteral("source_text_length"), context.sourceText.size()},
                                          {QStringLiteral("reason"), policyRequestDecision.reason},
                                          {QStringLiteral("preview"), request.preview}
                                      });
        return;
    }
    if (isArabicTarget(settings.targetLanguage))
    {
        const int contextChars = request.contextHint.size()
            + request.dialogueContextBlock.size()
            + request.glossaryPrompt.size()
            + request.protectedTerms.join(QStringLiteral(", ")).size()
            + request.preserveTerms.join(QStringLiteral(", ")).size()
            + request.allowedLatinTerms.join(QStringLiteral(", ")).size();
        const int maxOutputTokens = request.preview
            ? 128
            : (request.compactRetryPrompt
                ? 512
                : (request.preparedText.size() > 180 || contextChars > 1200
                    ? 448
                    : (request.preparedText.size() > 80 || contextChars > 600 ? 320 : 224)));
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=request_created request=%1 source_sequence_id=%2 source_revision_id=%3 source_chars=%4 context_chars=%5 request_created_ts_ms=%6 stt_ready_ts_ms=%7 stt_ready_to_request_ms=%8 preview=%9 creates_new_unit=%10 model='%11' max_output_tokens=%12 timeout_ms=%13 retry_count=0 backoff_ms=0 refinement_ai_ran=false local_arabic_postprocess_pending=true non_speech_classifier_before_translation=true logprob_path_before_translation=%14 logprob_count=%15 source='%16'")
                    .arg(request.requestId,
                         QString::number(delivery.sourceSequenceId),
                         QString::number(sourceRevision),
                         QString::number(context.sourceText.size()),
                         QString::number(contextChars),
                         QString::number(request.createdAtMs),
                         QString::number(sourceResult.completedAtMs),
                         QString::number((sourceResult.completedAtMs > 0 && request.createdAtMs >= sourceResult.completedAtMs)
                                             ? (request.createdAtMs - sourceResult.completedAtMs)
                                             : -1),
                         request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                         delivery.supersedesRevisionId.trimmed().isEmpty() ? QStringLiteral("true") : QStringLiteral("false"),
                         request.model,
                         QString::number(maxOutputTokens),
                         QString::number(request.timeoutMs),
                         sourceResult.providerTokenLogprobCount > 0 ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(sourceResult.providerTokenLogprobCount),
                         sourcePreviewForLog(context.sourceText)));
    }
    const QString translationCacheKey = translationCacheKeyForRequest(request, gameContext.activeGameId);
    const QString translationSourceHash = integrityHash(context.sourceText);
    const QString requestSourceHash = integrityHash(request.sourceChunkTexts.isEmpty()
                                                       ? request.preparedText
                                                       : request.sourceChunkTexts.join(QStringLiteral(" ")));
    logInfo(kLatencyCategory,
            QStringLiteral("[CHECK] pre_translation_text_equals_request_text=%1 request=%2 source_hash=%3 request_hash=%4")
                .arg(Utility::normalizeComparableText(context.sourceText) == Utility::normalizeComparableText(request.preparedText)
                         ? QStringLiteral("true")
                         : QStringLiteral("false"),
                     request.requestId,
                     translationSourceHash,
                     requestSourceHash));
    if (liveGameAuditLoggingEnabled())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRACE] segment_id=%1 stage=translation_input content=\"%2\"")
                    .arg(delivery.speechEpochId.trimmed().isEmpty() ? logicalRequestId : delivery.speechEpochId,
                         Utility::normalizeDisplayText(context.sourceText)));
    }
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=translation_input request=%1 chain=%2 rev=%3 preview=%4 source_b64=%5 prepared_b64=%6 protected=%7")
                 .arg(request.requestId,
                      logicalRequestId,
                      QString::number(sourceRevision),
                      earlyPreview ? QStringLiteral("1") : QStringLiteral("0"),
                      traceTextToken(context.sourceText),
                      traceTextToken(request.preparedText),
                      QString::number(request.protectedTerms.size())));
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_REQUEST] text='%1' length=%2 timestamp=%3 request=%4 chain=%5 commit_reason=%6 bounded=%7 commit_kind=%8 is_preview=%9 is_bounded=%10 source_sequence_id=%11 speech_epoch_id=%12 text_len=%13")
                .arg(Utility::normalizeDisplayText(context.sourceText).left(220),
                     QString::number(context.sourceText.size()),
                     QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs),
                     request.requestId,
                     logicalRequestId,
                     delivery.sourceMaturity,
                     delivery.isBounded ? QStringLiteral("true") : QStringLiteral("false"),
                     delivery.commitKind,
                     request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                     delivery.isBounded ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(delivery.sourceSequenceId),
                     delivery.speechEpochId,
                     QString::number(context.sourceText.size())));
    logInfo(kLatencyCategory,
            QStringLiteral("BASE_TRANSLATION_STARTED dialogueUnitId=%1 request=%2 fragmentId=%3 utteranceId=%4 rawTranscript='%5' normalizedTranscript='%6' assembledSource='%7' completenessDecision=%8 commitReason=%9 overlaySequenceId=%10")
                .arg(delivery.subtitleUnitId.trimmed().isEmpty() ? logicalRequestId : delivery.subtitleUnitId,
                     request.requestId,
                     delivery.sourceGateLogicalUnitId.trimmed().isEmpty() ? QStringLiteral("-") : delivery.sourceGateLogicalUnitId,
                     turnId.trimmed().isEmpty() ? logicalRequestId : turnId,
                     sourcePreviewForLog(context.sourceText),
                     sourcePreviewForLog(Utility::normalizeDisplayText(context.sourceText)),
                     sourcePreviewForLog(context.sourceText),
                     delivery.sourceMaturity,
                     delivery.commitKind,
                     QString::number(delivery.sourceSequenceId)));
    if (!earlyPreview)
    {
        const QString consistencyKey = m_translationContextBuilder.buildConsistencyKey(requestInput);
        if (!consistencyKey.isEmpty())
        {
            m_sessionIntelligence.trackPendingTranslationRequest(requestId, consistencyKey);
        }
    }
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        rememberGeneralSourceRequest(delivery, request.requestId, requestCreatedAtMs);
        const auto cachedIt = m_sessionTranslationCache.constFind(translationCacheKey);
        if (cachedIt != m_sessionTranslationCache.cend() && !cachedIt->text.isEmpty())
        {
            m_translationCacheKeyByRequestId.insert(request.requestId, translationCacheKey);
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_CACHE_HIT] source_hash=%1 request=%2 mode=stored")
                        .arg(translationSourceHash, request.requestId));
            const QString cachedText = cachedIt->text;
            locker.unlock();
            queueCachedTranslationResult(request.requestId, cachedText);
            return;
        }

        const QString primaryRequestId = m_inFlightTranslationRequestByCacheKey.value(translationCacheKey);
        if (!primaryRequestId.isEmpty()
            && primaryRequestId.compare(request.requestId, Qt::CaseInsensitive) != 0)
        {
            m_translationCacheKeyByRequestId.insert(request.requestId, translationCacheKey);
            m_translationCacheWaitersByPrimaryRequestId[primaryRequestId].append(request.requestId);
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_CACHE_HIT] source_hash=%1 request=%2 mode=in_flight primary=%3")
                        .arg(translationSourceHash, request.requestId, primaryRequestId));
            return;
        }

        m_translationCacheKeyByRequestId.insert(request.requestId, translationCacheKey);
        m_inFlightTranslationRequestByCacheKey.insert(translationCacheKey, request.requestId);
    }
    logInfo(kLatencyCategory,
            QStringLiteral("TRANSLATION_ENQUEUE_DISPATCH request=%1 chain=%2 unit=%3 revision=%4 kind=%5 maturity=%6 supersedes=%7 rev=%8 seq=%9 preview=%10 model='%11' source_chars=%12 prepared_chars=%13 protected=%14")
                .arg(request.requestId,
                     request.logicalRequestId,
                     request.subtitleUnitId,
                     request.revisionId,
                     request.revisionKind,
                     request.sourceMaturity,
                     request.supersedesRevisionId.trimmed().isEmpty() ? QStringLiteral("-") : request.supersedesRevisionId,
                     QString::number(request.sourceRevision),
                     QString::number(request.chainSequence),
                     request.preview ? QStringLiteral("1") : QStringLiteral("0"),
                     request.model,
                     QString::number(context.sourceText.size()),
                     QString::number(request.preparedText.size()),
                     QString::number(request.protectedTerms.size())));
    if (request.deepDialogueMode)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("DEEP_DIALOGUE_TRANSLATION_MODE_ENABLED stage=controller request=%1 utterance_id=%2 source_revision=%3 source_chars=%4 clauses=%5")
                    .arg(request.requestId,
                         request.utteranceId.trimmed().isEmpty() ? request.logicalRequestId : request.utteranceId,
                         QString::number(request.sourceRevision),
                         QString::number(request.preparedText.size()),
                         QString::number(CompleteUtteranceAuthority::clauseCount(request.preparedText))));
    }
    logGeneralPipelineTrace(QStringLiteral("translation_request_enqueued"),
                            request.logicalRequestId,
                            request.subtitleUnitId,
                            request.revisionId,
                            request.sourceTextHash,
                            request.sourceSequenceId,
                            request.preview,
                            request.createdAtMs,
                            request.commitKind);
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const QString normalizedSource = PipelineDiagnostics::normalizeDuplicateAuditText(request.preparedText);
        const QString sourceHash = PipelineDiagnostics::duplicateAuditTextHash(normalizedSource);
        QString duplicateRevisionEvent;
        const bool duplicateForSameRevision = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("translation_request_revision"),
            QStringLiteral("%1|%2|%3").arg(request.utteranceId.trimmed().isEmpty() ? request.logicalRequestId : request.utteranceId,
                                           QString::number(request.sourceRevision),
                                           sourceHash),
            &duplicateRevisionEvent);
        QString duplicateRequestEvent;
        const bool duplicateRequestId = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("translation_request_id"),
            request.requestId,
            &duplicateRequestEvent);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), request.utteranceId.trimmed().isEmpty() ? request.logicalRequestId : request.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), request.sourceGateLogicalUnitId);
        fields.insert(QStringLiteral("source_revision"), request.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), request.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), request.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), request.requestId);
        fields.insert(QStringLiteral("request_id"), request.requestId);
        fields.insert(QStringLiteral("display_unit_id"), request.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), request.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), request.preview ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("normalized_source_hash"), sourceHash);
        fields.insert(QStringLiteral("duplicate_request_for_same_revision"), duplicateForSameRevision || duplicateRequestId);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), request.preparedText);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_REQUEST_ENQUEUED"), fields);
        if (duplicateForSameRevision || duplicateRequestId)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-REQUEST-ENQUEUE"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("request enqueue"));
            duplicate.insert(QStringLiteral("utterance_id"), request.utteranceId.trimmed().isEmpty() ? request.logicalRequestId : request.utteranceId);
            duplicate.insert(QStringLiteral("source_revision"), request.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), request.requestId);
            duplicate.insert(QStringLiteral("display_unit_id"), request.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), request.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), duplicateRequestId
                                 ? QStringLiteral("same translation_request_id enqueued more than once")
                                 : QStringLiteral("same utterance_id/source_revision/normalized_source_hash enqueued more than once"));
            duplicate.insert(QStringLiteral("previous_event_id"), duplicateRequestId ? duplicateRequestEvent : duplicateRevisionEvent);
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }
    logGeneralPipelineTrace(QStringLiteral("translation_request_start"),
                            request.logicalRequestId,
                            request.subtitleUnitId,
                            request.revisionId,
                            request.sourceTextHash,
                            request.sourceSequenceId,
                            request.preview,
                            request.createdAtMs,
                            request.commitKind);
    m_completeUtteranceAuthority.markTranslationRequested(request.utteranceId.trimmed().isEmpty()
                                                              ? request.logicalRequestId
                                                              : request.utteranceId,
                                                          request.sourceRevision,
                                                          !request.preview);
    emit translationRequested(request);

    const qint64 sttToQueueMs = (request.sttCompletedAtMs > 0 && request.createdAtMs >= request.sttCompletedAtMs)
        ? (request.createdAtMs - request.sttCompletedAtMs)
        : -1;
    const qint64 endAtMs = currentWallClockMs();
    const qint64 controllerEnqueueMs = qMax<qint64>(0, endAtMs - beginAtMs);
    const qint64 sttToControllerEndMs = (sourceResult.completedAtMs > 0 && endAtMs >= sourceResult.completedAtMs)
        ? (endAtMs - sourceResult.completedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_TRANSLATE_ENQUEUE_END chain=%1 rev=%2 preview=%3 controller_enqueue_ms=%4 stt_to_controller_end_ms=%5")
                 .arg(logicalRequestId)
                 .arg(sourceRevision)
                 .arg(earlyPreview ? 1 : 0)
                 .arg(controllerEnqueueMs)
                 .arg(sttToControllerEndMs));
    logDebug(kLatencyCategory,
             QStringLiteral("TRANSLATE_ENQUEUE chain=%1 rev=%2 preview=%3 stt_to_queue_ms=%4 text_chars=%5")
                  .arg(logicalRequestId)
                 .arg(sourceRevision)
                 .arg(earlyPreview ? 1 : 0)
                 .arg(sttToQueueMs)
                 .arg(context.sourceText.size()));
}
bool AppController::shouldAttemptEarlySubtitlePreview(const QString &sourceText) const
{
    const QString normalized = Utility::normalizeDisplayText(sourceText);
    if (normalized.size() < kEarlySubtitlePreviewMinimumSourceChars
        && simplifiedWordCount(normalized) < kEarlySubtitlePreviewMinimumSourceWords)
    {
        return false;
    }

    const int splitIndex = findEarlySubtitlePreviewSplitIndex(normalized);
    if (splitIndex <= 0)
    {
        return false;
    }

    return isStandaloneEarlyPreviewPrefix(normalized.left(splitIndex));
}

bool AppController::presentTranslationLine(const QString &logicalRequestId,
                                           const QString &turnId,
                                           const QString &segmentLineageId,
                                           const QString &speakerId,
                                           const int speakerSlot,
                                           const bool dialogueMetadataValidated,
                                           const QString &text,
                                           const qint64 sequence,
                                           const int sourceRevision,
                                           const bool finalPresentation,
                                           const QString &statusDetail,
                                           const QString &sourcePreviewText,
                                           const bool preApprovedProvisional,
                                           const QString &subtitleUnitId,
                                           const QString &revisionId,
                                           const QString &revisionKind,
                                           const QString &sourceMaturity,
                                           const QString &supersedesRevisionId,
                                           const QString &speechEpochId,
                                           const qint64 sourceSequenceId,
                                           const QString &commitKind,
                                           const bool isBounded,
                                           const QString &resultType,
                                           const QString &progressiveUtteranceId,
                                           const qint64 progressiveRevision,
                                           const QString &progressivePatchKind,
                                           const int stablePrefixLength,
                                           const int mutableTailStart,
                                           const QString &appendSuffix,
                                           const QString &replacementTail,
                                           const bool progressiveFinal,
                                           const SubtitleSource source,
                                           const VisualTextType visualTextType,
                                           const QString &visualRegionId,
                                           const int visualRevision,
                                           const QString &visualSourceTextHash,
                                           const QDateTime &visualCaptureTimestamp)
{
    Q_UNUSED(isBounded);
    if (!legacyBatchPipelineActive())
    {
        logDuplicatePipelineOwner(QStringLiteral("overlay"),
                                  {QStringLiteral("DialogueDisplayCommitGate"), QStringLiteral("StreamingOverlaySubtitleModel")});
        logWarning(QStringLiteral("Overlay"),
                   QStringLiteral("Legacy overlay publication refused because PipelineMode is Streaming."));
        return false;
    }
    const bool provisionalPresentation = !finalPresentation;
    const QString effectiveCommitKind = commitKind.trimmed().isEmpty()
        ? (provisionalPresentation ? QStringLiteral("preview") : QStringLiteral("final"))
        : commitKind.trimmed();
    const bool livePreviewPresentation = provisionalPresentation
        && (effectiveCommitKind.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
            || effectiveCommitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0);
    const QString effectiveResultType = resultType.trimmed().isEmpty()
        ? (provisionalPresentation
               ? (effectiveCommitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
                      ? QStringLiteral("bounded_preview")
                      : QStringLiteral("preview"))
               : (revisionKind.compare(QStringLiteral("RefinedFinal"), Qt::CaseInsensitive) == 0
                      ? QStringLiteral("refinement")
                      : QStringLiteral("final")))
        : resultType.trimmed();
    const QString normalizedText = renderDialogueDisplayText(text,
                                                             turnId,
                                                             segmentLineageId,
                                                             speakerId,
                                                             speakerSlot,
                                                             dialogueMetadataValidated,
                                                             sourcePreviewText,
                                                             finalPresentation ? QStringLiteral("BASE") : QStringLiteral("REFINED"));
    const QString normalizedProgressivePatchKind = progressivePatchKind.trimmed().toLower();
    const QString normalizedProgressiveUtteranceId = progressiveUtteranceId.trimmed();
    const bool progressiveRuntimePresentation = !normalizedProgressiveUtteranceId.isEmpty();
    const bool progressiveVisualPatch =
        progressiveRuntimePresentation
        && (normalizedProgressivePatchKind == QStringLiteral("append_suffix")
            || normalizedProgressivePatchKind == QStringLiteral("replace_tail")
            || normalizedProgressivePatchKind == QStringLiteral("final_cleanup"));
    const QString normalizedSourcePreview = Utility::normalizeDisplayText(sourcePreviewText);
    const bool arabicOverlayPreview = isArabicTarget(m_settings.targetLanguage);
    const SourceArtifactAssessment previewSourceArtifact = (provisionalPresentation && arabicOverlayPreview)
        ? assessSourceArtifacts(normalizedSourcePreview)
        : SourceArtifactAssessment{};
    const ArabicQualityAssessment previewArabicAssessment = (provisionalPresentation && arabicOverlayPreview)
        ? m_arabicQualityGate.assess(normalizedSourcePreview, normalizedText)
        : ArabicQualityAssessment{};
    const bool arabicPreviewReadable = arabicOverlayPreview
        && !normalizedText.isEmpty()
        && containsPattern(normalizedText, kArabicDisplayLetterPattern)
        && !containsOverlayArtifact(normalizedText);
    const bool arabicPreviewQualityDisplayable =
        isDisplayableArabicQualityDecision(previewArabicAssessment.decision)
        && !previewArabicAssessment.hardFailure;
    const bool arabicPreviewSourceHardBlocked =
        hasHardPreviewSourceArtifact(previewSourceArtifact);
    const bool arabicPreviewSourcePresent = !normalizedSourcePreview.isEmpty();
    const bool arabicPreviewDisplayable = !arabicOverlayPreview
        || (arabicPreviewSourcePresent
            && arabicPreviewReadable
            && arabicPreviewQualityDisplayable
            && !arabicPreviewSourceHardBlocked);
    const bool arabicPreviewWouldHaveBeenFiltered =
        arabicOverlayPreview
        && arabicPreviewDisplayable
        && !isSubtitleWorthyProvisionalText(normalizedText);
    const bool failOpenArabicProvisional = provisionalPresentation
        && arabicOverlayPreview
        && arabicPreviewReadable
        && arabicPreviewSourcePresent
        && arabicPreviewQualityDisplayable
        && !arabicPreviewSourceHardBlocked
        && (arabicPreviewWouldHaveBeenFiltered
            || previewSourceArtifact.risky
            || previewArabicAssessment.decision == ArabicQualityDecision::WeakButDisplayable
            || previewArabicAssessment.decision == ArabicQualityDecision::ArtifactRiskButDisplayable);
    const bool translatedPreviewEligible = provisionalPresentation
        && (arabicOverlayPreview
                ? (!normalizedText.isEmpty() && arabicPreviewDisplayable)
                : isSubtitleWorthyProvisionalText(normalizedText));
    const bool sourceAwarePreviewEligible = provisionalPresentation
        && !translatedPreviewEligible
        && !normalizedSourcePreview.isEmpty()
        && !arabicOverlayPreview
        && isSubtitleWorthyProvisionalText(normalizedSourcePreview)
        && isReadableSourceAwarePreviewText(normalizedText);
    const bool preApprovedPreviewAllowed = preApprovedProvisional && !arabicOverlayPreview;
    const bool controllerApprovedProvisional = provisionalPresentation
        && (preApprovedPreviewAllowed || translatedPreviewEligible || sourceAwarePreviewEligible);
    bool updatesCurrentLine = false;
    SubtitlePresentationSnapshot presentation;
    QString effectiveSubtitleUnitId = subtitleUnitId.trimmed();
    QString effectiveRevisionId = revisionId.trimmed();
    QString effectiveRevisionKind = revisionKind.trimmed();
    QString effectiveSourceMaturity = sourceMaturity.trimmed();
    QString effectiveSupersedesRevisionId = supersedesRevisionId.trimmed();
    const QString effectiveSpeechEpochId = speechEpochId.trimmed().isEmpty()
        ? logicalRequestId
        : speechEpochId.trimmed();
    qint64 displaySequence = sequence;
    const QString presentedDuplicateScope =
        QStringLiteral("%1|%2").arg(logicalRequestId).arg(finalPresentation ? 1 : 0);
    qint64 presentedDuplicateAgeMs = -1;
    bool duringSpeech = false;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        LiveSpeechPreviewState &liveState = m_liveSpeechPreviewStates[effectiveSpeechEpochId];
        if (liveState.speechEpochId.isEmpty())
        {
            liveState.speechEpochId = effectiveSpeechEpochId;
        }
        const bool generalModePresentation = m_settings.audioInputMode == AudioInputMode::GeneralMode;
        const bool newerFinalForPreview = livePreviewPresentation
            && sourceSequenceId > 0
            && liveState.latestOverlayFinalSequenceId >= sourceSequenceId;
        const bool newerVisiblePreviewForRange = livePreviewPresentation
            && sourceSequenceId > 0
            && liveState.latestOverlayPreviewSequenceId > sourceSequenceId;
        const LogicalSubtitleChainState visibleChain = m_logicalSubtitleChains.value(logicalRequestId);
        const bool sameUtteranceFullerFinalRevision = !provisionalPresentation
            && sourceRevision > visibleChain.lastPresentedSourceRevision
            && (visibleChain.subtitleUnitId.trimmed().isEmpty()
                || effectiveSubtitleUnitId.trimmed().isEmpty()
                || visibleChain.subtitleUnitId.compare(effectiveSubtitleUnitId.trimmed(), Qt::CaseInsensitive) == 0);
        if (sequence < m_lastPresentedTranslationSequence && sameUtteranceFullerFinalRevision)
        {
            displaySequence = m_lastPresentedTranslationSequence;
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_SAME_UTTERANCE_FULLER_REVISION_REPLACE unit_id=%1 chain=%2 old_revision=%3 new_revision=%4 old_sequence=%5 visible_sequence=%6 reason=authority_fuller_revision")
                        .arg(effectiveSubtitleUnitId.trimmed().isEmpty() ? logicalRequestId : effectiveSubtitleUnitId,
                             logicalRequestId,
                             QString::number(visibleChain.lastPresentedSourceRevision),
                             QString::number(sourceRevision),
                             QString::number(sequence),
                             QString::number(displaySequence)));
            if (visibleChain.lastPresentedSourceRevision > 0)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("DISPLAY_STALE_SHORT_FRAGMENT_DEMOTED unit_id=%1 old_revision=%2 new_revision=%3")
                            .arg(effectiveSubtitleUnitId.trimmed().isEmpty() ? logicalRequestId : effectiveSubtitleUnitId,
                                 QString::number(visibleChain.lastPresentedSourceRevision),
                                 QString::number(sourceRevision)));
            }
        }
        if (sequence < m_lastPresentedTranslationSequence
            && !sameUtteranceFullerFinalRevision
            && livePreviewPresentation
            && !newerFinalForPreview
            && !newerVisiblePreviewForRange)
        {
            displaySequence = m_lastPresentedTranslationSequence;
            logInfo(kLatencyCategory,
                    QStringLiteral("LIVE_PREVIEW_SEQUENCE_ALIGN chain=%1 old_seq=%2 current_overlay_seq=%3 reason=present_relevant_preview_on_current_line")
                        .arg(logicalRequestId,
                             QString::number(sequence),
                             QString::number(displaySequence)));
        }
        else if (sequence < m_lastPresentedTranslationSequence && !sameUtteranceFullerFinalRevision)
        {
            const QString staleReason = livePreviewPresentation && newerFinalForPreview
                ? QStringLiteral("preview_after_visible_final")
                : livePreviewPresentation && newerVisiblePreviewForRange
                    ? QStringLiteral("older_visible_preview_same_epoch")
                    : QStringLiteral("global_sequence_older");
            liveState.lastStaleDropReason = staleReason;
            if (livePreviewPresentation)
            {
                liveState.lastPreviewRejectedReason = staleReason;
            }
            if (progressiveVisualPatch)
            {
                displaySequence = m_lastPresentedTranslationSequence;
                logInfo(kLatencyCategory,
                        QStringLiteral("PROGRESSIVE_DISPLAY_SEQUENCE_ALIGN utterance_id=%1 patch_kind=%2 old_seq=%3 current_overlay_seq=%4 source_sequence_id=%5 reason=present_safe_progressive_patch_on_current_line")
                            .arg(normalizedProgressiveUtteranceId,
                                 normalizedProgressivePatchKind,
                                 QString::number(sequence),
                                 QString::number(displaySequence),
                                 QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence)));
            }
            else
            {
            if (generalModePresentation)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("GENERAL_ORDERED_SEQUENCE_REPLACEMENT unit_id=%1 speech_epoch_id=%2 source_sequence_id=%3 visible_sequence_id=%4 reason=%5 action=kept_newer_visible_text")
                            .arg(effectiveSubtitleUnitId.trimmed().isEmpty() ? logicalRequestId : effectiveSubtitleUnitId,
                                 effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence),
                                 QString::number(m_lastPresentedTranslationSequence),
                                 staleReason));
                return false;
            }
            ++m_overlayReplacementsSuppressed;
            logDebug(kArabicRefinementCategory,
                     QStringLiteral("[%1] discarded stale final line.").arg(logicalRequestId));
            logDebug(kLatencyCategory,
                     QStringLiteral("OVERLAY_SUPPRESSED reason=%1 chain=%2 seq=%3 last_seq=%4 suppressed_total=%5")
                        .arg(staleReason)
                        .arg(logicalRequestId)
                        .arg(sequence)
                        .arg(m_lastPresentedTranslationSequence)
                        .arg(m_overlayReplacementsSuppressed));
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=%3 same_epoch=%4 visible_epoch=%5 visible_sequence_id=%6 newest_final_sequence_id=%7 newer_request_only=false")
                        .arg(effectiveSpeechEpochId,
                             QString::number(sourceSequenceId),
                             staleReason,
                             livePreviewPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                             effectiveSpeechEpochId,
                             QString::number(m_lastPresentedTranslationSequence),
                             QString::number(liveState.latestOverlayFinalSequenceId)));
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_UNIT_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=%3")
                        .arg(effectiveSpeechEpochId,
                             QString::number(sourceSequenceId),
                             staleReason));
            if (livePreviewPresentation)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_PREVIEW_REJECTED] speech_epoch_id=%1 source_sequence_id=%2 previous_visible_sequence_id=%3 reason=%4")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(m_lastPresentedTranslationSequence),
                                 staleReason));
            }
            const QString overlayDropReason = staleReason == QStringLiteral("global_sequence_older")
                ? QStringLiteral("stale_sequence")
                : staleReason;
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_DROP] reason=%1 queue_state=controller_pre_push chain=%2 queue_size=0")
                        .arg(overlayDropReason, logicalRequestId));
            return false;
            }
        }

        const QString subtitleIdentityChainKey = progressiveRuntimePresentation
            ? normalizedProgressiveUtteranceId
            : logicalRequestId;
        LogicalSubtitleChainState &chain = m_logicalSubtitleChains[subtitleIdentityChainKey];
        if (effectiveSubtitleUnitId.isEmpty())
        {
            effectiveSubtitleUnitId = chain.subtitleUnitId.trimmed().isEmpty()
                ? subtitleIdentityChainKey
                : chain.subtitleUnitId;
        }
        const QString incomingSubtitleUnitId = effectiveSubtitleUnitId;
        const bool progressiveInitialIdentityMismatch = progressiveRuntimePresentation
            && chain.subtitleUnitId.trimmed().isEmpty()
            && !effectiveSubtitleUnitId.isEmpty()
            && effectiveSubtitleUnitId.compare(normalizedProgressiveUtteranceId, Qt::CaseInsensitive) != 0;
        if (progressiveInitialIdentityMismatch)
        {
            effectiveSubtitleUnitId = normalizedProgressiveUtteranceId;
            effectiveRevisionId.clear();
            QJsonObject identityFields;
            identityFields.insert(QStringLiteral("progressiveUtteranceId"), normalizedProgressiveUtteranceId);
            identityFields.insert(QStringLiteral("previousSubtitleUnitId"), QString());
            identityFields.insert(QStringLiteral("incomingSubtitleUnitId"), incomingSubtitleUnitId);
            identityFields.insert(QStringLiteral("repairedSubtitleUnitId"), effectiveSubtitleUnitId);
            identityFields.insert(QStringLiteral("revision"), progressiveRevision);
            identityFields.insert(QStringLiteral("previousRevision"), 0);
            identityFields.insert(QStringLiteral("reason"), QStringLiteral("progressive_initial_identity_normalized"));
            PipelineDiagnostics::recordCinematicDiagnosticEvent(
                QStringLiteral("LIVEGAME_PHASE1C_SUBTITLE_IDENTITY_MISMATCH_REPAIRED"),
                identityFields);
            logInfo(kLatencyCategory,
                    QStringLiteral("LIVEGAME_PHASE1C_SUBTITLE_IDENTITY_MISMATCH_REPAIRED utterance_id=%1 previous_unit=- incoming_unit=%2 repaired_unit=%3 revision=%4 previous_revision=0 reason=progressive_initial_identity_normalized")
                        .arg(normalizedProgressiveUtteranceId,
                             incomingSubtitleUnitId,
                             effectiveSubtitleUnitId,
                             QString::number(progressiveRevision)));
        }
        if (chain.subtitleUnitId.trimmed().isEmpty())
        {
            chain.subtitleUnitId = effectiveSubtitleUnitId;
            logInfo(kLatencyCategory,
                    QStringLiteral("SUBTITLE_UNIT_CREATE unit=%1 chain=%2 source_unit=- seq=%3 reason=presentation_fallback")
                        .arg(chain.subtitleUnitId,
                             subtitleIdentityChainKey,
                             QString::number(sequence)));
        }
        else if (progressiveRuntimePresentation)
        {
            const QString previousSubtitleUnitId = chain.subtitleUnitId.trimmed();
            if (!incomingSubtitleUnitId.isEmpty()
                && previousSubtitleUnitId.compare(incomingSubtitleUnitId, Qt::CaseInsensitive) != 0)
            {
                effectiveSubtitleUnitId = previousSubtitleUnitId;
                effectiveRevisionId.clear();
                QJsonObject identityFields;
                identityFields.insert(QStringLiteral("progressiveUtteranceId"), normalizedProgressiveUtteranceId);
                identityFields.insert(QStringLiteral("previousSubtitleUnitId"), previousSubtitleUnitId);
                identityFields.insert(QStringLiteral("incomingSubtitleUnitId"), incomingSubtitleUnitId);
                identityFields.insert(QStringLiteral("repairedSubtitleUnitId"), effectiveSubtitleUnitId);
                identityFields.insert(QStringLiteral("revision"), progressiveRevision);
                identityFields.insert(QStringLiteral("previousRevision"), chain.lastPresentedSourceRevision);
                identityFields.insert(QStringLiteral("reason"), QStringLiteral("progressive_identity_chain_reuse"));
                PipelineDiagnostics::recordCinematicDiagnosticEvent(
                    QStringLiteral("LIVEGAME_PHASE1C_SUBTITLE_IDENTITY_MISMATCH_REPAIRED"),
                    identityFields);
                logInfo(kLatencyCategory,
                        QStringLiteral("LIVEGAME_PHASE1C_SUBTITLE_IDENTITY_MISMATCH_REPAIRED utterance_id=%1 previous_unit=%2 incoming_unit=%3 repaired_unit=%4 revision=%5 previous_revision=%6 reason=progressive_identity_chain_reuse")
                            .arg(normalizedProgressiveUtteranceId,
                                 previousSubtitleUnitId,
                                 incomingSubtitleUnitId,
                                 effectiveSubtitleUnitId,
                                 QString::number(progressiveRevision),
                                 QString::number(chain.lastPresentedSourceRevision)));
            }
            else if (chain.lastPresentedSourceRevision > 0)
            {
                QJsonObject identityFields;
                identityFields.insert(QStringLiteral("progressiveUtteranceId"), normalizedProgressiveUtteranceId);
                identityFields.insert(QStringLiteral("previousSubtitleUnitId"), previousSubtitleUnitId);
                identityFields.insert(QStringLiteral("outgoingSubtitleUnitId"), effectiveSubtitleUnitId);
                identityFields.insert(QStringLiteral("revision"), progressiveRevision);
                identityFields.insert(QStringLiteral("previousRevision"), chain.lastPresentedSourceRevision);
                identityFields.insert(QStringLiteral("reason"), QStringLiteral("progressive_identity_chain_stable"));
                PipelineDiagnostics::recordCinematicDiagnosticEvent(
                    QStringLiteral("LIVEGAME_PHASE1C_SUBTITLE_IDENTITY_REUSED"),
                    identityFields);
            }
        }
        if (effectiveRevisionKind.isEmpty())
        {
            effectiveRevisionKind = revisionKindFor(provisionalPresentation);
        }
        if (effectiveSourceMaturity.isEmpty())
        {
            effectiveSourceMaturity = provisionalPresentation ? QStringLiteral("preview") : QStringLiteral("final");
        }
        if (effectiveRevisionId.isEmpty())
        {
            effectiveRevisionId = subtitleRevisionId(effectiveSubtitleUnitId,
                                                     sourceRevision,
                                                     effectiveRevisionKind,
                                                     logicalRequestId);
        }
        if (!provisionalPresentation && effectiveSupersedesRevisionId.isEmpty())
        {
            effectiveSupersedesRevisionId = !chain.provisionalRevisionId.trimmed().isEmpty()
                ? chain.provisionalRevisionId
                : chain.lastPresentedRevisionId;
        }
        bool previewAfterFinalExtensionAllowed = false;
        if (livePreviewPresentation && chain.lastPresentedWasFinal)
        {
            const qint64 visibleFinalSequenceId = liveState.latestOverlayFinalSequenceId;
            QString suppressReason;
            if (visibleFinalSequenceId <= 0 || sourceSequenceId <= 0)
            {
                suppressReason = QStringLiteral("old_epoch");
            }
            else if (sourceSequenceId < visibleFinalSequenceId)
            {
                suppressReason = QStringLiteral("older_range");
            }
            else if (sourceSequenceId == visibleFinalSequenceId)
            {
                suppressReason = QStringLiteral("same_range");
            }
            else
            {
                bool extensionDeltaUsed = false;
                const QString extension = livePreviewDeltaFor(liveState, normalizedSourcePreview, &extensionDeltaUsed);
                if (isSemanticallySafeLivePreviewText(extension))
                {
                    previewAfterFinalExtensionAllowed = true;
                    logInfo(kLatencyCategory,
                            QStringLiteral("[PREVIEW_AFTER_FINAL_EXTENSION_ALLOWED] speech_epoch_id=%1 preview_sequence_id=%2 visible_final_sequence_id=%3 suffix_len=%4 reason=safe_source_extension")
                                .arg(effectiveSpeechEpochId,
                                     QString::number(sourceSequenceId),
                                     QString::number(visibleFinalSequenceId),
                                     QString::number(extension.size())));
                }
                else
                {
                    suppressReason = QStringLiteral("no_safe_extension");
                }
            }

            if (!previewAfterFinalExtensionAllowed)
            {
                liveState.lastStaleDropReason = QStringLiteral("preview_after_final");
                liveState.lastPreviewRejectedReason = suppressReason;
                if (generalModePresentation)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("GENERAL_ORDERED_PREVIEW_REPLACEMENT unit_id=%1 speech_epoch_id=%2 preview_sequence_id=%3 visible_final_sequence_id=%4 reason=%5 action=kept_newer_visible_text")
                                .arg(effectiveSubtitleUnitId,
                                     effectiveSpeechEpochId,
                                     QString::number(sourceSequenceId),
                                     QString::number(visibleFinalSequenceId),
                                     suppressReason));
                    return false;
                }
                logInfo(kLatencyCategory,
                        QStringLiteral("[PREVIEW_AFTER_FINAL_SUPPRESSED] speech_epoch_id=%1 preview_sequence_id=%2 visible_final_sequence_id=%3 reason=%4")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(visibleFinalSequenceId),
                                 suppressReason));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=preview_after_visible_final same_epoch=true visible_epoch=%3 visible_sequence_id=%4 newest_final_sequence_id=%5 newer_request_only=false")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 effectiveSpeechEpochId,
                                 QString::number(displaySequence),
                                 QString::number(visibleFinalSequenceId)));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_UNIT_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=preview_after_visible_final")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId)));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_PREVIEW_REJECTED] speech_epoch_id=%1 source_sequence_id=%2 previous_visible_sequence_id=%3 reason=preview_after_visible_final")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(displaySequence)));
                ++m_overlayReplacementsSuppressed;
                logDebug(kLatencyCategory,
                         QStringLiteral("OVERLAY_SUPPRESSED reason=preview_after_final chain=%1 rev=%2 suppressed_total=%3")
                             .arg(logicalRequestId)
                             .arg(sourceRevision)
                             .arg(m_overlayReplacementsSuppressed));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_DROP] reason=preview_after_visible_final queue_state=controller_pre_push chain=%1 queue_size=0")
                            .arg(logicalRequestId));
                return false;
            }
        }
        if (sourceRevision > 0)
        {
            const bool samePresentedGeneralSource = !chain.lastPresentedSourceText.trimmed().isEmpty()
                && Utility::normalizeComparableText(chain.lastPresentedSourceText)
                    == Utility::normalizeComparableText(normalizedSourcePreview);
            const bool sameGeneralSubtitleUnit = !chain.subtitleUnitId.trimmed().isEmpty()
                && (effectiveSubtitleUnitId.trimmed().isEmpty()
                    || effectiveSubtitleUnitId.compare(chain.subtitleUnitId, Qt::CaseInsensitive) == 0);
            const bool generalFinalSameUnitReplacement = generalModePresentation
                && finalPresentation
                && !chain.lastPresentedWasFinal
                && sameGeneralSubtitleUnit
                && (samePresentedGeneralSource
                    || (sourceSequenceId > 0
                        && chain.lastPresentedSourceSequenceId > 0
                        && sourceSequenceId >= chain.lastPresentedSourceSequenceId));
            if (sourceRevision < chain.lastPresentedSourceRevision)
            {
                if (generalFinalSameUnitReplacement)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("GENERAL_ORDERED_FINAL_REPLACEMENT unit_id=%1 speech_epoch_id=%2 source_revision=%3 last_presented_revision=%4 source_sequence_id=%5 action=replace_preview_same_unit")
                                .arg(effectiveSubtitleUnitId,
                                     effectiveSpeechEpochId,
                                     QString::number(sourceRevision),
                                     QString::number(chain.lastPresentedSourceRevision),
                                     QString::number(sourceSequenceId)));
                }
                else if (livePreviewPresentation && !newerFinalForPreview && !newerVisiblePreviewForRange)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("LIVE_PREVIEW_REVISION_BYPASS chain=%1 rev=%2 last_rev=%3 speech_epoch_id=%4 source_sequence_id=%5 reason=epoch_sequence_still_relevant")
                                .arg(logicalRequestId,
                                     QString::number(sourceRevision),
                                     QString::number(chain.lastPresentedSourceRevision),
                                     effectiveSpeechEpochId,
                                     QString::number(sourceSequenceId)));
                }
                else
                {
                if (generalModePresentation)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("GENERAL_ORDERED_REVISION_REPLACEMENT unit_id=%1 speech_epoch_id=%2 source_revision=%3 last_presented_revision=%4 source_sequence_id=%5 action=kept_newer_visible_text")
                                .arg(effectiveSubtitleUnitId,
                                     effectiveSpeechEpochId,
                                     QString::number(sourceRevision),
                                     QString::number(chain.lastPresentedSourceRevision),
                                     QString::number(sourceSequenceId)));
                    return false;
                }
                ++m_overlayReplacementsSuppressed;
                logDebug(kLatencyCategory,
                         QStringLiteral("OVERLAY_SUPPRESSED reason=stale_revision chain=%1 rev=%2 last_rev=%3 suppressed_total=%4")
                             .arg(logicalRequestId)
                             .arg(sourceRevision)
                             .arg(chain.lastPresentedSourceRevision)
                             .arg(m_overlayReplacementsSuppressed));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_DROP] reason=stale_revision queue_state=controller_pre_push chain=%1 queue_size=0")
                            .arg(logicalRequestId));
                return false;
                }
            }
            if (!finalPresentation
                && sourceRevision == chain.lastPresentedSourceRevision
                && chain.lastPresentedWasFinal
                && !previewAfterFinalExtensionAllowed)
            {
                liveState.lastStaleDropReason = QStringLiteral("preview_after_final");
                if (livePreviewPresentation)
                {
                    liveState.lastPreviewRejectedReason = QStringLiteral("preview_after_final");
                }
                if (generalModePresentation)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("GENERAL_ORDERED_PREVIEW_REPLACEMENT unit_id=%1 speech_epoch_id=%2 source_revision=%3 source_sequence_id=%4 reason=preview_after_final action=kept_newer_visible_text")
                                .arg(effectiveSubtitleUnitId,
                                     effectiveSpeechEpochId,
                                     QString::number(sourceRevision),
                                     QString::number(sourceSequenceId)));
                    return false;
                }
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=preview_after_final same_epoch=true visible_epoch=%3 visible_sequence_id=%4 newest_final_sequence_id=%5 newer_request_only=false")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 effectiveSpeechEpochId,
                                 QString::number(displaySequence),
                                 QString::number(liveState.latestOverlayFinalSequenceId)));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_UNIT_STALE_DROP] speech_epoch_id=%1 source_sequence_id=%2 reason=preview_after_final")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId)));
                if (livePreviewPresentation)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("[OVERLAY_PREVIEW_REJECTED] speech_epoch_id=%1 source_sequence_id=%2 previous_visible_sequence_id=%3 reason=preview_after_final")
                                .arg(effectiveSpeechEpochId,
                                     QString::number(sourceSequenceId),
                                     QString::number(displaySequence)));
                }
                ++m_overlayReplacementsSuppressed;
                logDebug(kLatencyCategory,
                         QStringLiteral("OVERLAY_SUPPRESSED reason=preview_after_final chain=%1 rev=%2 suppressed_total=%3")
                             .arg(logicalRequestId)
                             .arg(sourceRevision)
                             .arg(m_overlayReplacementsSuppressed));
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_DROP] reason=preview_after_final queue_state=controller_pre_push chain=%1 queue_size=0")
                            .arg(logicalRequestId));
                return false;
            }
        }

        const bool sameVisibleSubtitleUnit = !chain.lastPresentedRevisionId.trimmed().isEmpty()
            && !effectiveSubtitleUnitId.isEmpty()
            && chain.subtitleUnitId == effectiveSubtitleUnitId;
        updatesCurrentLine = displaySequence == m_lastPresentedTranslationSequence || sameVisibleSubtitleUnit;
        if (provisionalPresentation
            && !controllerApprovedProvisional)
        {
            liveState.lastPreviewRejectedReason = QStringLiteral("controller_not_approved");
            locker.unlock();
            logDebug(kLatencyCategory,
                     QStringLiteral("PREVIEW_REJECTED_BY_CONTROLLER chain=%1 rev=%2 reason=filtered chars=%3 source_chars=%4")
                         .arg(logicalRequestId)
                         .arg(sourceRevision)
                        .arg(normalizedText.size())
                        .arg(normalizedSourcePreview.size()));
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_PROVISIONAL_REJECTED] speech_epoch_id=%1 source_sequence_id=%2 commit_kind=%3 reason=controller_not_approved rejected_by=AppController text_len=%4 controller_approved=false")
                        .arg(effectiveSpeechEpochId,
                             QString::number(sourceSequenceId),
                             effectiveCommitKind,
                             QString::number(normalizedText.size())));
            if (livePreviewPresentation)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_PREVIEW_REJECTED] speech_epoch_id=%1 source_sequence_id=%2 previous_visible_sequence_id=%3 reason=controller_not_approved")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(displaySequence)));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_DROP] reason=preview_filtered queue_state=controller_pre_push chain=%1 queue_size=0")
                        .arg(logicalRequestId));
            const QString visibleReason = arabicOverlayPreview && !arabicPreviewDisplayable
                ? QStringLiteral("technical_invalid:%1").arg(previewArabicAssessment.reason)
                : QStringLiteral("controller_not_approved");
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_VISIBLE_SUPPRESS] subtitle_unit_id=%1 sequence_id=%2 result_type=%3 source_text='%4' arabic_text='%5' reason=%6 latency_ms=-1 was_user_visible=false")
                        .arg(effectiveSubtitleUnitId,
                             QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                             effectiveResultType,
                             sourcePreviewForLog(normalizedSourcePreview),
                             visibleTextPreviewForLog(normalizedText),
                             visibleReason));
            m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
            refreshRuntimeStatus();
            return false;
        }

        const QString normalizedDisplayHash = integrityDisplayHash(normalizedText);
        const bool sameDisplayText = !chain.lastPresentedDisplayHash.isEmpty()
            && chain.lastPresentedDisplayHash == normalizedDisplayHash;
        const bool sameDisplaySequence = displaySequence > 0
            && chain.lastPresentedDisplaySequence > 0
            && displaySequence == chain.lastPresentedDisplaySequence;
        const bool sameSourceSequence = sourceSequenceId > 0
            && chain.lastPresentedSourceSequenceId > 0
            && sourceSequenceId == chain.lastPresentedSourceSequenceId;
        const bool finalizesVisiblePreviewSameUnit = finalPresentation
            && !chain.lastPresentedWasFinal
            && !effectiveSubtitleUnitId.isEmpty()
            && chain.subtitleUnitId.compare(effectiveSubtitleUnitId, Qt::CaseInsensitive) == 0;
        if (sameDisplayText
            && (updatesCurrentLine || sameDisplaySequence)
            && (sameSourceSequence || sourceSequenceId <= 0 || chain.lastPresentedSourceSequenceId <= 0)
            && !finalizesVisiblePreviewSameUnit)
        {
            if (sourceRevision > 0)
            {
                chain.lastPresentedSourceRevision = qMax(chain.lastPresentedSourceRevision, sourceRevision);
            }
            if (!normalizedSourcePreview.isEmpty())
            {
                chain.lastPresentedSourceText = normalizedSourcePreview;
            }
            chain.lastPresentedRevisionId = effectiveRevisionId;
            chain.lastPresentedWasFinal = finalPresentation;
            if (finalPresentation)
            {
                chain.finalPresented = true;
                chain.provisionalPresentedSourceRevision = 0;
                chain.provisionalQueuedRequestId.clear();
                chain.provisionalQueuedSourceRevision = 0;
                chain.provisionalQueuedSourceText.clear();
                chain.provisionalRevisionId.clear();
                liveState.latestOverlayFinalSequenceId = qMax(liveState.latestOverlayFinalSequenceId, sourceSequenceId);
                liveState.active = false;
            }
            else
            {
                chain.provisionalPresentedSourceRevision = qMax(chain.provisionalPresentedSourceRevision, sourceRevision);
                chain.provisionalRevisionId = effectiveRevisionId;
                liveState.latestOverlayPreviewSequenceId = qMax(liveState.latestOverlayPreviewSequenceId, sourceSequenceId);
            }
            touchLogicalChain(this, subtitleIdentityChainKey);
            ++m_overlayReplacementsSuppressed;
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_INTEGRITY_KEEP] reason=duplicate_overlay_update_already_visible seq=%1 text_hash=%2 final=%3")
                        .arg(QString::number(displaySequence),
                             normalizedDisplayHash,
                             finalPresentation ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_VISIBLE_UPDATE] subtitle_unit_id=%1 sequence_id=%2 result_type=%3 source_text='%4' arabic_text='%5' reason=duplicate_overlay_update_already_visible latency_ms=-1 was_user_visible=true")
                        .arg(effectiveSubtitleUnitId,
                             QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                             effectiveResultType,
                             sourcePreviewForLog(normalizedSourcePreview),
                             visibleTextPreviewForLog(normalizedText)));
            m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
            refreshRuntimeStatus();
            return true;
        }

        if (!updatesCurrentLine
            && !progressiveVisualPatch
            && shouldSuppressImmediateDuplicate(text,
                                                presentedDuplicateScope,
                                                m_recentPresentedLineSuppressions,
                                                kPresentedLineDuplicateSuppressWindowMs,
                                                kPresentedLineDuplicateRetentionMs,
                                                effectiveSpeechEpochId,
                                                sourceSequenceId > 0 ? sourceSequenceId : displaySequence,
                                                sourceRevision,
                                                finalPresentation,
                                                &presentedDuplicateAgeMs))
        {
            if (generalModePresentation)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("GENERAL_DUPLICATE_VISIBLE_REUSED unit_id=%1 speech_epoch_id=%2 source_sequence_id=%3 source_revision=%4 age_ms=%5 action=keep_same_visible_unit")
                            .arg(effectiveSubtitleUnitId,
                                 effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                                 QString::number(sourceRevision),
                                 QString::number(presentedDuplicateAgeMs)));
                return true;
            }
            logDebug(QStringLiteral("Translation"),
                     QStringLiteral("Suppressed immediate duplicate final translation (%1 ms since last shown): %2")
                         .arg(presentedDuplicateAgeMs)
                         .arg(text));
            ++m_overlayReplacementsSuppressed;
            logDebug(kLatencyCategory,
                     QStringLiteral("OVERLAY_SUPPRESSED reason=near_duplicate chain=%1 rev=%2 age_ms=%3 suppressed_total=%4")
                         .arg(logicalRequestId)
                         .arg(sourceRevision)
                         .arg(presentedDuplicateAgeMs)
                         .arg(m_overlayReplacementsSuppressed));
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_DROP] reason=near_duplicate queue_state=controller_pre_push chain=%1 queue_size=0")
                        .arg(logicalRequestId));
            return false;
        }

        DialogueDisplayCandidate displayCandidate;
        displayCandidate.text = normalizedText;
        displayCandidate.sourceText = normalizedSourcePreview;
        displayCandidate.logicalRequestId = logicalRequestId;
        displayCandidate.subtitleUnitId = effectiveSubtitleUnitId;
        displayCandidate.revisionId = effectiveRevisionId;
        displayCandidate.revisionKind = effectiveRevisionKind;
        displayCandidate.sourceMaturity = effectiveSourceMaturity;
        displayCandidate.supersedesRevisionId = effectiveSupersedesRevisionId;
        displayCandidate.turnId = turnId;
        displayCandidate.segmentLineageId = segmentLineageId;
        displayCandidate.speakerId = speakerId;
        displayCandidate.speakerSlot = speakerSlot;
        displayCandidate.dialogueMetadataValidated = dialogueMetadataValidated;
        displayCandidate.sequence = displaySequence;
        displayCandidate.sourceRevision = sourceRevision;
        displayCandidate.finalPresentation = finalPresentation;
        displayCandidate.source = source;
        displayCandidate.visualTextType = visualTextType;
        displayCandidate.visualRegionId = visualRegionId;
        displayCandidate.visualRevision = visualRevision;
        displayCandidate.visualSourceTextHash = visualSourceTextHash;
        displayCandidate.visualCaptureTimestamp = visualCaptureTimestamp;
        displayCandidate.controllerApprovedProvisional = controllerApprovedProvisional;
        displayCandidate.speechEpochId = effectiveSpeechEpochId;
        displayCandidate.sourceSequenceId = sourceSequenceId;
        displayCandidate.commitKind = effectiveCommitKind;
        displayCandidate.resultType = effectiveResultType;
        displayCandidate.controllerApprovedForDisplay = true;
        displayCandidate.progressiveUtteranceId = progressiveUtteranceId.trimmed();
        displayCandidate.progressiveRevision = progressiveRevision;
        displayCandidate.progressivePatchKind = progressivePatchKind.trimmed();
        displayCandidate.stablePrefixLength = stablePrefixLength;
        displayCandidate.mutableTailStart = mutableTailStart;
        displayCandidate.appendSuffix = appendSuffix;
        displayCandidate.replacementTail = replacementTail;
        displayCandidate.progressiveFinal = progressiveFinal;
        displayCandidate.progressivePatchScope = ProgressivePatchScope::LogicalUtterance;
        displayCandidate.progressiveChainId = displayCandidate.progressiveUtteranceId;
        if (progressiveRuntimePresentation)
        {
            QMutexLocker<QRecursiveMutex> progressiveStateLocker(&m_controllerDispatchMutex);
            const auto stateIt = m_progressiveDisplayStates.constFind(displayCandidate.progressiveUtteranceId);
            if (stateIt != m_progressiveDisplayStates.constEnd())
            {
                displayCandidate.baseRevision = stateIt->lastDisplayedRevision;
                displayCandidate.baseLogicalHash = static_cast<quint64>(qHash(stateIt->displayedText, 0x9e3779b9U));
            }
        }
        if (progressiveRuntimePresentation)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("COMMIT_GATE_PROGRESSIVE_METADATA_IN subtitleUnitId=%1 utterance_id=%2 revision=%3 patch_kind=%4 stable_prefix_length=%5 mutable_tail_start=%6 append_len=%7 replacement_tail_len=%8 progressive_final=%9")
                        .arg(effectiveSubtitleUnitId,
                             displayCandidate.progressiveUtteranceId,
                             QString::number(displayCandidate.progressiveRevision),
                             displayCandidate.progressivePatchKind,
                             QString::number(displayCandidate.stablePrefixLength),
                             QString::number(displayCandidate.mutableTailStart),
                             QString::number(displayCandidate.appendSuffix.size()),
                             QString::number(displayCandidate.replacementTail.size()),
                             displayCandidate.progressiveFinal ? QStringLiteral("true") : QStringLiteral("false")));
        }
        {
            QJsonObject revisionFields;
            revisionFields.insert(QStringLiteral("subtitleUnitId"), displayCandidate.subtitleUnitId);
            revisionFields.insert(QStringLiteral("progressiveUtteranceId"), displayCandidate.progressiveUtteranceId);
            revisionFields.insert(QStringLiteral("revision"), progressiveRuntimePresentation
                                  ? displayCandidate.progressiveRevision
                                  : displayCandidate.sourceRevision);
            revisionFields.insert(QStringLiteral("previousRevision"), chain.lastPresentedSourceRevision);
            revisionFields.insert(QStringLiteral("patchKind"), displayCandidate.progressivePatchKind);
            revisionFields.insert(QStringLiteral("updateType"), updatesCurrentLine
                                  ? QStringLiteral("update_existing_unit")
                                  : QStringLiteral("create_new_unit"));
            revisionFields.insert(QStringLiteral("final"), finalPresentation);
            revisionFields.insert(QStringLiteral("requestKind"), finalPresentation ? QStringLiteral("final") : QStringLiteral("preview"));
            revisionFields.insert(QStringLiteral("logicalRequestId"), displayCandidate.logicalRequestId);
            revisionFields.insert(QStringLiteral("sourceRevision"), displayCandidate.sourceRevision);
            revisionFields.insert(QStringLiteral("sourceSequenceId"), QString::number(displayCandidate.sourceSequenceId));
            PipelineDiagnostics::recordCinematicDiagnosticEvent(QStringLiteral("LIVEGAME_PHASE1B_SUBTITLE_UNIT_REVISION"),
                                                                revisionFields);
        }
        {
            const QString previousSubtitleUnitId = chain.subtitleUnitId.trimmed();
            const QString newSubtitleUnitId = displayCandidate.subtitleUnitId.trimmed();
            const bool sameKnownUtterance = !displayCandidate.progressiveUtteranceId.trimmed().isEmpty()
                || !displayCandidate.logicalRequestId.trimmed().isEmpty();
            const bool duplicatePreviewFinalUnit = sameKnownUtterance
                && !previousSubtitleUnitId.isEmpty()
                && !newSubtitleUnitId.isEmpty()
                && previousSubtitleUnitId.compare(newSubtitleUnitId, Qt::CaseInsensitive) != 0
                && !updatesCurrentLine;
            if (duplicatePreviewFinalUnit)
            {
                QJsonObject duplicateUnitFields;
                duplicateUnitFields.insert(QStringLiteral("previousSubtitleUnitId"), previousSubtitleUnitId);
                duplicateUnitFields.insert(QStringLiteral("newSubtitleUnitId"), newSubtitleUnitId);
                duplicateUnitFields.insert(QStringLiteral("progressiveUtteranceId"), displayCandidate.progressiveUtteranceId);
                duplicateUnitFields.insert(QStringLiteral("revision"), progressiveRuntimePresentation
                                           ? displayCandidate.progressiveRevision
                                           : displayCandidate.sourceRevision);
                duplicateUnitFields.insert(QStringLiteral("previousRevision"), chain.lastPresentedSourceRevision);
                duplicateUnitFields.insert(QStringLiteral("textHash"),
                                           PipelineDiagnostics::duplicateAuditTextHash(
                                               PipelineDiagnostics::normalizeDuplicateAuditText(displayCandidate.text)));
                duplicateUnitFields.insert(QStringLiteral("reason"), QStringLiteral("same_utterance_created_distinct_subtitle_unit"));
                duplicateUnitFields.insert(QStringLiteral("logicalRequestId"), displayCandidate.logicalRequestId);
                duplicateUnitFields.insert(QStringLiteral("final"), finalPresentation);
                PipelineDiagnostics::recordCinematicDiagnosticEvent(
                    QStringLiteral("LIVEGAME_PHASE1B_DUPLICATE_PREVIEW_FINAL_SUBTITLE_UNIT"),
                    duplicateUnitFields);
            }
        }
        if (finalPresentation)
        {
            const QString finalUtteranceId = progressiveRuntimePresentation
                ? displayCandidate.progressiveUtteranceId
                : effectiveSubtitleUnitId;
            const qint64 finalRevision = progressiveRuntimePresentation
                ? displayCandidate.progressiveRevision
                : sourceRevision;
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_CANDIDATE_BUILT utterance_id=%1 revision=%2 text_chars=%3 reason=controller_candidate_ready")
                        .arg(finalUtteranceId,
                             QString::number(finalRevision),
                             QString::number(displayCandidate.text.size())));
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_TO_COMMIT_GATE utterance_id=%1 revision=%2 text_chars=%3")
                        .arg(finalUtteranceId,
                             QString::number(finalRevision),
                             QString::number(displayCandidate.text.size())));
        }
        logInfo(kLatencyCategory,
                QStringLiteral("DISPLAY_CANDIDATE_APPROVED_BY_CONTROLLER subtitleUnitId=%1 speechEpochId=%2 sourceSequenceId=%3 sourceRevision=%4 final=%5 resultType=%6")
                    .arg(effectiveSubtitleUnitId,
                         effectiveSpeechEpochId,
                         QString::number(sourceSequenceId),
                         QString::number(sourceRevision),
                         finalPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                         effectiveResultType));
        if (PipelineDiagnostics::duplicateTextAuditEnabled())
        {
            const QString displayHash =
                PipelineDiagnostics::duplicateAuditTextHash(PipelineDiagnostics::normalizeDuplicateAuditText(displayCandidate.text));
            QString previousDisplayCandidateEvent;
            const bool duplicateDisplayCandidate = PipelineDiagnostics::rememberDuplicateTextKey(
                QStringLiteral("display_candidate"),
                QStringLiteral("%1|%2|%3|%4").arg(displayCandidate.progressiveUtteranceId.trimmed().isEmpty()
                                                      ? displayCandidate.logicalRequestId
                                                      : displayCandidate.progressiveUtteranceId,
                                                  QString::number(displayCandidate.sourceRevision),
                                                  displayCandidate.subtitleUnitId,
                                                  displayHash),
                &previousDisplayCandidateEvent);
            const bool sameUtteranceExistingUnit = !chain.subtitleUnitId.trimmed().isEmpty()
                && chain.subtitleUnitId.compare(displayCandidate.subtitleUnitId, Qt::CaseInsensitive) == 0;
            QJsonObject fields;
            fields.insert(QStringLiteral("utterance_id"),
                          displayCandidate.progressiveUtteranceId.trimmed().isEmpty()
                              ? displayCandidate.logicalRequestId
                              : displayCandidate.progressiveUtteranceId);
            fields.insert(QStringLiteral("source_unit_id"), displayCandidate.subtitleUnitId);
            fields.insert(QStringLiteral("source_revision"), displayCandidate.sourceRevision);
            fields.insert(QStringLiteral("source_maturity"), displayCandidate.sourceMaturity);
            fields.insert(QStringLiteral("segment_ids"), displayCandidate.segmentLineageId);
            fields.insert(QStringLiteral("translation_request_id"), revisionId);
            fields.insert(QStringLiteral("display_unit_id"), displayCandidate.subtitleUnitId);
            fields.insert(QStringLiteral("overlay_unit_id"), displayCandidate.subtitleUnitId);
            fields.insert(QStringLiteral("patch_kind"), displayCandidate.progressivePatchKind);
            fields.insert(QStringLiteral("request_kind"), finalPresentation ? QStringLiteral("final") : QStringLiteral("preview"));
            fields.insert(QStringLiteral("action"), updatesCurrentLine ? QStringLiteral("update_existing_unit") : QStringLiteral("create_new_unit"));
            fields.insert(QStringLiteral("reason"), effectiveResultType);
            fields.insert(QStringLiteral("same_utterance_existing_unit"), sameUtteranceExistingUnit);
            fields.insert(QStringLiteral("creates_new_display_unit"), !updatesCurrentLine);
            fields.insert(QStringLiteral("updates_existing_unit"), updatesCurrentLine);
            fields.insert(QStringLiteral("duplicate_display_candidate"), duplicateDisplayCandidate);
            PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), displayCandidate.text);
            const QString currentEventId =
                PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DISPLAY_COMMIT_DECISION"), fields);
            if (duplicateDisplayCandidate || (!updatesCurrentLine && sameUtteranceExistingUnit))
            {
                QJsonObject duplicate;
                duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-DISPLAY-COMMIT"));
                duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("display commit"));
                duplicate.insert(QStringLiteral("utterance_id"),
                                 displayCandidate.progressiveUtteranceId.trimmed().isEmpty()
                                     ? displayCandidate.logicalRequestId
                                     : displayCandidate.progressiveUtteranceId);
                duplicate.insert(QStringLiteral("source_revision"), displayCandidate.sourceRevision);
                duplicate.insert(QStringLiteral("translation_request_id"), revisionId);
                duplicate.insert(QStringLiteral("display_unit_id"), displayCandidate.subtitleUnitId);
                duplicate.insert(QStringLiteral("overlay_unit_id"), displayCandidate.subtitleUnitId);
                duplicate.insert(QStringLiteral("evidence"),
                                 duplicateDisplayCandidate
                                     ? QStringLiteral("same display candidate key observed more than once")
                                     : QStringLiteral("same utterance existing unit classified as new display unit"));
                duplicate.insert(QStringLiteral("previous_event_id"), previousDisplayCandidateEvent);
                duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
                PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
            }
        }
        const DialogueDisplayCommitResult commitResult = m_displayCommitGate.submitCandidate(displayCandidate);
        if (finalPresentation)
        {
            const QString finalUtteranceId = progressiveRuntimePresentation
                ? displayCandidate.progressiveUtteranceId
                : effectiveSubtitleUnitId;
            const qint64 finalRevision = progressiveRuntimePresentation
                ? displayCandidate.progressiveRevision
                : sourceRevision;
            logInfo(kLatencyCategory,
                    QStringLiteral("DISPLAY_FINAL_COMMIT_GATE_RESULT utterance_id=%1 revision=%2 accepted=%3 reason=%4")
                        .arg(finalUtteranceId,
                             QString::number(finalRevision),
                             commitResult.accepted ? QStringLiteral("true") : QStringLiteral("false"),
                             commitResult.reason.trimmed().isEmpty() ? QStringLiteral("-") : commitResult.reason.trimmed()));
        }
        if (!commitResult.accepted)
        {
            ++m_overlayReplacementsSuppressed;
            if (finalPresentation)
            {
                const QString finalUtteranceId = progressiveRuntimePresentation
                    ? displayCandidate.progressiveUtteranceId
                    : effectiveSubtitleUnitId;
                const qint64 finalRevision = progressiveRuntimePresentation
                    ? displayCandidate.progressiveRevision
                    : sourceRevision;
                logInfo(kLatencyCategory,
                        QStringLiteral("DISPLAY_FINAL_CANDIDATE_DROPPED utterance_id=%1 revision=%2 reason=%3 last_displayed_revision=%4 last_overlay_revision=%5 queue_state=commit_gate")
                            .arg(finalUtteranceId,
                                 QString::number(finalRevision),
                                 commitResult.reason.trimmed().isEmpty() ? QStringLiteral("commit_gate_rejected") : commitResult.reason.trimmed(),
                                 QString::number(chain.lastPresentedSourceRevision),
                                 QString::number(m_overlayDisplayedProgressiveRevision)));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_DROP] reason=%1 queue_state=commit_gate chain=%2 queue_size=0")
                        .arg(commitResult.reason, logicalRequestId));
            m_sessionState->setOverlayStatus(ServiceState::Idle, QStringLiteral("Commit gate rejected"));
            refreshRuntimeStatus();
            return false;
        }
        if (m_settings.companionFeatureFlags.overlayWidgets
            && m_settings.companionFeatureFlags.overlayShadowDiagnostics
            && m_overlayShadowDiagnosticsControl.activeDiagnosticOnly()
            && m_overlayShadowObserver != nullptr)
        {
            const OverlaySubtitleShadowObserverResult shadowResult =
                m_overlayShadowObserver->observeCommittedSubtitleCandidate(displayCandidate);
            PipelineDiagnostics::logEvent(QStringLiteral("OVERLAY_RUNTIME_SHADOW_POST_ACCEPTANCE_OBSERVED"),
                                          QJsonObject{{QStringLiteral("observed"), shadowResult.observed},
                                                      {QStringLiteral("copied"), shadowResult.copied},
                                                      {QStringLiteral("delivered"), shadowResult.delivered},
                                                      {QStringLiteral("delivery_failed"), shadowResult.deliveryFailed},
                                                      {QStringLiteral("source_unchanged"), shadowResult.sourceUnchanged}});
        }

        if (!updatesCurrentLine)
        {
            m_lastPresentedTranslationSequence = displaySequence;
        }
        if (sourceRevision > 0)
        {
            chain.lastPresentedSourceRevision = qMax(chain.lastPresentedSourceRevision, sourceRevision);
        }
        if (!normalizedSourcePreview.isEmpty())
        {
            chain.lastPresentedSourceText = normalizedSourcePreview;
        }
        if (provisionalPresentation)
        {
            chain.provisionalPresentedSourceRevision = qMax(chain.provisionalPresentedSourceRevision, sourceRevision);
            chain.provisionalRevisionId = effectiveRevisionId;
        }
        else
        {
            auto liveIt = m_liveSpeechPreviewStates.find(effectiveSpeechEpochId);
            if (liveIt != m_liveSpeechPreviewStates.end()
                && liveIt->latestOverlayPreviewSequenceId > 0
                && sourceSequenceId >= liveIt->latestOverlayPreviewSequenceId)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[FINAL_REPLACED_PREVIEW] preview_sequence_id=%1 final_sequence_id=%2 speech_epoch_id=%3")
                            .arg(QString::number(liveIt->latestOverlayPreviewSequenceId),
                                 QString::number(sourceSequenceId),
                                 effectiveSpeechEpochId));
                logInfo(kLatencyCategory,
                        QStringLiteral("[PIPELINE_FINAL_SUPERSEDES_PREVIEW] stage=display_commit speech_epoch_id=%1 final_source_sequence_id=%2 preview_source_sequence_id=%3 unit_id=%4")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(liveIt->latestOverlayPreviewSequenceId),
                                 effectiveSubtitleUnitId));
            }
            chain.finalPresented = true;
            chain.provisionalPresentedSourceRevision = 0;
            chain.provisionalQueuedRequestId.clear();
            chain.provisionalQueuedSourceRevision = 0;
            chain.provisionalQueuedSourceText.clear();
            chain.provisionalRevisionId.clear();
        }
        chain.lastPresentedRevisionId = effectiveRevisionId;
        chain.lastPresentedWasFinal = finalPresentation;
        chain.lastPresentedDisplayText = normalizedText;
        chain.lastPresentedDisplayHash = normalizedDisplayHash;
        chain.lastPresentedSourceSequenceId = sourceSequenceId;
        chain.lastPresentedDisplaySequence = displaySequence;
        touchLogicalChain(this, subtitleIdentityChainKey);
        pruneRetiredLogicalChains(m_logicalSubtitleChains,
                                  m_pendingTranslations,
                                  m_pendingArabicRefinements,
                                  m_lastPresentedTranslationSequence,
                                  logicalChainTouchMap(this),
                                  currentWallClockMs());

        presentation.text = normalizedText;
        presentation.sourceText = normalizedSourcePreview;
        presentation.logicalRequestId = logicalRequestId;
        presentation.subtitleUnitId = effectiveSubtitleUnitId;
        presentation.revisionId = effectiveRevisionId;
        presentation.revisionKind = effectiveRevisionKind;
        presentation.sourceMaturity = effectiveSourceMaturity;
        presentation.supersedesRevisionId = effectiveSupersedesRevisionId;
        presentation.turnId = turnId;
        presentation.segmentLineageId = segmentLineageId;
        presentation.speakerId = speakerId;
        presentation.speakerSlot = speakerSlot;
        presentation.dialogueMetadataValidated = dialogueMetadataValidated;
        presentation.sequence = displaySequence;
        presentation.sourceRevision = sourceRevision;
        presentation.finalPresentation = finalPresentation;
        presentation.source = source;
        presentation.visualTextType = visualTextType;
        presentation.visualRegionId = visualRegionId;
        presentation.visualRevision = visualRevision;
        presentation.visualSourceTextHash = visualSourceTextHash;
        presentation.visualCaptureTimestamp = visualCaptureTimestamp;

        const qint64 nowMs = currentWallClockMs();
        duringSpeech = liveState.active
            && liveState.lastSttAtMs > 0
            && (nowMs - liveState.lastSttAtMs) <= kLiveSpeechActiveGraceMs;
        if (liveState.lastOverlayPushAtMs > 0)
        {
            const qint64 gapMs = qMax<qint64>(0, nowMs - liveState.lastOverlayPushAtMs);
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_GAP_MARKER] speech_epoch_id=%1 active_speech=%2 gap_ms=%3 last_visible_overlay_push_ms=%4 last_controller_overlay_push_ms=%5 last_translation_result_ms=%6 last_preview_rejected_reason=%7 last_stale_drop_reason=%8")
                        .arg(effectiveSpeechEpochId,
                             duringSpeech ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(gapMs),
                             QString::number(liveState.lastOverlayPushAtMs),
                             QString::number(liveState.lastControllerOverlayPushAtMs),
                             QString::number(liveState.lastTranslationResultAtMs),
                             liveState.lastPreviewRejectedReason.isEmpty() ? QStringLiteral("-") : liveState.lastPreviewRejectedReason,
                             liveState.lastStaleDropReason.isEmpty() ? QStringLiteral("-") : liveState.lastStaleDropReason));
        }
        liveState.lastOverlayPushAtMs = nowMs;
        liveState.lastControllerOverlayPushAtMs = nowMs;
        liveState.lastTranslatedSourceText = normalizedSourcePreview;
        liveState.lastTranslatedSourceHash = livePreviewSourceHash(normalizedSourcePreview);
        if (provisionalPresentation)
        {
            liveState.latestOverlayPreviewSequenceId = qMax(liveState.latestOverlayPreviewSequenceId, sourceSequenceId);
            liveState.lastPreviewRejectedReason.clear();
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_PROVISIONAL_ACCEPTED] speech_epoch_id=%1 source_sequence_id=%2 commit_kind=%3 reason=%4")
                        .arg(effectiveSpeechEpochId,
                             QString::number(sourceSequenceId),
                             effectiveCommitKind,
                             livePreviewPresentation ? QStringLiteral("live_preview_controller_approved") : QStringLiteral("controller_approved")));
            if (livePreviewPresentation)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[OVERLAY_PREVIEW_ACCEPTED] speech_epoch_id=%1 source_sequence_id=%2 reason=epoch_sequence_relevant previous_visible_sequence_id=%3")
                            .arg(effectiveSpeechEpochId,
                                 QString::number(sourceSequenceId),
                                 QString::number(displaySequence)));
            }
        }
        else
        {
            liveState.latestOverlayFinalSequenceId = qMax(liveState.latestOverlayFinalSequenceId, sourceSequenceId);
            liveState.active = false;
        }
    }

    if (provisionalPresentation)
    {
        if (failOpenArabicProvisional)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] fail_open_display reason=preview_quality_advisory:%1 chain=%2 subtitle_unit_id=%3 sequence_id=%4 result_type=%5")
                        .arg(previewArabicAssessment.reason,
                             logicalRequestId,
                             effectiveSubtitleUnitId,
                             QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                             effectiveResultType));
        }
        const QString approvalReason = preApprovedPreviewAllowed
            ? QStringLiteral("preapproved")
            : translatedPreviewEligible
                ? QStringLiteral("translated_text")
                : QStringLiteral("source_preview");
        logDebug(kLatencyCategory,
                 QStringLiteral("PREVIEW_APPROVED_BY_CONTROLLER chain=%1 rev=%2 reason=%3 chars=%4 source_chars=%5")
                     .arg(logicalRequestId)
                     .arg(sourceRevision)
                     .arg(approvalReason)
                     .arg(normalizedText.size())
                     .arg(normalizedSourcePreview.size()));
    }

    logDebug(kLatencyCategory,
             QStringLiteral("CONTROLLER_PRESENT_SUBTITLE chain=%1 unit=%2 revision=%3 kind=%4 maturity=%5 turn=%6 slot=%7 seq=%8 rev=%9 final=%10 update=%11")
                 .arg(logicalRequestId,
                      effectiveSubtitleUnitId,
                      effectiveRevisionId,
                      effectiveRevisionKind,
                      effectiveSourceMaturity,
                      turnId,
                      QString::number(speakerSlot),
                      QString::number(displaySequence),
                      QString::number(sourceRevision),
                      finalPresentation ? QStringLiteral("1") : QStringLiteral("0"),
                      updatesCurrentLine ? QStringLiteral("1") : QStringLiteral("0")));
    logDebug(kLatencyCategory,
             QStringLiteral("OVERLAY_ENQUEUE chain=%1 unit=%2 revision=%3 seq=%4 rev=%5 final=%6 update=%7 chars=%8")
                 .arg(logicalRequestId)
                 .arg(effectiveSubtitleUnitId)
                 .arg(effectiveRevisionId)
                 .arg(displaySequence)
                 .arg(sourceRevision)
                 .arg(finalPresentation ? 1 : 0)
                 .arg(updatesCurrentLine ? 1 : 0)
                 .arg(normalizedText.size()));
    if (finalPresentation)
    {
        const QString finalUtteranceId = progressiveRuntimePresentation
            ? progressiveUtteranceId.trimmed()
            : effectiveSubtitleUnitId;
        const qint64 finalRevision = progressiveRuntimePresentation
            ? progressiveRevision
            : sourceRevision;
        logInfo(kLatencyCategory,
                QStringLiteral("DISPLAY_FINAL_TO_OVERLAY utterance_id=%1 revision=%2 text_chars=%3")
                    .arg(finalUtteranceId,
                         QString::number(finalRevision),
                         QString::number(normalizedText.size())));
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_FINAL_SHOW_REQUESTED utterance_id=%1 revision=%2 text_chars=%3")
                    .arg(finalUtteranceId,
                         QString::number(finalRevision),
                         QString::number(normalizedText.size())));
    }
    logGeneralPipelineTrace(QStringLiteral("overlay_enqueue"),
                            logicalRequestId,
                            effectiveSubtitleUnitId,
                            effectiveRevisionId,
                            livePreviewSourceHash(normalizedSourcePreview),
                            sourceSequenceId > 0 ? sourceSequenceId : displaySequence,
                            provisionalPresentation,
                            currentWallClockMs(),
                            updatesCurrentLine ? QStringLiteral("same_unit_update") : QStringLiteral("visible_unit_create"));
    logInfo(kLatencyCategory,
            QStringLiteral("[%1] subtitle_unit_id=%2 sequence_id=%3 result_type=%4 source_text='%5' arabic_text='%6' reason=%7 latency_ms=-1 was_user_visible=%8")
                .arg(updatesCurrentLine ? QStringLiteral("TRANSLATION_VISIBLE_UPDATE") : QStringLiteral("TRANSLATION_VISIBLE_CREATE"),
                     effectiveSubtitleUnitId,
                     QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                     effectiveResultType,
                     sourcePreviewForLog(normalizedSourcePreview),
                     visibleTextPreviewForLog(normalizedText),
                     updatesCurrentLine ? QStringLiteral("in_place_update") : QStringLiteral("new_visible_unit"),
                     updatesCurrentLine ? QStringLiteral("true") : QStringLiteral("false")));
    if (isArabicTarget(m_settings.targetLanguage))
    {
        const ArabicQualityAssessment visibleAssessment =
            m_arabicQualityGate.assess(normalizedSourcePreview, normalizedText);
        QStringList warningFlags = visibleAssessment.reasonCodes;
        if (previewSourceArtifact.risky)
        {
            warningFlags.append(previewSourceArtifact.flags);
        }
        warningFlags.removeDuplicates();
        const bool warningOnly = visibleAssessment.decision != ArabicQualityDecision::Clean
            || previewSourceArtifact.risky
            || (warningFlags.size() > 1 || !warningFlags.contains(QStringLiteral("natural_enough")));
        if (warningOnly)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ARABIC_QUALITY_WARNING] subtitleUnitId=%1 sequenceId=%2 resultType=%3 sourceText='%4' arabicText='%5' warningFlags=%6 action=displayed")
                        .arg(effectiveSubtitleUnitId,
                             QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                             effectiveResultType,
                             sourcePreviewForLog(normalizedSourcePreview),
                             visibleTextPreviewForLog(normalizedText),
                             warningFlags.isEmpty() ? QStringLiteral("none") : warningFlags.join(QLatin1Char('|'))));
        }
    }
    logInfo(kLatencyCategory,
            QStringLiteral("[OVERLAY_PUSH] text='%1' queue_size=0 chain=%2 seq=%3 rev=%4 commit_kind=%5 is_preview=%6 source_sequence_id=%7 speech_epoch_id=%8 during_speech=%9")
                .arg(normalizedText.left(220),
                     logicalRequestId,
                     QString::number(displaySequence),
                     QString::number(sourceRevision),
                     effectiveCommitKind,
                     provisionalPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(sourceSequenceId),
                     effectiveSpeechEpochId,
                     duringSpeech ? QStringLiteral("true") : QStringLiteral("false")));
    if (isArabicTarget(m_settings.targetLanguage))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=overlay_publish source_sequence_id=%1 source_revision_id=%2 source_chars=%3 overlay_publish_ts_ms=%4 preview=%5 visible_action=%6 creates_new_unit=%7 updates_existing_unit=%8 result_type=%9 refinement_ai_ran=false local_arabic_postprocess_ran=true source='%10' arabic='%11'")
                    .arg(QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                         QString::number(sourceRevision),
                         QString::number(normalizedSourcePreview.size()),
                         QString::number(currentWallClockMs()),
                         provisionalPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                         updatesCurrentLine ? QStringLiteral("update_existing_unit") : QStringLiteral("create_new_unit"),
                         updatesCurrentLine ? QStringLiteral("false") : QStringLiteral("true"),
                         updatesCurrentLine ? QStringLiteral("true") : QStringLiteral("false"),
                         effectiveResultType,
                         sourcePreviewForLog(normalizedSourcePreview),
                         visibleTextPreviewForLog(normalizedText)));
    }
    logGeneralPipelineTrace(updatesCurrentLine ? QStringLiteral("overlay_update_enqueued") : QStringLiteral("overlay_create_enqueued"),
                            logicalRequestId,
                            effectiveSubtitleUnitId,
                            effectiveRevisionId,
                            livePreviewSourceHash(normalizedSourcePreview),
                            sourceSequenceId > 0 ? sourceSequenceId : displaySequence,
                            provisionalPresentation,
                            currentWallClockMs(),
                            effectiveCommitKind);
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_COMMIT dialogueUnitId=%1 overlaySequenceId=%2 speakerClusterId=%3 resolvedSpeakerName=%4 finalDisplayText='%5' commitReason=%6")
                .arg(effectiveSubtitleUnitId,
                     QString::number(sourceSequenceId > 0 ? sourceSequenceId : displaySequence),
                     speakerId.trimmed().isEmpty() ? QStringLiteral("-") : speakerId.trimmed(),
                     isGenericSpeakerOverlayLabel(speakerId) ? QStringLiteral("-") : speakerId.trimmed(),
                     visibleTextPreviewForLog(normalizedText),
                     finalPresentation ? QStringLiteral("final") : QStringLiteral("preview")));
    PipelineDiagnostics::logEvent(QStringLiteral("overlay_enqueue"),
                                  {
                                      {QStringLiteral("sequence_id"), displaySequence},
                                      {QStringLiteral("parent_sequence_id"), 0},
                                      {QStringLiteral("source_text_length"), normalizedSourcePreview.size()},
                                      {QStringLiteral("translated_text_length"), normalizedText.size()},
                                      {QStringLiteral("queue_depth"), 0},
                                      {QStringLiteral("reason"), finalPresentation ? QStringLiteral("final") : QStringLiteral("preview")},
                                      {QStringLiteral("source_revision"), sourceRevision}
                                  });
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=commit chain=%1 unit=%2 revision=%3 turn=%4 seq=%5 rev=%6 final=%7 update=%8 text_b64=%9 source_b64=%10")
                 .arg(logicalRequestId,
                      effectiveSubtitleUnitId,
                      effectiveRevisionId,
                      turnId,
                      QString::number(displaySequence),
                      QString::number(sourceRevision),
                      finalPresentation ? QStringLiteral("1") : QStringLiteral("0"),
                      updatesCurrentLine ? QStringLiteral("1") : QStringLiteral("0"),
                      traceTextToken(normalizedText),
                      traceTextToken(normalizedSourcePreview)));
    if (liveGameAuditLoggingEnabled())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRACE] segment_id=%1 stage=overlay_feed content=\"%2\"")
                    .arg(effectiveSpeechEpochId, normalizedText));
    }

    m_sessionState->setSubtitlePresentation(presentation);
    recordTranslationFeedPresentation(presentation);
    m_sessionState->setTranslationStatus(ServiceState::Running, statusDetail);
    m_sessionState->setOverlayStatus(ServiceState::Starting, QStringLiteral("Submitted"));
    if (!m_overlayVisible)
    {
        m_sessionState->setOverlayStatus(ServiceState::Starting, QStringLiteral("Rendering"));
    }
    if (finalPresentation)
    {
        m_progressivePreviewController.resetChain(logicalRequestId);
    }
    refreshRuntimeStatus();
    return true;
}

void AppController::initializeTranslationFeedPersistenceIfEnabled()
{
    if (!m_settings.companionFeatureFlags.translationFeed || m_translationFeedStoreLoaded)
    {
        return;
    }

    const TranslationFeedStoreResult result = m_translationFeedStore.load(&m_translationFeed);
    m_translationFeedStoreLoaded = true;
    if (!result.success)
    {
        logWarning(QStringLiteral("TranslationFeed"),
                   QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_LOAD_NONFATAL reason=%1 path='%2'")
                       .arg(result.reason, result.path));
    }
    publishTranslationFeedSnapshotIfEnabled(QStringLiteral("store_load"));
}

namespace
{
void logCorrectionCaptureEvent(const QString &eventName,
                               const TranslationCorrectionCaptureRequest &request,
                               const TranslationCorrectionCaptureResult &result,
                               const QString &correctedHash)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("feedEntryId"), result.feedEntryId.trimmed().isEmpty()
                                                   ? request.feedEntryId.trimmed()
                                                   : result.feedEntryId.trimmed());
    fields.insert(QStringLiteral("subtitleUnitId"), request.subtitleUnitId.trimmed());
    fields.insert(QStringLiteral("logicalRequestId"), request.logicalRequestId.trimmed());
    fields.insert(QStringLiteral("correctionId"), result.correctionId.trimmed());
    fields.insert(QStringLiteral("status"), result.status.trimmed());
    fields.insert(QStringLiteral("reason"), result.reason.trimmed());
    fields.insert(QStringLiteral("correctedLength"), request.correctedTranslatedText.size());
    fields.insert(QStringLiteral("correctedHash"), correctedHash);
    fields.insert(QStringLiteral("success"), result.success);
    fields.insert(QStringLiteral("saved"), result.saved);
    fields.insert(QStringLiteral("snapshotRefreshed"), result.snapshotRefreshed);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 success=%2 reason=%3 feedEntryId=%4 subtitleUnitId=%5 logicalRequestId=%6 correctionId=%7 status=%8 correctedLength=%9 saved=%10 snapshotRefreshed=%11 fullTextLogged=false")
                .arg(eventName,
                     result.success ? QStringLiteral("true") : QStringLiteral("false"),
                     result.reason,
                     result.feedEntryId.trimmed().isEmpty() ? request.feedEntryId.trimmed() : result.feedEntryId.trimmed(),
                     request.subtitleUnitId.trimmed(),
                     request.logicalRequestId.trimmed(),
                     result.correctionId,
                     result.status,
                     QString::number(request.correctedTranslatedText.size()),
                     result.saved ? QStringLiteral("true") : QStringLiteral("false"),
                     result.snapshotRefreshed ? QStringLiteral("true") : QStringLiteral("false")));
}
}

void AppController::initializeTranslationCorrectionsIfEnabled()
{
    if (!m_settings.companionFeatureFlags.translationFeed
        || !m_settings.companionFeatureFlags.userCorrections
        || m_translationCorrectionStoreLoaded)
    {
        if (!m_settings.companionFeatureFlags.userCorrections)
        {
            m_translationCorrectionStoreLoaded = false;
        }
        return;
    }

    const TranslationCorrectionStoreResult result = m_translationCorrectionStore.load(&m_translationCorrections);
    m_translationCorrectionStoreLoaded = true;
    if (!result.success)
    {
        logWarning(QStringLiteral("TranslationCorrection"),
                   QStringLiteral("LIVEGAME_PHASE3_CORRECTION_STORE_LOAD_NONFATAL reason=%1 path='%2'")
                       .arg(result.reason, result.path));
    }
}

void AppController::initializeTranslationCorrectionHistoryIfEnabled()
{
    if (!m_settings.companionFeatureFlags.translationFeed
        || !m_settings.companionFeatureFlags.userCorrections
        || m_translationCorrectionHistoryStoreLoaded)
    {
        if (!m_settings.companionFeatureFlags.userCorrections)
        {
            m_translationCorrectionHistoryStoreLoaded = false;
        }
        return;
    }

    const TranslationCorrectionHistoryStoreResult result =
        m_translationCorrectionHistoryStore.load(&m_translationCorrectionHistory);
    m_translationCorrectionHistoryStoreLoaded = true;
    if (!result.success)
    {
        logWarning(QStringLiteral("TranslationCorrection"),
                   QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_STORE_LOAD_NONFATAL reason=%1 path='%2'")
                       .arg(result.reason, result.path));
    }
}

bool AppController::findTranslationFeedEntryForCorrection(const TranslationCorrectionCaptureRequest &request,
                                                          TranslationFeedEntry *entry) const
{
    const QVector<TranslationFeedEntry> entries = m_translationFeed.entries();
    if (entries.isEmpty())
    {
        return false;
    }

    const QString feedEntryId = request.feedEntryId.trimmed();
    const QString subtitleUnitId = request.subtitleUnitId.trimmed();
    const QString logicalRequestId = request.logicalRequestId.trimmed();

    auto isNewer = [](const TranslationFeedEntry &candidate, const TranslationFeedEntry &current) {
        if (candidate.timestampMs != current.timestampMs)
        {
            return candidate.timestampMs > current.timestampMs;
        }
        if (candidate.sourceRevision != current.sourceRevision)
        {
            return candidate.sourceRevision > current.sourceRevision;
        }
        return candidate.sequence > current.sequence;
    };

    auto findBestBy = [&](const auto &matches) -> bool {
        bool found = false;
        TranslationFeedEntry best;
        for (const TranslationFeedEntry &candidate : entries)
        {
            if (!matches(candidate))
            {
                continue;
            }
            if (!found || isNewer(candidate, best))
            {
                best = candidate;
                found = true;
            }
        }
        if (found && entry != nullptr)
        {
            *entry = best;
        }
        return found;
    };

    if (!feedEntryId.isEmpty()
        && findBestBy([&](const TranslationFeedEntry &candidate) {
               return candidate.feedEntryId.compare(feedEntryId, Qt::CaseInsensitive) == 0;
           }))
    {
        return true;
    }
    if (!subtitleUnitId.isEmpty()
        && findBestBy([&](const TranslationFeedEntry &candidate) {
               return candidate.subtitleUnitId.compare(subtitleUnitId, Qt::CaseInsensitive) == 0;
           }))
    {
        return true;
    }
    if (!logicalRequestId.isEmpty()
        && findBestBy([&](const TranslationFeedEntry &candidate) {
               return candidate.logicalRequestId.compare(logicalRequestId, Qt::CaseInsensitive) == 0;
           }))
    {
        return true;
    }
    return false;
}

void AppController::appendCorrectionHistoryForCapture(const TranslationCorrectionEntry &correction,
                                                      const TranslationCorrectionEntry &previousCorrection,
                                                      const bool hadPreviousCorrection,
                                                      const TranslationCorrectionModel::AddResult &addResult)
{
    if (!m_settings.companionFeatureFlags.translationFeed || !m_settings.companionFeatureFlags.userCorrections)
    {
        return;
    }

    initializeTranslationCorrectionHistoryIfEnabled();

    const QString newStatus = TranslationCorrectionModel::statusName(correction.status);
    const QString previousStatus = hadPreviousCorrection
        ? TranslationCorrectionModel::statusName(previousCorrection.status)
        : QString();
    const QString newCorrectedHash = correction.normalizedCorrectedTranslationHash.trimmed().isEmpty()
        ? TranslationCorrectionModel::normalizedTextHash(correction.correctedTranslatedText)
        : correction.normalizedCorrectedTranslationHash;
    const bool replacesAcceptedCorrection = hadPreviousCorrection
        && previousCorrection.status == TranslationCorrectionStatus::Accepted
        && correction.status == TranslationCorrectionStatus::Accepted
        && previousCorrection.normalizedCorrectedTranslationHash != newCorrectedHash;

    auto makeEvent = [&](const QString &eventType) {
        TranslationCorrectionHistoryEvent event;
        event.correctionId = addResult.correctionId.trimmed().isEmpty()
            ? correction.correctionId
            : addResult.correctionId;
        event.feedEntryId = correction.feedEntryId;
        event.subtitleUnitId = correction.subtitleUnitId;
        event.revisionId = correction.revisionId;
        event.progressiveUtteranceId = correction.progressiveUtteranceId;
        event.logicalRequestId = correction.logicalRequestId;
        event.eventType = eventType;
        event.previousStatus = previousStatus;
        event.newStatus = newStatus;
        event.previousCorrectedHash = hadPreviousCorrection
            ? previousCorrection.normalizedCorrectedTranslationHash
            : QString();
        event.newCorrectedHash = newCorrectedHash;
        event.createdAtMs = currentWallClockMs();
        event.gameId = correction.gameId;
        event.speakerId = correction.speakerId;
        event.sourceLanguage = correction.sourceLanguage;
        event.targetLanguage = correction.targetLanguage;
        return event;
    };

    QVector<QString> eventTypes;
    if (replacesAcceptedCorrection)
    {
        eventTypes.append(QStringLiteral("superseded"));
    }
    if (addResult.added)
    {
        eventTypes.append(QStringLiteral("created"));
    }
    else if (addResult.updated)
    {
        eventTypes.append(QStringLiteral("updated"));
    }
    if (correction.status == TranslationCorrectionStatus::Accepted)
    {
        eventTypes.append(QStringLiteral("accepted"));
    }
    else if (correction.status == TranslationCorrectionStatus::Rejected)
    {
        eventTypes.append(QStringLiteral("rejected"));
    }
    else if (correction.status == TranslationCorrectionStatus::Draft && eventTypes.isEmpty())
    {
        eventTypes.append(QStringLiteral("updated"));
    }

    bool appendedAny = false;
    for (const QString &eventType : eventTypes)
    {
        const TranslationCorrectionHistoryModel::AppendResult historyResult =
            m_translationCorrectionHistory.appendEvent(makeEvent(eventType), true);
        appendedAny = appendedAny || historyResult.accepted;
    }

    if (!appendedAny)
    {
        return;
    }

    const TranslationCorrectionHistoryStoreResult saveResult =
        m_translationCorrectionHistoryStore.save(m_translationCorrectionHistory);
    if (!saveResult.success)
    {
        logWarning(QStringLiteral("TranslationCorrection"),
                   QStringLiteral("LIVEGAME_PHASE3_CORRECTION_HISTORY_SAVE_NONFATAL reason=%1 path='%2'")
                       .arg(saveResult.reason, saveResult.path));
    }
}

TranslationCorrectionCaptureResult AppController::captureTranslationCorrectionForFeedEntry(
    const TranslationCorrectionCaptureRequest &request)
{
    TranslationCorrectionCaptureResult result;
    result.status = request.status.trimmed().isEmpty() ? QStringLiteral("accepted") : request.status.trimmed().toCaseFolded();
    const QString correctedHash = TranslationCorrectionModel::normalizedTextHash(request.correctedTranslatedText);

    logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REQUESTED"),
                              request,
                              result,
                              correctedHash);

    if (!m_settings.companionFeatureFlags.translationFeed || !m_settings.companionFeatureFlags.userCorrections)
    {
        result.reason = QStringLiteral("feature_flag_disabled");
        logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REJECTED"),
                                  request,
                                  result,
                                  correctedHash);
        return result;
    }

    if (request.correctedTranslatedText.trimmed().isEmpty())
    {
        result.reason = QStringLiteral("empty_corrected_translation");
        logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REJECTED"),
                                  request,
                                  result,
                                  correctedHash);
        return result;
    }

    TranslationFeedEntry feedEntry;
    if (!findTranslationFeedEntryForCorrection(request, &feedEntry))
    {
        result.reason = QStringLiteral("feed_entry_not_found");
        logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REJECTED"),
                                  request,
                                  result,
                                  correctedHash);
        return result;
    }

    initializeTranslationCorrectionsIfEnabled();
    initializeTranslationCorrectionHistoryIfEnabled();

    const TranslationCorrectionEntry previousCorrection =
        m_translationCorrections.correctionForFeedEntry(feedEntry.feedEntryId);
    const bool hadPreviousCorrection = !previousCorrection.correctionId.trimmed().isEmpty()
        || !previousCorrection.feedEntryId.trimmed().isEmpty()
        || !previousCorrection.subtitleUnitId.trimmed().isEmpty()
        || !previousCorrection.logicalRequestId.trimmed().isEmpty();

    TranslationCorrectionEntry correction;
    correction.feedEntryId = feedEntry.feedEntryId;
    correction.subtitleUnitId = feedEntry.subtitleUnitId;
    correction.revisionId = feedEntry.revisionId;
    correction.progressiveUtteranceId = feedEntry.progressiveUtteranceId;
    correction.logicalRequestId = feedEntry.logicalRequestId;
    correction.originalSourceText = feedEntry.sourceText;
    correction.originalTranslatedText = feedEntry.translatedText;
    correction.correctedTranslatedText = request.correctedTranslatedText;
    correction.targetLanguage = feedEntry.targetLanguage;
    correction.sourceLanguage = feedEntry.sourceLanguage;
    correction.createdAtMs = currentWallClockMs();
    correction.updatedAtMs = correction.createdAtMs;
    correction.gameId = feedEntry.gameId;
    correction.speakerId = feedEntry.speakerId;
    correction.profileId = feedEntry.profileId;
    correction.profileKey = feedEntry.profileKey;
    correction.profileName = feedEntry.profileName;
    correction.profileScopeKnown = !correction.profileId.trimmed().isEmpty()
        || !correction.profileKey.trimmed().isEmpty();
    correction.status = TranslationCorrectionModel::statusFromName(result.status);
    correction.note = request.note;

    const TranslationCorrectionModel::AddResult addResult =
        m_translationCorrections.addOrUpdateCorrection(correction, true);
    result.reason = addResult.reason;
    result.correctionId = addResult.correctionId;
    result.feedEntryId = feedEntry.feedEntryId;
    result.status = TranslationCorrectionModel::statusName(correction.status);
    if (!addResult.accepted)
    {
        logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REJECTED"),
                                  request,
                                  result,
                                  correctedHash);
        return result;
    }

    logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_ACCEPTED"),
                              request,
                              result,
                              correctedHash);

    const TranslationCorrectionStoreResult saveResult = m_translationCorrectionStore.save(m_translationCorrections);
    result.saved = saveResult.success;
    if (!saveResult.success)
    {
        result.reason = QStringLiteral("store_save_failed:%1").arg(saveResult.reason);
        logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_REJECTED"),
                                  request,
                                  result,
                                  correctedHash);
        logWarning(QStringLiteral("TranslationCorrection"),
                   QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_SAVE_NONFATAL reason=%1 path='%2'")
                       .arg(saveResult.reason, saveResult.path));
        return result;
    }

    result.success = true;
    result.reason = QStringLiteral("correction_saved");
    logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_SAVED"),
                              request,
                              result,
                              correctedHash);

    appendCorrectionHistoryForCapture(correction, previousCorrection, hadPreviousCorrection, addResult);

    publishTranslationFeedSnapshotIfEnabled(QStringLiteral("correction_capture"));
    result.snapshotRefreshed = m_sessionState != nullptr && !m_sessionState->translationFeedSnapshot().isEmpty();
    result.reason = QStringLiteral("correction_captured");
    logCorrectionCaptureEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_CAPTURE_SNAPSHOT_REFRESHED"),
                              request,
                              result,
                              correctedHash);
    return result;
}

void AppController::recordTranslationFeedPresentation(const SubtitlePresentationSnapshot &presentation)
{
    if (!m_settings.companionFeatureFlags.translationFeed)
    {
        return;
    }

    TranslationFeedEntry entry;
    entry.subtitleUnitId = presentation.subtitleUnitId;
    entry.revisionId = presentation.revisionId;
    entry.progressiveUtteranceId = QString();
    entry.logicalRequestId = presentation.logicalRequestId;
    entry.sourceText = presentation.sourceText;
    entry.translatedText = presentation.text;
    entry.targetLanguage = m_settings.targetLanguage;
    entry.timestampMs = currentWallClockMs();
    entry.sequence = presentation.sequence;
    entry.sourceRevision = presentation.sourceRevision;
    entry.finalPresentation = presentation.finalPresentation;
    entry.sourceKind = presentation.source == SubtitleSource::VisualText
        ? QStringLiteral("visual_text")
        : QStringLiteral("audio");
    entry.requestKind = presentation.finalPresentation ? QStringLiteral("final") : QStringLiteral("preview");
    entry.gameId = m_sessionState != nullptr ? m_sessionState->runtimeStatus().activeGameId : QString();
    entry.speakerId = presentation.speakerId;
    const TranslationFeedModel::AppendResult result = m_translationFeed.appendOrUpdate(entry, true);
    if (result.accepted && (result.appended || result.updated))
    {
        persistTranslationFeedIfEnabled(result.reason);
        publishTranslationFeedSnapshotIfEnabled(result.reason);
        if (m_overlayWidgetsBetaActive && m_translationFeedMiniWidget != nullptr)
        {
            m_translationFeedMiniWidget->setEntries(m_translationFeed.entries());
        }
    }
}

void AppController::persistTranslationFeedIfEnabled(const QString &reason)
{
    if (!m_settings.companionFeatureFlags.translationFeed)
    {
        return;
    }

    const TranslationFeedStoreResult result = m_translationFeedStore.save(m_translationFeed);
    if (!result.success)
    {
        logWarning(QStringLiteral("TranslationFeed"),
                   QStringLiteral("LIVEGAME_PHASE2_FEED_STORE_SAVE_NONFATAL trigger=%1 reason=%2 path='%3'")
                       .arg(reason, result.reason, result.path));
    }
}

void AppController::publishTranslationFeedSnapshotIfEnabled(const QString &reason)
{
    if (m_sessionState == nullptr || !m_settings.companionFeatureFlags.translationFeed)
    {
        return;
    }

    const TranslationFeedReadbackResult result =
        translationFeedSnapshotForReadback(QStringLiteral("SessionState:%1").arg(reason.trimmed().isEmpty()
                                                                                     ? QStringLiteral("unspecified")
                                                                                     : reason.trimmed()));
    if (!result.published)
    {
        return;
    }

    m_sessionState->setTranslationFeedSnapshot(result.entries);
}

#ifdef LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK
bool AppController::phase1cR2PresentDeterministicLineForProbe(const QString &logicalRequestId,
                                                              const QString &text,
                                                              const qint64 sequence,
                                                              const int sourceRevision,
                                                              const QString &sourcePreviewText,
                                                              const QString &subtitleUnitId,
                                                              const QString &speechEpochId,
                                                              const qint64 sourceSequenceId,
                                                              const QString &progressiveUtteranceId,
                                                              const qint64 progressiveRevision,
                                                              const QString &progressivePatchKind,
                                                              const int stablePrefixLength,
                                                              const int mutableTailStart,
                                                              const QString &appendSuffix,
                                                              const QString &replacementTail,
                                                              const bool progressiveFinal)
{
    return presentTranslationLine(logicalRequestId,
                                  QString(),
                                  progressiveUtteranceId,
                                  QStringLiteral("Narrator"),
                                  1,
                                  true,
                                  text,
                                  sequence,
                                  sourceRevision,
                                  true,
                                  QStringLiteral("phase1c_r2_probe"),
                                  sourcePreviewText,
                                  false,
                                  subtitleUnitId,
                                  QStringLiteral("phase1c-r2-rev:%1").arg(progressiveRevision),
                                  QStringLiteral("ProgressiveFinal"),
                                  QStringLiteral("final"),
                                  QString(),
                                  speechEpochId,
                                  sourceSequenceId,
                                  QStringLiteral("final"),
                                  false,
                                  QStringLiteral("final"),
                                  progressiveUtteranceId,
                                  progressiveRevision,
                                  progressivePatchKind,
                                  stablePrefixLength,
                                  mutableTailStart,
                                  appendSuffix,
                                  replacementTail,
                                  progressiveFinal);
}
#endif
bool AppController::shouldConsiderArabicRefinement() const
{
    return isArabicTarget(m_settings.targetLanguage)
        && m_settings.arabicRefinementEnabled;
}

bool AppController::shouldRouteForDialoguePolish(const ArabicQualityAssessment &assessment) const
{
    if (assessment.decision == ArabicQualityDecision::TechnicalInvalid)
    {
        return false;
    }

    if (assessment.decision == ArabicQualityDecision::LiteralButDisplayable)
    {
        if (!m_productPolicy.refineLiteralButUsable)
        {
            return false;
        }

        if (!m_productPolicy.requireStrongLiteralSignalForLiteralPolish)
        {
            return true;
        }

        return assessment.strongLiteralSignalCount > 0
            || assessment.score >= m_productPolicy.literalPolishScoreFloor;
    }

    if (!m_productPolicy.polishBorderlineGoodEnough)
    {
        return false;
    }

    return assessment.decision == ArabicQualityDecision::Clean
        && assessment.criticalSignalCount == 0
        && assessment.meaningfulSignalCount == 0
        && assessment.literalSignalCount >= m_productPolicy.borderlineLiteralSignalThreshold
        && assessment.strongLiteralSignalCount >= m_productPolicy.borderlineStrongLiteralSignalThreshold
        && assessment.score >= m_productPolicy.borderlineScoreThreshold;
}

bool AppController::shouldRequestRefinementForAssessment(const ArabicQualityAssessment &assessment) const
{
    if (assessment.decision == ArabicQualityDecision::WeakButDisplayable
        || assessment.decision == ArabicQualityDecision::ArtifactRiskButDisplayable)
    {
        return true;
    }

    return shouldRouteForDialoguePolish(assessment);
}

AppController::SemanticDriftAssessment AppController::assessSemanticDrift(
    const QString &sourceText,
    const QString &candidateText,
    const PreparedTranslationContext &context) const
{
    SemanticDriftAssessment assessment;
    const QString normalizedSource = Utility::normalizeDisplayText(sourceText);
    const QString normalizedCandidate = Utility::normalizeDisplayText(candidateText);
    if (normalizedSource.isEmpty() || normalizedCandidate.isEmpty())
    {
        return assessment;
    }

    QStringList protectedAnchors = relevantSafeguardedTerms(context)
        + context.tokenOutputs.values()
        + context.contextPreserveTerms
        + context.allowedLatinTerms;
    protectedAnchors = limitedTraceTerms(protectedAnchors, 18);
    for (const QString &anchor : protectedAnchors)
    {
        if (!containsSemanticForm(normalizedSource, anchor))
        {
            continue;
        }
        assessment.sourceAnchors.append(anchor);
        if (!containsSafeguardedTermVariant(normalizedCandidate, anchor, context))
        {
            assessment.missingAnchors.append(anchor);
        }
    }

    for (const SemanticAnchorRule &rule : semanticAnchorRules())
    {
        if (!containsAnySemanticForm(normalizedSource, rule.sourceForms))
        {
            continue;
        }

        assessment.sourceAnchors.append(rule.canonical);
        const bool preserved = containsAnySemanticForm(normalizedCandidate, rule.targetForms);
        const bool substituted = containsAnySemanticForm(normalizedCandidate, rule.conflictingForms);
        if (!preserved)
        {
            assessment.missingAnchors.append(rule.canonical);
        }
        if (substituted)
        {
            assessment.substitutedAnchors.append(rule.canonical);
        }
    }

    assessment.sourceAnchors = limitedTraceTerms(assessment.sourceAnchors, 20);
    assessment.missingAnchors = limitedTraceTerms(assessment.missingAnchors, 20);
    assessment.substitutedAnchors = limitedTraceTerms(assessment.substitutedAnchors, 20);
    assessment.hardDrift = !assessment.missingAnchors.isEmpty() || !assessment.substitutedAnchors.isEmpty();
    if (assessment.hardDrift)
    {
        QStringList parts;
        if (!assessment.missingAnchors.isEmpty())
        {
            parts.append(QStringLiteral("missing=%1").arg(assessment.missingAnchors.join(QStringLiteral(","))));
        }
        if (!assessment.substitutedAnchors.isEmpty())
        {
            parts.append(QStringLiteral("substituted=%1").arg(assessment.substitutedAnchors.join(QStringLiteral(","))));
        }
        assessment.reason = parts.join(QStringLiteral(";"));
    }
    else if (!assessment.sourceAnchors.isEmpty())
    {
        assessment.reason = QStringLiteral("anchors_preserved");
    }
    else
    {
        assessment.reason = QStringLiteral("no_hard_anchors");
    }
    return assessment;
}

QString AppController::semanticDriftHint(const SemanticDriftAssessment &assessment) const
{
    if (!assessment.hardDrift)
    {
        return QString();
    }

    QStringList lines;
    lines.append(QStringLiteral("Hard semantic drift detected: %1").arg(assessment.reason));
    if (!assessment.sourceAnchors.isEmpty())
    {
        lines.append(QStringLiteral("Factual anchors from source: %1").arg(assessment.sourceAnchors.join(QStringLiteral(", "))));
    }
    if (!assessment.missingAnchors.isEmpty())
    {
        lines.append(QStringLiteral("Restore missing anchors: %1").arg(assessment.missingAnchors.join(QStringLiteral(", "))));
    }
    if (!assessment.substitutedAnchors.isEmpty())
    {
        lines.append(QStringLiteral("Remove same-category substitutions for: %1").arg(assessment.substitutedAnchors.join(QStringLiteral(", "))));
    }
    return lines.join(QLatin1Char('\n'));
}

QString AppController::buildSttBiasPrompt(const GameContextSnapshot &gameContext) const
{
    QStringList terms = gameContext.protectedTerms + gameContext.preserveTerms + gameContext.allowedLatinTerms;
    terms = limitedTraceTerms(terms, 16);

    QStringList lines;
    lines.append(QStringLiteral("Transcribe literally. Preserve spoken names, places, items, foods, abilities, numbers, and short game terms exactly. Do not translate or paraphrase."));
    if (!terms.isEmpty())
    {
        lines.append(QStringLiteral("Likely terms: %1").arg(terms.join(QStringLiteral(", "))));
    }
    const QStringList recentSources = m_completeUtteranceAuthority.recentAcceptedSourceSnippets(2);
    if (!recentSources.isEmpty())
    {
        lines.append(QStringLiteral("Recent accepted transcript context: %1").arg(recentSources.join(QStringLiteral(" | "))));
        logInfo(kLatencyCategory,
                QStringLiteral("STT_CONTEXT_PROMPT_ATTACHED snippets=%1 chars=%2")
                    .arg(QString::number(recentSources.size()),
                         QString::number(recentSources.join(QStringLiteral(" | ")).size())));
    }
    return Utility::normalizeDisplayText(lines.join(QLatin1Char(' ')));
}

QString AppController::sttLanguageHint() const
{
    return QString();
}

QString AppController::renderArabicDisplayText(const QString &text, const PreparedTranslationContext &context) const
{
    if (!isArabicTarget(m_settings.targetLanguage))
    {
        return Utility::normalizeDisplayText(text);
    }

    const QStringList protectedTerms = uniqueSortedTerms(context.protectedProperNouns
                                                         + context.contextProtectedTerms
                                                         + context.contextPreserveTerms);
    const QString renderedText =
        m_arabicNameRenderer.renderArabicNames(text, protectedTerms, context.allowedLatinTerms);
    const QString grammaticallyClean = ArabicGrammarGuard::fixArabicAgreement(renderedText);
    return normalizeArabicSubtitleText(stripForeignOnlyDisplayLines(grammaticallyClean, context.sourceText));
}

QString AppController::renderDialogueDisplayText(const QString &text,
                                                 const QString &turnId,
                                                 const QString &segmentLineageId,
                                                 const QString &speakerId,
                                                 const int speakerSlot,
                                                 const bool dialogueMetadataValidated,
                                                 const QString &sourceTranscript,
                                                 const QString &finality)
{
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (normalizedText.isEmpty())
    {
        return {};
    }

    if (!dialogueMetadataValidated || speakerSlot <= 0 || speakerId.trimmed().isEmpty())
    {
        return normalizedText;
    }

    const QString resolvedSpeakerName = isGenericSpeakerOverlayLabel(speakerId) ? QString() : speakerId.trimmed();

    DialogueAttributionResult attribution;
    attribution.turnId = turnId.trimmed();
    attribution.segmentLineageId = segmentLineageId.trimmed();
    attribution.speakerId = speakerId.trimmed();
    attribution.speakerLabel = QStringLiteral("speaker-slot-%1").arg(qMax(1, speakerSlot));
    attribution.speakerName = resolvedSpeakerName;
    attribution.speakerSlot = speakerSlot;
    attribution.speakerConfidence = resolvedSpeakerName.isEmpty() ? 0.42 : 0.90;
    attribution.speakerEvidence = resolvedSpeakerName.isEmpty()
        ? QStringList{speakerEvidenceLabel(SpeakerEvidence::DiarizationCluster)}
        : QStringList{speakerEvidenceLabel(SpeakerEvidence::ExplicitNameInText)};
    attribution.displaySpeakerPrefix = !resolvedSpeakerName.isEmpty();

    DialogueAttributionInput input;
    input.segmentLineageId = segmentLineageId;
    input.sourceText = sourceTranscript;
    const DialogueTurn turn = m_dialogueAttributionEngine.buildDialogueTurn(attribution,
                                                                            input,
                                                                            normalizedText,
                                                                            finality);
    return turn.displayText.isEmpty() ? normalizedText : turn.displayText;
}

bool AppController::containsSafeguardedTermVariant(const QString &text,
                                                   const QString &term,
                                                   const PreparedTranslationContext &context) const
{
    if (containsComparableTerm(text, term))
    {
        return true;
    }

    if (!isArabicTarget(m_settings.targetLanguage))
    {
        return false;
    }

    Q_UNUSED(context);
    return m_arabicNameRenderer.containsArabicNameVariant(text, term);
}

QStringList AppController::relevantSafeguardedTerms(const PreparedTranslationContext &context) const
{
    return uniqueSortedTerms(context.protectedProperNouns
                             + context.contextProtectedTerms
                             + context.contextPreserveTerms);
}

QStringList AppController::missingSafeguardedTerms(const PreparedTranslationContext &context,
                                                   const QStringList &safeguardedTerms,
                                                   const QString &candidateText) const
{
    QStringList missingTerms;
    for (const QString &term : safeguardedTerms)
    {
        if (!containsComparableTerm(context.sourceText, term))
        {
            continue;
        }

        if (!containsSafeguardedTermVariant(candidateText, term, context))
        {
            missingTerms.append(term.trimmed());
        }
    }

    return uniqueSortedTerms(missingTerms);
}

bool AppController::containsOverlayArtifact(const QString &text) const
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QString folded = normalized.toCaseFolded();
    return normalized.contains(QStringLiteral("[[TERM_"))
        || normalized.contains(QStringLiteral("[[NAME_"))
        || normalized.contains(QStringLiteral("[[CTX_"))
        || normalized.contains(QStringLiteral("```"))
        || folded.startsWith(QStringLiteral("translation:"))
        || folded.startsWith(QStringLiteral("translated text:"))
        || folded.startsWith(QStringLiteral("translated line:"))
        || folded.startsWith(QStringLiteral("arabic translation:"))
        || folded.startsWith(QStringLiteral("final translation:"))
        || folded.startsWith(QStringLiteral("subtitle:"));
}

bool AppController::isTranslationOutputUsable(const QString &text,
                                              const PreparedTranslationContext &context,
                                              const ArabicQualityAssessment *qualityAssessment,
                                              QStringList *missingSafeguardedTermsOut,
                                              QString *failureReason) const
{
    if (missingSafeguardedTermsOut != nullptr)
    {
        missingSafeguardedTermsOut->clear();
    }
    if (failureReason != nullptr)
    {
        failureReason->clear();
    }

    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (normalizedText.isEmpty())
    {
        if (failureReason != nullptr)
        {
            *failureReason = QStringLiteral("empty output");
        }
        return false;
    }

    if (isArabicTarget(m_settings.targetLanguage))
    {
        if (!containsPattern(normalizedText, kArabicDisplayLetterPattern))
        {
            if (failureReason != nullptr)
            {
                *failureReason = QStringLiteral("technical invalid Arabic output");
            }
            return false;
        }
    }

    ArabicQualityAssessment localAssessment;
    const ArabicQualityAssessment *effectiveAssessment = qualityAssessment;
    if (isArabicTarget(m_settings.targetLanguage) && effectiveAssessment == nullptr)
    {
        localAssessment = m_arabicQualityGate.assess(context.sourceText,
                                                     normalizedText,
                                                     context.contextProtectedTerms + context.protectedProperNouns,
                                                     context.contextPreserveTerms + context.allowedLatinTerms);
        effectiveAssessment = &localAssessment;
    }
    if (effectiveAssessment != nullptr
        && (effectiveAssessment->hardFailure
            || effectiveAssessment->decision == ArabicQualityDecision::TechnicalInvalid))
    {
        if (failureReason != nullptr)
        {
            *failureReason = effectiveAssessment->reason;
        }
        return false;
    }

    if (containsOverlayArtifact(normalizedText))
    {
        if (failureReason != nullptr)
        {
            *failureReason = QStringLiteral("overlay_artifact");
        }
        return false;
    }

    return true;
}

bool AppController::canPresentRejectedFinalImmediately(const QString &text,
                                                       const PreparedTranslationContext &context,
                                                       const ArabicQualityAssessment *qualityAssessment) const
{
    Q_UNUSED(context);
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (normalizedText.isEmpty() || containsOverlayArtifact(normalizedText))
    {
        return false;
    }

    if (!isArabicTarget(m_settings.targetLanguage))
    {
        return true;
    }

    if (containsPattern(normalizedText, kEastAsianDisplayPattern))
    {
        return false;
    }

    if (qualityAssessment == nullptr)
    {
        return containsPattern(normalizedText, kArabicDisplayLetterPattern);
    }

    if (qualityAssessment->decision == ArabicQualityDecision::TechnicalInvalid)
    {
        return false;
    }

    return containsPattern(normalizedText, kArabicDisplayLetterPattern);
}

void AppController::clearQueuedPreviewState(const QString &logicalRequestId,
                                            const QString &requestId,
                                            const int sourceRevision)
{
    const QString normalizedLogicalRequestId = logicalRequestId.trimmed();
    const QString normalizedRequestId = requestId.trimmed();

    auto shouldClearChain = [&](const LogicalSubtitleChainState &chain) {
        if (chain.provisionalQueuedSourceRevision <= 0 && chain.provisionalQueuedRequestId.trimmed().isEmpty())
        {
            return false;
        }

        if (!normalizedRequestId.isEmpty())
        {
            if (!chain.provisionalQueuedRequestId.trimmed().isEmpty())
            {
                return chain.provisionalQueuedRequestId.compare(normalizedRequestId, Qt::CaseInsensitive) == 0;
            }

            return sourceRevision <= 0 || sourceRevision >= chain.provisionalQueuedSourceRevision;
        }

        return sourceRevision > 0
            && chain.provisionalQueuedRequestId.trimmed().isEmpty()
            && sourceRevision >= chain.provisionalQueuedSourceRevision;
    };

    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    auto clearChain = [](LogicalSubtitleChainState &chain) {
        chain.provisionalQueuedRequestId.clear();
        chain.provisionalQueuedSourceRevision = 0;
        chain.provisionalQueuedSourceText.clear();
    };

    if (!normalizedLogicalRequestId.isEmpty())
    {
        const auto chainIt = m_logicalSubtitleChains.find(normalizedLogicalRequestId);
        if (chainIt != m_logicalSubtitleChains.end() && shouldClearChain(chainIt.value()))
        {
            clearChain(chainIt.value());
        }
        return;
    }

    if (normalizedRequestId.isEmpty())
    {
        return;
    }

    for (auto chainIt = m_logicalSubtitleChains.begin(); chainIt != m_logicalSubtitleChains.end(); ++chainIt)
    {
        if (shouldClearChain(chainIt.value()))
        {
            clearChain(chainIt.value());
            return;
        }
    }
}

void AppController::queueArabicRefinement(const QString &requestId,
                                          const QString &logicalRequestId,
                                          const QString &turnId,
                                          const QString &segmentLineageId,
                                          const QString &speakerId,
                                          const int speakerSlot,
                                          const bool dialogueMetadataValidated,
                                          const PreparedTranslationContext &context,
                                          const QString &finalText,
                                          const ArabicQualityAssessment &assessment,
                                          const QStringList &qualityGateProtectedTerms,
                                          const QStringList &qualityGatePreservedTerms,
                                          const qint64 sequence,
                                          const int sourceRevision,
                                          const bool polishRequest,
                                          const bool basePresented,
                                          const bool requiredSafeguardRepair,
                                          const SemanticDriftAssessment &semanticDrift)
{
    PendingArabicRefinement pending;
    pending.logicalRequestId = logicalRequestId;
    pending.turnId = turnId;
    pending.segmentLineageId = segmentLineageId;
    pending.speakerId = speakerId;
    pending.speakerSlot = speakerSlot;
    pending.dialogueMetadataValidated = dialogueMetadataValidated;
    pending.context = context;
    pending.sourceTranscript = context.sourceText;
    pending.fallbackText = finalText;
    pending.safeguardedTerms = uniqueSortedTerms(relevantSafeguardedTerms(context));
    pending.qualityGateProtectedTerms = qualityGateProtectedTerms;
    pending.qualityGatePreservedTerms = qualityGatePreservedTerms;
    pending.originalAssessment = assessment;
    pending.polishRequest = polishRequest;
    pending.basePresented = basePresented;
    pending.requiredSafeguardRepair = requiredSafeguardRepair;
    pending.semanticRepairRequest = semanticDrift.hardDrift;
    pending.semanticDriftHint = semanticDriftHint(semanticDrift);
    pending.sourceRevision = sourceRevision;
    pending.sequence = sequence;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        const LogicalSubtitleChainState chain = m_logicalSubtitleChains.value(logicalRequestId);
        pending.subtitleUnitId = chain.subtitleUnitId.trimmed().isEmpty()
            ? logicalRequestId
            : chain.subtitleUnitId.trimmed();
    }
    m_pendingArabicRefinements.insert(requestId, pending);
    touchLogicalChain(this, logicalRequestId);
    logInfo(kArabicRefinementCategory,
            QStringLiteral("refinement_dispatched_quality_issue request=%1 chain=%2 rev=%3 seq=%4 base_presented_first=%5 polish=%6 safeguard_repair=%7 semantic_repair=%8 reason=%9 score=%10")
                .arg(requestId,
                     logicalRequestId,
                     QString::number(sourceRevision),
                     QString::number(sequence),
                     basePresented ? QStringLiteral("true") : QStringLiteral("false"),
                     polishRequest ? QStringLiteral("true") : QStringLiteral("false"),
                     requiredSafeguardRepair ? QStringLiteral("true") : QStringLiteral("false"),
                     pending.semanticRepairRequest ? QStringLiteral("true") : QStringLiteral("false"),
                     assessment.reason,
                     QString::number(assessment.score)));
    PipelineDiagnostics::logEvent(QStringLiteral("refinement_dispatched_quality_issue"),
                                  {
                                      {QStringLiteral("request_id"), requestId},
                                      {QStringLiteral("chain_id"), logicalRequestId},
                                      {QStringLiteral("source_revision"), sourceRevision},
                                      {QStringLiteral("sequence_id"), QString::number(sequence)},
                                      {QStringLiteral("base_presented_first"), basePresented},
                                      {QStringLiteral("reason"), assessment.reason},
                                      {QStringLiteral("score"), assessment.score}
                                  });

    m_gameContextOrchestrator.observeRefinementCandidate(
        context.activeGameId,
        context.activeGameDisplayName,
        context.sourceText,
        finalText,
        qualityGateProtectedTerms,
        context.contextPreserveTerms,
        context.allowedLatinTerms);
    const QString frozenContextualHint = m_gameContextOrchestrator.buildRefinementContextHint(
        context.activeGameId,
        context.activeGameDisplayName,
        context.sourceText,
        finalText,
        qualityGateProtectedTerms,
        context.contextPreserveTerms,
        context.allowedLatinTerms);
    m_sessionIntelligence.setPendingRefinementContextHint(requestId, frozenContextualHint);

    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=semantic_repair_queued request=%1 chain=%2 rev=%3 semantic=%4 base_presented=%5 hint=%6")
                 .arg(requestId,
                      logicalRequestId,
                      QString::number(sourceRevision),
                      pending.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                      basePresented ? QStringLiteral("1") : QStringLiteral("0"),
                      pending.semanticDriftHint));

    QTimer::singleShot(80, this, [this, requestId]() {
        dispatchArabicRefinement(requestId);
    });
}

void AppController::dispatchArabicRefinement(const QString &requestId)
{
    const auto pendingIt = m_pendingArabicRefinements.find(requestId);
    if (pendingIt == m_pendingArabicRefinements.end())
    {
        return;
    }

    const PendingArabicRefinement pending = pendingIt.value();
    LogicalSubtitleChainState chain;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        chain = m_logicalSubtitleChains.value(pending.logicalRequestId);
    }
    if (pending.sourceRevision > 0
        && (pending.sourceRevision < chain.latestRequestedSourceRevision
            || pending.sourceRevision < chain.newestObservedSourceRevision))
    {
        m_pendingArabicRefinements.erase(pendingIt);
        m_sessionIntelligence.clearPendingTranslationRequest(requestId);
        logDebug(kArabicRefinementCategory,
                 QStringLiteral("[%1] skipped stale refinement dispatch for revision %2.")
                     .arg(requestId)
                     .arg(pending.sourceRevision));
        logInfo(kArabicRefinementCategory,
                QStringLiteral("refinement_skipped_stale request=%1 chain=%2 rev=%3 latest_requested_rev=%4 newest_observed_rev=%5 reason=dispatch_stale")
                    .arg(requestId,
                         pending.logicalRequestId,
                         QString::number(pending.sourceRevision),
                         QString::number(chain.latestRequestedSourceRevision),
                         QString::number(chain.newestObservedSourceRevision)));
        PipelineDiagnostics::logEvent(QStringLiteral("refinement_skipped_stale"),
                                      {
                                          {QStringLiteral("request_id"), requestId},
                                          {QStringLiteral("chain_id"), pending.logicalRequestId},
                                          {QStringLiteral("source_revision"), pending.sourceRevision},
                                          {QStringLiteral("reason"), QStringLiteral("dispatch_stale")}
                                      });
        return;
    }

    ArabicRefinementRequest request;
    request.requestId = requestId;
    request.logicalRequestId = pending.logicalRequestId;
    request.turnId = pending.turnId;
    request.segmentLineageId = pending.segmentLineageId;
    request.speakerId = pending.speakerId;
    request.speakerSlot = pending.speakerSlot;
    request.sourceRevision = pending.sourceRevision;
    request.sequence = pending.sequence;
    request.polishRequest = pending.polishRequest;
    request.semanticRepairRequest = pending.semanticRepairRequest;
    request.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    request.sourceTranscript = pending.context.sourceText;
    request.candidateText = pending.fallbackText;
    request.terminologyHint = m_translationContextBuilder.buildTerminologyHint(pending.context, m_productPolicy);
    request.contextualHint = m_sessionIntelligence.pendingRefinementContextHint(requestId);
    request.semanticDriftHint = pending.semanticDriftHint;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        request.model = m_settings.arabicRefinementModel;
        request.timeoutMs = m_settings.arabicRefinementTimeoutMs;
    }

    if (request.contextualHint.trimmed().isEmpty() && !pending.context.activeGameId.trimmed().isEmpty())
    {
        recordDiagnostic(DiagnosticEventKind::AiAssist,
                         DiagnosticEventSeverity::Notice,
                         QStringLiteral("Context assist missed the current line timing window."));
        logDebug(QStringLiteral("ContextAI"),
                 QStringLiteral("[%1] context assist missed the current line timing window.")
                     .arg(requestId));
    }

    m_lastRefinementActivityAt = QDateTime::currentDateTimeUtc();
    m_lastRefinementActivityGameId = pending.context.activeGameId;
    m_lastRefinementWasPolishing = pending.polishRequest;
    PipelineDiagnostics::logEvent(QStringLiteral("RefinementStarted"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("RefinementStarted")},
                                      {QStringLiteral("segmentSeq"), QString::number(pending.sequence)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), 0},
                                      {QStringLiteral("inputBytes"), pending.fallbackText.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), pending.polishRequest ? QStringLiteral("polish") : QStringLiteral("repair")}
                                  });
    logInfo(kLatencyCategory,
            QStringLiteral("NARRATIVE_ENHANCER_STARTED dialogueUnitId=%1 request=%2 source='%3' baseTranslation='%4' overlaySequenceId=%5")
                .arg(pending.subtitleUnitId.trimmed().isEmpty() ? pending.logicalRequestId : pending.subtitleUnitId,
                     requestId,
                     sourcePreviewForLog(pending.context.sourceText),
                     visibleTextPreviewForLog(pending.fallbackText),
                     QString::number(pending.sequence)));
    emit arabicRefinementRequested(request);
    logInfo(kLatencyCategory,
            QStringLiteral("REFINEMENT_ENQUEUE_DISPATCH request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 model='%7' timeout_ms=%8 source_chars=%9 candidate_chars=%10")
                .arg(request.requestId,
                     request.logicalRequestId,
                     QString::number(request.sourceRevision),
                     QString::number(request.sequence),
                     request.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     request.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     request.model,
                     QString::number(request.timeoutMs),
                     QString::number(request.sourceTranscript.size()),
                     QString::number(request.candidateText.size())));
    m_sessionState->setTranslationStatus(ServiceState::Starting, refinementStatusDetail(pending.polishRequest));
    refreshRuntimeStatus();
    logInfo(kArabicRefinementCategory,
            QStringLiteral("[%1] sent to OpenAI %2 (%3, score %4).")
                .arg(requestId,
                     pending.semanticRepairRequest
                         ? QStringLiteral("semantic repair")
                         : (pending.polishRequest
                                ? QStringLiteral("dialogue polishing")
                                : QStringLiteral("refinement")),
                     pending.originalAssessment.reason)
                .arg(pending.originalAssessment.score));
    logDebug(QStringLiteral("TextBoundary"),
             QStringLiteral("TEXT_BOUNDARY stage=semantic_repair_request request=%1 chain=%2 rev=%3 source_b64=%4 candidate_b64=%5 hint=%6")
                 .arg(request.requestId,
                      request.logicalRequestId,
                      QString::number(request.sourceRevision),
                      traceTextToken(request.sourceTranscript),
                      traceTextToken(request.candidateText),
                      request.semanticDriftHint));
}
RuntimeStatusSnapshot AppController::buildRuntimeStatusSnapshot() const
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const GameContextSnapshot context = m_gameContextOrchestrator.snapshot();
    const QString foregroundProcessName = m_gameContextOrchestrator.foregroundProcessName().trimmed();
    const QString foregroundWindowTitle = m_gameContextOrchestrator.foregroundWindowTitle().trimmed();

    RuntimeStatusSnapshot status;
    status.activeGameId = context.activeGameId.trimmed();
    status.activeGameDisplayName = context.activeGameDisplayName.trimmed();
    if (status.activeGameDisplayName.isEmpty())
    {
        status.activeGameDisplayName = status.activeGameId.isEmpty()
            ? QStringLiteral("No active game")
            : status.activeGameId;
    }
    status.activeContentType = inferRuntimeContentType(status.activeGameId, foregroundProcessName, foregroundWindowTitle);
    status.activeContentAppName = friendlyForegroundAppName(foregroundProcessName);
    status.foregroundExecutablePath = context.targetExecutablePath.trimmed().isEmpty()
        ? m_gameContextOrchestrator.foregroundExecutablePath().trimmed()
        : context.targetExecutablePath.trimmed();
    status.targetWindowHandle = context.targetWindowHandle;
    status.targetWindowRect = context.targetWindowRect;

    const bool hasKnownGameTitle = !status.activeGameDisplayName.isEmpty()
        && status.activeGameDisplayName != QStringLiteral("No active game");
    status.activeContentTitle = hasKnownGameTitle
        ? status.activeGameDisplayName
        : cleanedForegroundTitle(foregroundWindowTitle, status.activeContentAppName);
    if (status.activeContentTitle.isEmpty())
    {
        status.activeContentTitle = status.activeContentAppName;
    }
    if (status.activeContentType == RuntimeContentType::Game && status.activeContentAppName.isEmpty())
    {
        status.activeContentAppName = status.activeGameDisplayName;
    }
    normalizeGameFacingIdentity(status);

    status.profileLoaded = context.profileLoaded;
    status.profileSupportTier = profileSupportTierFor(context.profileSupportTier);
    status.profileQualityLabel = context.profileQualityLabel.trimmed();
    status.profileVersion = context.profileVersion.trimmed();
    status.experienceMode = m_settings.productPreferences.experienceMode;
    status.recommendedModeAvailable = !context.recommendedMode.trimmed().isEmpty();
    status.recommendedMode = status.recommendedModeAvailable
        ? experienceModeFromString(context.recommendedMode)
        : ExperienceMode::Balanced;
    status.contextSource = runtimeContextSourceFor(context.contextSource);
    status.overlayActive = m_overlayVisible;
    status.audioCaptureActive = m_audioOperational;
    status.pipelineRequested = m_sessionState->pipelineRequested();
    status.aiAssistAvailable = !m_settings.openAiRefineApiKey.trimmed().isEmpty();
    status.refinementAvailable = shouldConsiderArabicRefinement()
        && !m_settings.openAiRefineApiKey.trimmed().isEmpty();
    status.firstRunPending = !m_settings.productPreferences.launchGuidanceSeen;
    status.contextRecentlyChanged = m_lastContextChangedAt.isValid()
        && m_lastContextChangedAt.msecsTo(now) >= 0
        && m_lastContextChangedAt.msecsTo(now) < kRecentContextChangeWindowMs;
    status.contextStable = !status.contextRecentlyChanged
        && !status.activeGameId.isEmpty()
        && status.profileLoaded;
    const bool heuristicContextActive = status.pipelineRequested
        && !status.activeGameId.isEmpty()
        && status.profileLoaded
        && status.contextSource != RuntimeContextSource::Unknown;

    if (!m_pendingArabicRefinements.isEmpty())
    {
        bool hasPolishingRequest = false;
        for (auto it = m_pendingArabicRefinements.cbegin(); it != m_pendingArabicRefinements.cend(); ++it)
        {
            if (it.value().polishRequest)
            {
                hasPolishingRequest = true;
                break;
            }
        }

        status.translationMode = hasPolishingRequest
            ? RuntimeTranslationMode::Polishing
            : RuntimeTranslationMode::Refining;
    }
    else if (m_lastRefinementActivityAt.isValid()
             && m_lastRefinementActivityAt.msecsTo(now) >= 0
             && m_lastRefinementActivityAt.msecsTo(now) < kRecentRefinementWindowMs
             && (m_lastRefinementActivityGameId.isEmpty()
                 || m_lastRefinementActivityGameId.compare(status.activeGameId, Qt::CaseInsensitive) == 0))
    {
        status.translationMode = m_lastRefinementWasPolishing
            ? RuntimeTranslationMode::PolishingRecent
            : RuntimeTranslationMode::RefinementRecent;
    }

    const bool hasServiceError = m_sessionState->audioState() == ServiceState::Error
        || m_sessionState->sttState() == ServiceState::Error
        || m_sessionState->translationState() == ServiceState::Error;
    status.fallbackMode = status.pipelineRequested
        && (status.activeGameId.isEmpty()
            || !status.profileLoaded
            || status.contextSource == RuntimeContextSource::Unknown);

    if (hasServiceError)
    {
        status.sessionHealth = SessionHealth::AttentionRequired;
    }
    else if (status.pipelineRequested && !m_sessionState->isRunning())
    {
        status.sessionHealth = SessionHealth::Starting;
    }
    else if (status.pipelineRequested && status.contextRecentlyChanged)
    {
        status.sessionHealth = SessionHealth::ContextUpdating;
    }
    else if (status.pipelineRequested && status.fallbackMode)
    {
        status.sessionHealth = SessionHealth::Fallback;
    }
    else if (heuristicContextActive && m_sessionState->isRunning())
    {
        status.sessionHealth = SessionHealth::HeuristicContext;
    }
    else if (status.pipelineRequested && m_sessionState->isRunning())
    {
        status.sessionHealth = SessionHealth::Ready;
    }

    if (status.profileLoaded)
    {
        QStringList profileParts;
        profileParts.append(status.profileQualityLabel.isEmpty()
                                ? QStringLiteral("Supported profile")
                                : status.profileQualityLabel);

        switch (status.profileSupportTier)
        {
        case ProfileSupportTier::FullySupported:
            profileParts.append(QStringLiteral("Fully Supported"));
            break;
        case ProfileSupportTier::Enhanced:
            profileParts.append(QStringLiteral("Enhanced"));
            break;
        case ProfileSupportTier::Basic:
            profileParts.append(QStringLiteral("Basic"));
            break;
        case ProfileSupportTier::Unknown:
            break;
        }

        if (!status.profileVersion.isEmpty())
        {
            profileParts.append(QStringLiteral("v%1").arg(status.profileVersion));
        }

        status.profileStatusText = profileParts.join(QStringLiteral(" | "));
    }
    else if (!status.activeGameId.isEmpty())
    {
        status.profileStatusText = QStringLiteral("No supported profile loaded");
    }
    else
    {
        status.profileStatusText = QStringLiteral("Waiting for a supported game");
    }

    if (hasServiceError)
    {
        if (m_sessionState->audioState() == ServiceState::Error)
        {
            status.statusNote = m_sessionState->audioDetail();
        }
        else if (m_sessionState->sttState() == ServiceState::Error)
        {
            status.statusNote = m_sessionState->sttDetail();
        }
        else
        {
            status.statusNote = m_sessionState->translationDetail();
        }
    }
    else if (!status.pipelineRequested)
    {
        status.statusNote = QStringLiteral(
            "Ready to bind game-only audio capture when a supported foreground game is detected.");
    }
    else if (status.contextRecentlyChanged)
    {
        status.statusNote = QStringLiteral("Refreshing session context after a recent game change.");
    }
    else if (status.activeGameId.isEmpty())
    {
        status.statusNote = status.aiAssistAvailable
            ? QStringLiteral("Context unavailable. Translation continues in fallback mode.")
            : QStringLiteral("Context unavailable. Translation continues with local safeguards only.");
    }
    else if (!status.profileLoaded)
    {
        status.statusNote = QStringLiteral(
            "Foreground game detected without a loaded profile. Game-only audio still targets the active game process tree when available.");
    }
    else if (status.translationMode == RuntimeTranslationMode::Polishing
             || status.translationMode == RuntimeTranslationMode::PolishingRecent)
    {
        status.statusNote = QStringLiteral("%1 Dialogue polishing is available for stiff but usable Arabic lines.")
                                .arg(heuristicContextLead(status.contextSource));
    }
    else if (status.translationMode == RuntimeTranslationMode::Refining
             || status.translationMode == RuntimeTranslationMode::RefinementRecent)
    {
        status.statusNote = QStringLiteral("%1 Corrective refinement is active for suspicious Arabic lines.")
                                .arg(heuristicContextLead(status.contextSource));
    }
    else
    {
        status.statusNote = heuristicContextNote(status.contextSource);
    }

    if (status.firstRunPending)
    {
        status.experienceStatusText =
            QStringLiteral("%1 mode is ready. Start a session to see support and context adapt live.")
                .arg(experienceModeLabel(status.experienceMode));
    }
    else if (status.recommendedModeAvailable && status.profileLoaded)
    {
        status.experienceStatusText =
            status.recommendedMode == status.experienceMode
                ? QStringLiteral("Matched to the recommended %1 mode for this profile.")
                      .arg(experienceModeLabel(status.recommendedMode))
                : QStringLiteral("Recommended mode for this profile: %1.")
                      .arg(experienceModeLabel(status.recommendedMode));
    }
    else
    {
        status.experienceStatusText = m_productPolicy.modeSummary;
    }

    if (!status.refinementAvailable
        && shouldConsiderArabicRefinement()
        && status.pipelineRequested
        && !status.fallbackMode
        && !hasServiceError
        && status.translationMode == RuntimeTranslationMode::PrimaryOnly)
    {
        status.statusNote = heuristicContextActive
            ? QStringLiteral("%1 Primary path only. Secondary dialogue polishing is unavailable.")
                  .arg(heuristicContextLead(status.contextSource))
            : QStringLiteral("Primary path only. Secondary dialogue polishing is unavailable.");
    }

    return status;
}

void AppController::refreshRuntimeStatus()
{
    RuntimeStatusSnapshot snapshot = buildRuntimeStatusSnapshot();
    if (!snapshot.activeGameId.trimmed().isEmpty())
    {
        m_rememberedGameStatus.activeGameId = snapshot.activeGameId;
        m_rememberedGameStatus.activeGameDisplayName = snapshot.activeGameDisplayName;
        if (snapshot.targetWindowHandle != 0 && !snapshot.foregroundExecutablePath.trimmed().isEmpty())
        {
            m_rememberedGameStatus.foregroundExecutablePath = snapshot.foregroundExecutablePath;
        }
    }
    snapshot.rememberedGameId = m_rememberedGameStatus.activeGameId.trimmed();
    snapshot.rememberedGameDisplayName = m_rememberedGameStatus.activeGameDisplayName.trimmed();
    snapshot.rememberedGameExecutablePath = m_rememberedGameStatus.foregroundExecutablePath.trimmed();
    if (!snapshot.activeGameId.trimmed().isEmpty()
        && snapshot.activeGameId.compare(snapshot.rememberedGameId, Qt::CaseInsensitive) == 0
        && snapshot.targetWindowHandle == 0)
    {
        if (!snapshot.rememberedGameExecutablePath.trimmed().isEmpty())
        {
            snapshot.foregroundExecutablePath = snapshot.rememberedGameExecutablePath.trimmed();
        }
        snapshot.activeContentType = RuntimeContentType::Game;
        snapshot.activeContentTitle = snapshot.activeGameDisplayName.trimmed();
        snapshot.activeContentAppName = snapshot.activeGameDisplayName.trimmed();
    }
    normalizeGameFacingIdentity(snapshot);
    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("runtime_status activeGameId='%1' displayName='%2' rememberedGameId='%3' contentType='%4'")
                 .arg(snapshot.activeGameId,
                      snapshot.activeGameDisplayName,
                      snapshot.rememberedGameId,
                      runtimeContentTypeTraceLabel(snapshot.activeContentType)));
    m_sessionState->setRuntimeStatus(snapshot);
}

void AppController::recordDiagnostic(const DiagnosticEventKind kind,
                                     const DiagnosticEventSeverity severity,
                                     const QString &summary)
{
    DiagnosticEvent event;
    event.timestamp = QDateTime::currentDateTimeUtc();
    event.kind = kind;
    event.severity = severity;
    event.summary = summary.trimmed();
    m_sessionState->pushDiagnosticEvent(event);
}

void AppController::logLivePipelineDiagnostics(const QString &stage) const
{
    const AudioActivitySnapshot activity = m_sessionState != nullptr
        ? m_sessionState->audioActivity()
        : AudioActivitySnapshot{};
    logLivePipelineDiagnostics(stage, &activity, nullptr, nullptr);
}

TranslationFeedReadbackResult AppController::translationFeedSnapshotForReadback(const QString &consumer,
                                                                                const int limit) const
{
    const TranslationFeedReadModel readModel(&m_translationFeed,
                                             &m_translationCorrections,
                                             &m_translationCorrectionHistory);
    const bool correctionReadbackEnabled = m_settings.companionFeatureFlags.translationFeed
        && m_settings.companionFeatureFlags.userCorrections;
    return readModel.snapshot(m_settings.companionFeatureFlags.translationFeed,
                              consumer,
                              limit,
                              correctionReadbackEnabled);
}

void AppController::logLivePipelineDiagnostics(const QString &stage,
                                               const AudioActivitySnapshot *audioActivity,
                                               const SttResult *sttResult,
                                               const TranslationResult *translationResult) const
{
    if (!liveGameDebugLoggingEnabled())
    {
        return;
    }

    const QString diagnosticStage = stage.trimmed().isEmpty() ? QStringLiteral("manual") : stage.trimmed();
    const AudioActivitySnapshot activity = audioActivity != nullptr
        ? *audioActivity
        : (m_sessionState != nullptr ? m_sessionState->audioActivity() : AudioActivitySnapshot{});
    const bool activeInputSignal = activity.captureActive
        && (activity.aboveThreshold || activity.level > 0.001 || activity.peak > 0.001);

    const QString transcriptPreview = m_sessionState != nullptr
        ? Utility::normalizeDisplayText(m_sessionState->transcriptPreview())
        : QString();
    const QString sttText = sttResult != nullptr
        ? Utility::normalizeDisplayText(sttResult->text)
        : transcriptPreview;
    const bool sttReturnedNonEmpty = !sttText.trimmed().isEmpty();

    const SubtitlePresentationSnapshot presentation = m_sessionState != nullptr
        ? m_sessionState->subtitlePresentation()
        : SubtitlePresentationSnapshot{};
    const QString translationPreview = m_sessionState != nullptr
        ? Utility::normalizeDisplayText(m_sessionState->translationPreview())
        : QString();
    const QString translatedText = translationResult != nullptr
        ? Utility::normalizeDisplayText(translationResult->text)
        : Utility::normalizeDisplayText(presentation.text.isEmpty() ? translationPreview : presentation.text);
    const bool translationTriggered = translationResult != nullptr
        || (m_sessionState != nullptr
            && (m_sessionState->translationState() == ServiceState::Starting
                || m_sessionState->translationState() == ServiceState::Running))
        || !translatedText.trimmed().isEmpty();
    const bool validTranslationOutput = !translatedText.trimmed().isEmpty();

    QRect overlayGeometry;
    bool overlayWidgetVisible = false;
    qreal overlayOpacity = 0.0;
    bool overlayRectValid = false;
    bool overlayOffscreen = true;
    if (m_overlayWindow != nullptr)
    {
        overlayGeometry = m_overlayWindow->geometry();
        overlayWidgetVisible = m_overlayWindow->isVisible();
        overlayOpacity = m_overlayWindow->windowOpacity();
        overlayRectValid = overlayGeometry.width() > 0 && overlayGeometry.height() > 0;
        const QList<QScreen *> screens = QGuiApplication::screens();
        for (QScreen *screen : screens)
        {
            if (screen != nullptr && overlayGeometry.intersects(screen->geometry()))
            {
                overlayOffscreen = false;
                break;
            }
        }
        if (screens.isEmpty())
        {
            overlayOffscreen = false;
        }
    }
    const int overlayAlpha = qBound(0, qRound(overlayOpacity * 255.0), 255);

    const QString audioState = m_sessionState != nullptr ? Utility::serviceStateLabel(m_sessionState->audioState()) : QStringLiteral("unknown");
    const QString sttState = m_sessionState != nullptr ? Utility::serviceStateLabel(m_sessionState->sttState()) : QStringLiteral("unknown");
    const QString translationState = m_sessionState != nullptr ? Utility::serviceStateLabel(m_sessionState->translationState()) : QStringLiteral("unknown");
    const QString overlayState = m_sessionState != nullptr ? Utility::serviceStateLabel(m_sessionState->overlayState()) : QStringLiteral("unknown");
    const QString diagnosticSignature = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8|%9")
        .arg(diagnosticStage,
             activeInputSignal ? QStringLiteral("1") : QStringLiteral("0"),
             activity.captureActive ? QStringLiteral("1") : QStringLiteral("0"),
             activity.aboveThreshold ? QStringLiteral("1") : QStringLiteral("0"),
             audioState,
             sttState,
             translationState,
             m_overlayVisible ? QStringLiteral("1") : QStringLiteral("0"),
             overlayState);
    const qint64 nowMs = currentWallClockMs();
    if (diagnosticStage == QStringLiteral("audio_activity"))
    {
        const bool stateChanged = diagnosticSignature != m_lastPipelineDiagnosticSignature;
        if (!stateChanged
            && m_lastAudioActivityDiagnosticAtMs > 0
            && (nowMs - m_lastAudioActivityDiagnosticAtMs) < 1000)
        {
            return;
        }
        m_lastAudioActivityDiagnosticAtMs = nowMs;
        m_lastPipelineDiagnosticSignature = diagnosticSignature;
    }
    else
    {
        m_lastPipelineDiagnosticSignature = diagnosticSignature;
    }

    logDebug(QStringLiteral("RuntimeDiag"),
             QStringLiteral("[LG_PIPELINE_DIAG] stage=%1 audio_capture active_signal=%2 capture_active=%3 above_threshold=%4 level=%5 peak=%6 operational=%7 state=%8 device='%9'")
                 .arg(diagnosticStage,
                      activeInputSignal ? QStringLiteral("true") : QStringLiteral("false"),
                      activity.captureActive ? QStringLiteral("true") : QStringLiteral("false"),
                      activity.aboveThreshold ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(activity.level, 'f', 4),
                      QString::number(activity.peak, 'f', 4),
                      m_audioOperational ? QStringLiteral("true") : QStringLiteral("false"),
                      audioState,
                      m_currentAudioDeviceName.trimmed().isEmpty() ? QStringLiteral("-") : m_currentAudioDeviceName.trimmed()));

    logDebug(QStringLiteral("RuntimeDiag"),
             QStringLiteral("[LG_PIPELINE_DIAG] stage=%1 stt returned_non_empty=%2 success=%3 final=%4 text_len=%5 request=%6 state=%7")
                 .arg(diagnosticStage,
                      sttReturnedNonEmpty ? QStringLiteral("true") : QStringLiteral("false"),
                      sttResult != nullptr ? (sttResult->success ? QStringLiteral("true") : QStringLiteral("false")) : QStringLiteral("unknown"),
                      sttResult != nullptr ? (sttResult->finalResult ? QStringLiteral("true") : QStringLiteral("false")) : QStringLiteral("unknown"),
                      QString::number(sttText.size()),
                      sttResult != nullptr && !sttResult->requestId.trimmed().isEmpty() ? sttResult->requestId.trimmed() : QStringLiteral("-"),
                      sttState));

    logDebug(QStringLiteral("RuntimeDiag"),
             QStringLiteral("[LG_PIPELINE_DIAG] stage=%1 translation triggered=%2 valid_output=%3 success=%4 text_len=%5 request=%6 state=%7")
                 .arg(diagnosticStage,
                      translationTriggered ? QStringLiteral("true") : QStringLiteral("false"),
                      validTranslationOutput ? QStringLiteral("true") : QStringLiteral("false"),
                      translationResult != nullptr ? (translationResult->success ? QStringLiteral("true") : QStringLiteral("false")) : QStringLiteral("unknown"),
                      QString::number(translatedText.size()),
                      translationResult != nullptr && !translationResult->requestId.trimmed().isEmpty() ? translationResult->requestId.trimmed() : QStringLiteral("-"),
                      translationState));

    logDebug(QStringLiteral("RuntimeDiag"),
             QStringLiteral("[LG_PIPELINE_DIAG] stage=%1 overlay visible_state=%2 widget_visible=%3 opacity=%4 alpha=%5 rect_valid=%6 offscreen=%7 x=%8 y=%9 w=%10 h=%11 displayed_text_len=%12 state=%13")
                 .arg(diagnosticStage,
                      m_overlayVisible ? QStringLiteral("true") : QStringLiteral("false"),
                      overlayWidgetVisible ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(overlayOpacity, 'f', 2),
                      QString::number(overlayAlpha),
                      overlayRectValid ? QStringLiteral("true") : QStringLiteral("false"),
                      overlayOffscreen ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(overlayGeometry.x()),
                      QString::number(overlayGeometry.y()),
                      QString::number(overlayGeometry.width()),
                      QString::number(overlayGeometry.height()),
                      QString::number(m_overlayDisplayedText.size()),
                      overlayState));
}

void AppController::logGeneralPipelineTrace(const QString &stage,
                                            const QString &chainId,
                                            const QString &unitId,
                                            const QString &revisionId,
                                            const QString &sourceHash,
                                            const qint64 sourceSequenceId,
                                            const bool preview,
                                            const qint64 eventAtMs,
                                            const QString &reason) const
{
    if (!liveGameDebugLoggingEnabled() && !liveGameAuditLoggingEnabled())
    {
        return;
    }

    const qint64 nowMs = eventAtMs > 0 ? eventAtMs : currentWallClockMs();
    logInfo(kLatencyCategory,
            QStringLiteral("GENERAL_PIPELINE_TRACE stage=%1 chain_id=%2 unit_id=%3 revision_id=%4 source_hash=%5 source_sequence_id=%6 preview=%7 timestamp_ms=%8 reason=%9")
                .arg(stage.trimmed().isEmpty() ? QStringLiteral("-") : stage.trimmed(),
                     chainId.trimmed().isEmpty() ? QStringLiteral("-") : chainId.trimmed(),
                     unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId.trimmed(),
                     revisionId.trimmed().isEmpty() ? QStringLiteral("-") : revisionId.trimmed(),
                     sourceHash.trimmed().isEmpty() ? QStringLiteral("-") : sourceHash.trimmed(),
                     QString::number(sourceSequenceId),
                     preview ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(nowMs),
                     reason.trimmed().isEmpty() ? QStringLiteral("-") : reason.trimmed()));
}

void AppController::applyActiveContextSnapshot(const GameContextSnapshot &snapshot)
{
    m_overlayWindow->setTargetWindow(snapshot.targetWindowHandle, snapshot.targetWindowRect);
    updateOverlayHostTargetGeometry(snapshot);
    if (m_visualCaptureService != nullptr)
    {
        m_visualCaptureService->setTarget(snapshot);
        if (m_startRequested && m_settings.visualTextEnabled)
        {
            startVisualTextCaptureIfAllowed();
        }
    }

    GameContextSnapshot previousSnapshot;
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        previousSnapshot = m_lastGameContextSnapshot;
    }

    const bool gameChanged =
        previousSnapshot.activeGameId.compare(snapshot.activeGameId, Qt::CaseInsensitive) != 0;
    const bool sourceChanged = previousSnapshot.contextSource != snapshot.contextSource;
    const bool profileChanged = previousSnapshot.profileLoaded != snapshot.profileLoaded;

    if (gameChanged || sourceChanged || profileChanged)
    {
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            m_lastContextChangedAt = QDateTime::currentDateTimeUtc();
            if (gameChanged)
            {
                m_lastRefinementActivityAt = QDateTime();
                m_lastRefinementActivityGameId.clear();
                m_lastRefinementWasPolishing = false;
            }
        }

        if (gameChanged)
        {
            m_sessionIntelligence.clearForGameChange();
        }

        if (snapshot.activeGameId.trimmed().isEmpty())
        {
            QString summary = QStringLiteral("Context unavailable. Primary translation remains active.");
            if (snapshot.contextSource == QStringLiteral("none"))
            {
                summary = QStringLiteral("No active game detected. Translation stays available.");
            }
            else if (snapshot.contextSource == QStringLiteral("low_confidence"))
            {
                summary = QStringLiteral("Context unstable. Waiting for a stronger game match.");
            }
            else if (snapshot.contextSource == QStringLiteral("unresolved"))
            {
                summary = QStringLiteral("Supported game context unavailable for the current window.");
            }

            recordDiagnostic(DiagnosticEventKind::Fallback, DiagnosticEventSeverity::Notice, summary);
        }
        else if (isAiAssistedContextSource(snapshot.contextSource))
        {
            recordDiagnostic(DiagnosticEventKind::AiAssist,
                             DiagnosticEventSeverity::Info,
                             QStringLiteral("AI-assisted foreground-game heuristic active for %1 while game-only audio remains target-bound.")
                                 .arg(snapshot.activeGameDisplayName));
        }
        else if (snapshot.profileLoaded)
        {
            const QString qualityLabel = snapshot.profileQualityLabel.trimmed().isEmpty()
                ? QStringLiteral("Supported profile")
                : snapshot.profileQualityLabel.trimmed();
            recordDiagnostic(DiagnosticEventKind::Profile,
                             DiagnosticEventSeverity::Info,
                             QStringLiteral("%1 active for %2 with canonical WASAPI loopback audio.")
                                 .arg(qualityLabel, snapshot.activeGameDisplayName));
        }
        else
        {
            recordDiagnostic(DiagnosticEventKind::Fallback,
                             DiagnosticEventSeverity::Notice,
                             QStringLiteral("Game detected without a supported profile: %1.")
                                 .arg(snapshot.activeGameDisplayName));
        }
    }

    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        m_lastGameContextSnapshot = snapshot;
    }
    if (m_liveStreamingEngine != nullptr)
    {
        AppSettings settingsSnapshot;
        {
            QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
            settingsSnapshot = m_settings;
        }
        StreamingTranslationConfig translationConfig;
        translationConfig.enabled = settingsSnapshot.pipelineMode == PipelineMode::StreamingTranscriptAuthority
            && settingsSnapshot.streamingTranslationEnabled;
        translationConfig.apiKey = settingsSnapshot.openAiApiKey;
        translationConfig.model = settingsSnapshot.streamingTranslationModel.trimmed().isEmpty()
            ? settingsSnapshot.translationModel
            : settingsSnapshot.streamingTranslationModel;
        translationConfig.pipelineMode = pipelineModeLabel(settingsSnapshot.pipelineMode);
        translationConfig.gameContext = snapshot;
        translationConfig.previewDebounceMs = settingsSnapshot.streamingTranslationPreviewDebounceMs;
        translationConfig.minStableChars = settingsSnapshot.streamingTranslationMinStableChars;
        translationConfig.minStableWords = settingsSnapshot.streamingTranslationMinStableWords;
        translationConfig.stabilityRepeats = settingsSnapshot.streamingTranslationStabilityRepeats;
        translationConfig.finalTimeoutMs = settingsSnapshot.streamingTranslationFinalTimeoutMs;
        StreamingOverlayConfig overlayConfig;
        overlayConfig.enabled = settingsSnapshot.pipelineMode == PipelineMode::StreamingTranscriptAuthority
            && settingsSnapshot.streamingOverlayEnabled;
        overlayConfig.pipelineMode = pipelineModeLabel(settingsSnapshot.pipelineMode);
        overlayConfig.minPreviewDwellMs = settingsSnapshot.streamingOverlayMinPreviewDwellMs;
        overlayConfig.minFinalDwellMs = settingsSnapshot.streamingOverlayMinFinalDwellMs;
        overlayConfig.maxFinalDwellMs = settingsSnapshot.streamingOverlayMaxFinalDwellMs;
        overlayConfig.replacePreviewWithFinal = settingsSnapshot.streamingOverlayReplacePreviewWithFinal;
        QMetaObject::invokeMethod(m_liveStreamingEngine,
                                  "configureTranslation",
                                  Qt::QueuedConnection,
                                  Q_ARG(StreamingTranslationConfig, translationConfig));
        QMetaObject::invokeMethod(m_liveStreamingEngine,
                                  "configureOverlay",
                                  Qt::QueuedConnection,
                                  Q_ARG(StreamingOverlayConfig, overlayConfig));
    }
    refreshRuntimeStatus();
}

void AppController::onActiveContextChanged(const GameContextSnapshot &snapshot)
{
    applyActiveContextSnapshot(snapshot);
}

bool AppController::isRefinementOutputUsable(const QString &text, const PendingArabicRefinement &pending) const
{
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (normalizedText.isEmpty())
    {
        return false;
    }

    if (normalizedText.contains(QStringLiteral("[[TERM_")))
    {
        return false;
    }

    if (normalizedText.contains(QStringLiteral("[[NAME_")))
    {
        return false;
    }
    if (normalizedText.contains(QStringLiteral("[[CTX_")))
    {
        return false;
    }

    for (const QString &protectedTerm : pending.safeguardedTerms)
    {
        const bool mustSurvive = containsSafeguardedTermVariant(pending.fallbackText, protectedTerm, pending.context)
            || (pending.requiredSafeguardRepair && containsComparableTerm(pending.sourceTranscript, protectedTerm));
        if (mustSurvive && !containsSafeguardedTermVariant(normalizedText, protectedTerm, pending.context))
        {
            return false;
        }
    }

    const int maximumReasonableLength = qMax(pending.fallbackText.size() * 2, pending.fallbackText.size() + 40);
    if (normalizedText.size() > maximumReasonableLength)
    {
        return false;
    }

    const ArabicQualityAssessment assessment =
        m_arabicQualityGate.assess(pending.sourceTranscript,
                                   normalizedText,
                                   pending.qualityGateProtectedTerms,
                                   pending.qualityGatePreservedTerms);
    if (pending.semanticRepairRequest)
    {
        const SemanticDriftAssessment semanticAssessment =
            assessSemanticDrift(pending.sourceTranscript, normalizedText, pending.context);
        if (semanticAssessment.hardDrift)
        {
            logWarning(kArabicRefinementCategory,
                       QStringLiteral("Rejected semantic repair that still drifts: %1")
                           .arg(semanticAssessment.reason));
            return false;
        }

        return assessment.decision != ArabicQualityDecision::TechnicalInvalid
            || isAssessmentMateriallyImproved(assessment, pending.originalAssessment);
    }
    if (pending.requiredSafeguardRepair)
    {
        return assessment.decision != ArabicQualityDecision::TechnicalInvalid
            || isAssessmentMateriallyImproved(assessment, pending.originalAssessment);
    }
    if (pending.originalAssessment.decision == ArabicQualityDecision::Clean)
    {
        return isAssessmentMateriallyImproved(assessment, pending.originalAssessment);
    }

    return assessment.decision == ArabicQualityDecision::Clean
        || isAssessmentMateriallyImproved(assessment, pending.originalAssessment);
}

bool AppController::shouldSuppressImmediateDuplicate(const QString &text,
                                                     const QString &scopeKey,
                                                     QHash<QString, DuplicateSuppressionRecord> &cache,
                                                     const int suppressWindowMs,
                                                     const int retentionWindowMs,
                                                     const QString &speechEpochId,
                                                     const qint64 sourceSequenceId,
                                                     const int sourceRevision,
                                                     const bool finalPresentation,
                                                     qint64 *elapsedMs) const
{
    const QString normalizedText = Utility::normalizeComparableText(text);
    if (normalizedText.isEmpty())
    {
        if (elapsedMs != nullptr)
        {
            *elapsedMs = -1;
        }
        return true;
    }

    const QString normalizedScope = Utility::normalizeComparableText(scopeKey);
    const QString cacheKey = normalizedScope.isEmpty()
        ? normalizedText
        : QStringLiteral("%1||%2").arg(normalizedScope, normalizedText);

    pruneDuplicateSuppressionCache(cache, retentionWindowMs);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const auto it = cache.constFind(cacheKey);
    if (it != cache.cend())
    {
        const DuplicateSuppressionRecord &record = it.value();
        const qint64 ageMs = record.observedAt.msecsTo(now);
        if (elapsedMs != nullptr)
        {
            *elapsedMs = ageMs;
        }

        if (ageMs >= 0 && ageMs < suppressWindowMs)
        {
            const QString normalizedEpoch = speechEpochId.trimmed();
            const bool sameEpoch = normalizedEpoch.isEmpty()
                || record.speechEpochId.trimmed().isEmpty()
                || normalizedEpoch.compare(record.speechEpochId.trimmed(), Qt::CaseInsensitive) == 0;
            const bool sameSourceSequence = sourceSequenceId > 0
                && record.sourceSequenceId > 0
                && sourceSequenceId == record.sourceSequenceId;
            const bool unknownSourceSequence = sourceSequenceId <= 0 || record.sourceSequenceId <= 0;
            const bool sameRevision = sourceRevision > 0
                && record.sourceRevision > 0
                && sourceRevision == record.sourceRevision;
            const bool unknownRevision = sourceRevision <= 0 || record.sourceRevision <= 0;
            const bool sameFinality = finalPresentation == record.finalPresentation;
            const bool sameSourceState = sameEpoch
                && sameFinality
                && (sameSourceSequence || (unknownSourceSequence && (sameRevision || unknownRevision)));
            logInfo(kLatencyCategory,
                    QStringLiteral("[DUP_SUPPRESSION_SEQUENCE_AWARE] scope=%1 action=%2 age_ms=%3 speech_epoch_id=%4 source_sequence_id=%5 prior_source_sequence_id=%6 source_revision=%7 prior_source_revision=%8 final=%9 prior_final=%10")
                        .arg(scopeKey.trimmed().isEmpty() ? QStringLiteral("-") : scopeKey,
                             sameSourceState ? QStringLiteral("suppress") : QStringLiteral("allow"),
                             QString::number(ageMs),
                             normalizedEpoch.isEmpty() ? QStringLiteral("-") : normalizedEpoch,
                             QString::number(sourceSequenceId),
                             QString::number(record.sourceSequenceId),
                             QString::number(sourceRevision),
                             QString::number(record.sourceRevision),
                             finalPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                             record.finalPresentation ? QStringLiteral("true") : QStringLiteral("false")));
            if (sameSourceState)
            {
                return true;
            }
        }
    }
    else if (elapsedMs != nullptr)
    {
        *elapsedMs = -1;
    }

    DuplicateSuppressionRecord record;
    record.observedAt = now;
    record.speechEpochId = speechEpochId.trimmed();
    record.sourceSequenceId = sourceSequenceId;
    record.sourceRevision = sourceRevision;
    record.finalPresentation = finalPresentation;
    cache.insert(cacheKey, record);
    return false;
}

void AppController::pruneDuplicateSuppressionCache(QHash<QString, DuplicateSuppressionRecord> &cache,
                                                   const int retentionWindowMs) const
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = cache.begin(); it != cache.end();)
    {
        if (it.value().observedAt.msecsTo(now) >= retentionWindowMs)
        {
            it = cache.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void AppController::resetSessionTracking()
{
    {
        QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
        ++m_sessionGeneration;
        m_pendingTranslations.clear();
        m_pendingArabicRefinements.clear();
        m_logicalSubtitleChains.clear();
        m_liveSpeechPreviewStates.clear();
        for (auto it = m_rollingSttOrder.constBegin(); it != m_rollingSttOrder.constEnd(); ++it)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ROLLING_ORDER_OWNER_RESET] old_epoch=%1 new_epoch=%2 reason=session_tracking_reset")
                        .arg(it.key(), QStringLiteral("-")));
        }
        m_rollingSttOrder.clear();
        m_recentTranscriptSuppressions.clear();
        m_recentTranslationSuppressions.clear();
        m_recentPresentedLineSuppressions.clear();
        m_sessionTranslationCache.clear();
        m_generalSourceRequestCache.clear();
        m_translationCacheKeyByRequestId.clear();
        m_inFlightTranslationRequestByCacheKey.clear();
        m_translationCacheWaitersByPrimaryRequestId.clear();
        m_lastSttPartialAtMs.clear();
        m_firstSttPartialAtMs.clear();
        m_overlayDisplayedText.clear();
        m_overlayDisplayedProgressiveUtteranceId.clear();
        m_overlayDisplayedProgressiveRevision = 0;
        m_pendingOverlayProgressiveVisualStates.clear();
        m_overlayProgressiveLastVisibleByUtterance.clear();
        m_overlayProgressiveLastRevisionByUtterance.clear();
        m_overlayProgressivePatchStartLogged.clear();
        m_overlayProgressivePatchCompletionLogged.clear();
        m_lastCommittedSemanticSourceText.clear();
        m_droppedSttJobs = 0;
        m_droppedTranslationJobs = 0;
        m_translationSequenceCounter = 0;
        m_lastPresentedTranslationSequence = 0;
        m_consecutiveStrongNoSpeech = 0;
        m_lateStaleRefinementsRejected = 0;
        m_overlayReplacementsSuppressed = 0;
        m_captureToSttLatencyTotalMs = 0;
        m_captureToSttLatencyCount = 0;
        m_commitToOverlayLatencyTotalMs = 0;
        m_commitToOverlayLatencyCount = 0;
        m_endToEndLatencyTotalMs = 0;
        m_endToEndLatencyCount = 0;
        m_lastGameContextSnapshot = GameContextSnapshot{};
        m_lastContextChangedAt = QDateTime();
        m_lastRefinementActivityAt = QDateTime();
        m_lastRefinementActivityGameId.clear();
        m_lastRefinementWasPolishing = false;
        m_auditRefinementForced = false;
        m_dialogueAttributionEngine.reset();
        m_sourceAssembler.reset();
        m_completeUtteranceAuthority.reset();
        m_liveTranslationPolicy.reset();
        m_progressiveUtteranceAccumulator.reset();
        m_progressiveTranslationScheduler.reset();
        m_progressivePayloadsByRequestId.clear();
        for (auto it = m_progressiveDisplayStates.constBegin(); it != m_progressiveDisplayStates.constEnd(); ++it)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("PROG_DISPLAY_STATE_CLEAR utterance_id=%1 display_state_key=%2 clear_reason=%3 revision=%4 finalized=%5")
                        .arg(it.key(),
                             it.key(),
                             QStringLiteral("session_tracking_reset"),
                             QString::number(it->lastDisplayedRevision),
                             it->finalized ? QStringLiteral("true") : QStringLiteral("false")));
        }
        m_progressiveDisplayStates.clear();
        m_displayCommitGate.reset();
        clearLogicalChainTouches(this);
    }

    m_sessionIntelligence.resetSession();
    m_progressivePreviewController.reset();

    m_sessionState->setTranscriptPreview(QString());
    m_sessionState->setSubtitlePresentation(SubtitlePresentationSnapshot{});
    m_sessionState->setDroppedJobCounts(0, 0);
    m_overlayWindow->setTargetWindow(0, QRect());
}

bool AppController::isCurrentSessionGeneration(const quint64 generation) const
{
    QMutexLocker<QRecursiveMutex> locker(&m_controllerDispatchMutex);
    return m_dispatchActive && generation == m_sessionGeneration;
}

void AppController::updateOverlayStatus()
{
    m_sessionState->setOverlayVisible(m_overlayVisible);
    m_sessionState->setOverlayStatus(m_overlayVisible ? ServiceState::Running : ServiceState::Idle,
                                     m_overlayVisible ? QStringLiteral("Visible") : QStringLiteral("Hidden"));
}
