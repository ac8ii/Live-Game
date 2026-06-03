#include "audio/speech_segmenter.h"

#include <QtMath>
#include <QDateTime>
#include <QUuid>
#include <QTimer>
#include <QJsonObject>

#include <cmath>

#include "audio/audio_frontend_analyzer.h"
#include "audio/voice_focused_audio_preprocessor.h"
#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

namespace
{

constexpr int kMinimumPreRollMs = 280;
constexpr int kTrailingSpeechPadMs = 70;
constexpr int kFinalSilenceHardFloorMs = 260;
constexpr int kFinalSilenceTargetMinMs = 260;
constexpr int kFinalSilenceTargetMaxMs = 520;
constexpr int kContinuationGraceMs = 120;
constexpr int kMinimumFinalVoiceMs = 360;
constexpr int kMinimumFinalSegmentMs = 820;
constexpr int kLongFinalMinimumVoiceMs = 900;
constexpr int kForcedFinalMinimumVoiceMs = 650;
constexpr int kReliableInterimMinimumSegmentMs = 620;
constexpr int kReliableInterimMinimumVoiceMs = 360;
constexpr int kReliableInterimGrowthMs = 360;
constexpr int kReliableInterimVoiceGrowthMs = 220;
constexpr int kMaximumInterimSegmentsPerChain = 2;
constexpr int kExtendedOnsetHistoryMs = 1000;
constexpr int kExtendedOnsetWeakBackfillMs = 120;
constexpr int kExtendedOnsetCandidateLeadMs = 120;
constexpr int kOnsetCandidateMinimumFrames = 2;
constexpr int kOnsetMediumMinimumMs = 60;
constexpr int kBackfillAnalysisFrameMs = 20;
constexpr int kBackfillQuietLeadMs = 40;
constexpr int kAdaptiveRecentSegmentWindowSize = 5;
constexpr int kAdaptiveTrailingSilenceMinimumMs = 260;
constexpr int kAdaptiveInterimMinimumSegmentFloorMs = 360;
constexpr int kAdaptiveInterimMinimumVoiceFloorMs = 220;
constexpr int kContinuousRingBufferMs = 15000;
constexpr int kRollingWindowMs = 3200;
constexpr int kRollingCadenceMs = 1000;
constexpr int kRollingStartupCadenceMs = 650;
constexpr int kRollingMinimumWindowMs = 850;
constexpr int kRollingMinimumFreshVoiceMs = 180;
constexpr int kRollingMinimumVoiceMs = 320;
constexpr int kRollingFinalizationSilenceMs = 620;
constexpr int kRollingSoftPauseFinalizationExtensionMs = 180;
constexpr int kRollingDuplicateMinimumSamples = 128;
constexpr int kRollingFinalContextMaxMs = 12000;
constexpr int kRollingFinalLeadInBackfillMs = 260;
constexpr int kRollingFinalBackfillTargetMs = 600;
constexpr int kRollingFinalBackfillHardCapMs = 900;
constexpr int kVoiceEstimateFrameMs = 20;
constexpr double kAdaptiveNormalMultiplier = 1.00;
constexpr double kAdaptiveMultiplierMinimum = 0.80;
constexpr double kAdaptiveMultiplierMaximum = 1.10;
constexpr int kAdaptiveNoiseWindowCount = 60;
constexpr double kAdaptiveNoiseFloorDefault = 0.0015;
constexpr double kAdaptiveNoiseFloorMinimum = 0.0005;
constexpr double kAdaptiveNoiseFloorMaximum = 0.0045;
constexpr double kAdaptiveContinueThresholdMinimum = 0.0045;
constexpr double kAdaptiveStartThresholdMinimum = 0.0075;
constexpr double kAdaptiveContinueNoiseMultiplier = 3.0;
constexpr double kAdaptiveStartNoiseMultiplier = 4.2;
constexpr double kAdaptiveStartContinueMultiplier = 1.45;
constexpr double kDetectionPeakAssistFactor = 0.35;
constexpr double kDetectionPeakAssistMinimum = 0.018;
constexpr double kCandidateOnsetStartThresholdFactor = 0.70;
constexpr double kOnsetMediumStartRatio = 0.85;
constexpr double kMinimumFinalVoiceRatio = 0.18;
constexpr double kMinimumLongFinalVoiceRatio = 0.14;
constexpr double kMinimumForcedFinalVoiceRatio = 0.10;
constexpr double kMinimumInterimVoiceRatio = 0.30;
constexpr int kSttMinimumWindowMs = 700;
constexpr int kSttMinimumVoiceMs = 260;
constexpr int kShortFinalRescueMinimumWindowMs = 400;
constexpr int kShortFinalRescueMinimumVoiceMs = 180;
constexpr double kShortFinalRescueMinimumSpeechScore = 0.62;
constexpr double kLowEnergyRescueMinimumSpeechScore = 0.68;
constexpr double kSttMinimumRms = 0.0035;
constexpr double kSttMinimumPeak = 0.014;
constexpr double kRollingSoftPauseThresholdRatio = 0.72;
constexpr qint64 kSegmenterDiagnosticIntervalMs = 4000;
constexpr qint64 kSegmenterSubThresholdStarvationMs = 8000;
constexpr qint64 kAudioFlowDiagnosticIntervalMs = 500;
constexpr qint64 kContinuousSpeechFailureThresholdMs = 5000;
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

int effectivePreRollMs(const AppSettings &settings)
{
    return qMax(settings.preRollMs, kMinimumPreRollMs);
}

double effectiveVoiceStartThreshold(const AppSettings &settings)
{
    const double continueThreshold = qMax(0.0065, settings.voiceContinueThreshold);
    return qMax(continueThreshold, settings.voiceStartThreshold);
}

double effectiveVoiceContinueThreshold(const AppSettings &settings)
{
    return qMin(effectiveVoiceStartThreshold(settings),
                qMax(0.0065, settings.voiceContinueThreshold));
}

int relaxedMinSegmentMs(const AppSettings &settings)
{
    return settings.minSegmentMs;
}

int relaxedMinSpeechMs(const AppSettings &settings)
{
    return settings.minSpeechMs;
}

double clampedAdaptiveMultiplier(const double multiplier)
{
    return qBound(kAdaptiveMultiplierMinimum, multiplier, kAdaptiveMultiplierMaximum);
}

int scaledThreshold(const int baseValue, const double multiplier, const int minimumValue)
{
    return qMax(minimumValue, qRound(static_cast<double>(baseValue) * clampedAdaptiveMultiplier(multiplier)));
}

int samplesForMs(const int sampleRate, const int milliseconds)
{
    return qMax(0, (sampleRate * milliseconds) / 1000);
}

int effectiveRollingWindowMs(const AppSettings &settings)
{
    return qBound(1400, settings.rollingWindowMs, 3600);
}

int effectiveRollingCadenceMs(const AppSettings &settings)
{
    return qBound(500, settings.rollingInterimCadenceMs, 2400);
}

int effectiveRollingStartupCadenceMs(const AppSettings &settings)
{
    return qBound(350, settings.rollingStartupCadenceMs, 1500);
}

int effectiveRollingFinalSilenceMs(const AppSettings &settings)
{
    return qBound(850, settings.rollingFinalSilenceMs, 1500);
}

int effectiveRollingSoftPauseExtensionMs(const AppSettings &settings)
{
    return qBound(250, settings.rollingSoftPauseExtensionMs, 900);
}

int effectiveRollingMinimumVoiceMs(const AppSettings &settings)
{
    return qBound(180, settings.rollingMinimumVoiceMs, 900);
}

int effectiveRollingOverlapMs(const AppSettings &settings)
{
    const int windowMs = effectiveRollingWindowMs(settings);
    return qBound(250, 350, qMax(250, qMin(450, windowMs / 2)));
}

int effectiveRollingHardRolloverMs(const AppSettings &settings)
{
    const int windowMs = effectiveRollingWindowMs(settings);
    return qBound(2600, qMax(2600, windowMs + 800), 3600);
}

double candidateOnsetThreshold(const double startThreshold, const double continueThreshold)
{
    return qMax(continueThreshold, startThreshold * kCandidateOnsetStartThresholdFactor);
}

int effectiveTrailingSilenceMs(const AppSettings &settings,
                               const int totalDurationMs,
                               const int voiceMs,
                               const double adaptiveMultiplier,
                               const int interimCount)
{
    Q_UNUSED(totalDurationMs);
    Q_UNUSED(voiceMs);
    Q_UNUSED(adaptiveMultiplier);
    Q_UNUSED(interimCount);

    const int targetMs = qBound(kFinalSilenceTargetMinMs,
                                settings.trailingSilenceMs,
                                kFinalSilenceTargetMaxMs);
    return qMax(kFinalSilenceHardFloorMs, targetMs);
}

} // namespace

SpeechSegmenter::SpeechSegmenter(QObject *parent)
    : QObject(parent)
    , m_preRollBuffer(4096)
{
    m_finalGraceTimer = new QTimer(this);
    m_finalGraceTimer->setSingleShot(true);
    connect(m_finalGraceTimer, &QTimer::timeout, this, &SpeechSegmenter::handleFinalGraceTimeout);
}

void SpeechSegmenter::applySettings(const AppSettings &settings)
{
    m_settings = settings;
    const int targetSampleRate = m_currentSampleRate > 0 ? m_currentSampleRate : 48000;
    const int preRollSamples = qMax(1, targetSampleRate * effectivePreRollMs(m_settings) / 1000);
    m_preRollBuffer.setCapacity(preRollSamples);
    configureOnsetHistoryBuffer(targetSampleRate);
    if (m_continuousRingBuffer.capacity() <= 0)
    {
        configureContinuousRingBuffer(targetSampleRate);
    }
    logInfo(kLatencyCategory,
            QStringLiteral("SEGMENTER_EFFECTIVE_SETTINGS requested_rolling_final_silence_ms=%1 effective_rolling_final_silence_ms=%2 requested_rolling_soft_pause_extension_ms=%3 effective_rolling_soft_pause_extension_ms=%4 kSttMinimumWindowMs=%5 short_rescue_minimum_window_ms=%6 short_rescue_minimum_voice_ms=%7 short_rescue_minimum_speech_score=%8 low_energy_rescue_minimum_speech_score=%9 requested_rolling_minimum_voice_ms=%10 effective_rolling_minimum_voice_ms=%11")
                .arg(QString::number(settings.rollingFinalSilenceMs),
                     QString::number(effectiveRollingFinalSilenceMs(m_settings)),
                     QString::number(settings.rollingSoftPauseExtensionMs),
                     QString::number(effectiveRollingSoftPauseExtensionMs(m_settings)),
                     QString::number(kSttMinimumWindowMs),
                     QString::number(kShortFinalRescueMinimumWindowMs),
                     QString::number(kShortFinalRescueMinimumVoiceMs),
                     QString::number(kShortFinalRescueMinimumSpeechScore, 'f', 2),
                     QString::number(kLowEnergyRescueMinimumSpeechScore, 'f', 2),
                     QString::number(settings.rollingMinimumVoiceMs),
                     QString::number(effectiveRollingMinimumVoiceMs(m_settings))));
    PipelineDiagnostics::logEvent(QStringLiteral("SEGMENTER_EFFECTIVE_SETTINGS"),
                                  {
                                      {QStringLiteral("requested_rolling_final_silence_ms"), settings.rollingFinalSilenceMs},
                                      {QStringLiteral("effective_rolling_final_silence_ms"), effectiveRollingFinalSilenceMs(m_settings)},
                                      {QStringLiteral("requested_rolling_soft_pause_extension_ms"), settings.rollingSoftPauseExtensionMs},
                                      {QStringLiteral("effective_rolling_soft_pause_extension_ms"), effectiveRollingSoftPauseExtensionMs(m_settings)},
                                      {QStringLiteral("kSttMinimumWindowMs"), kSttMinimumWindowMs},
                                      {QStringLiteral("short_rescue_minimum_window_ms"), kShortFinalRescueMinimumWindowMs},
                                      {QStringLiteral("short_rescue_minimum_voice_ms"), kShortFinalRescueMinimumVoiceMs},
                                      {QStringLiteral("short_rescue_minimum_speech_score"), kShortFinalRescueMinimumSpeechScore},
                                      {QStringLiteral("low_energy_rescue_minimum_speech_score"), kLowEnergyRescueMinimumSpeechScore},
                                      {QStringLiteral("requested_rolling_minimum_voice_ms"), settings.rollingMinimumVoiceMs},
                                      {QStringLiteral("effective_rolling_minimum_voice_ms"), effectiveRollingMinimumVoiceMs(m_settings)}
                                  });
}

void SpeechSegmenter::setExtendedOnsetBackfillEnabled(const bool enabled)
{
    if (m_extendedOnsetBackfillEnabled == enabled)
    {
        return;
    }

    m_extendedOnsetBackfillEnabled = enabled;
    m_onsetHistoryBuffer.clear();
    resetOnsetCandidate();
    configureOnsetHistoryBuffer(m_currentSampleRate > 0 ? m_currentSampleRate : 48000);
}

void SpeechSegmenter::setGeneralModeFrontendDiagnosticsEnabled(const bool enabled)
{
    if (m_generalModeFrontendDiagnosticsEnabled == enabled)
    {
        return;
    }

    m_generalModeFrontendDiagnosticsEnabled = enabled;
    m_lastGeneralModeGateDiagnosticAtMs = 0;
}

void SpeechSegmenter::resetDiagnosticState()
{
    m_lastDiagnosticState = InputDiagnosticState::Unknown;
    m_firstChunkAtMs = 0;
    m_lastChunkAtMs = 0;
    m_idleBelowThresholdSinceMs = 0;
    m_lastIdleDiagnosticAtMs = 0;
    m_lastEmptyChunkDiagnosticAtMs = 0;
    m_lastAudioInDiagnosticAtMs = 0;
    m_lastApproachDiagnosticAtMs = 0;
    m_lastGeneralModeGateDiagnosticAtMs = 0;
    m_hasOpenedSegmentSinceReset = false;
    m_hasApproachedThresholdSinceReset = false;
    m_subThresholdStarvationReported = false;
    m_peakIdleRms = 0.0;
}

void SpeechSegmenter::configureOnsetHistoryBuffer(const int sampleRate)
{
    const int capacity = m_extendedOnsetBackfillEnabled && sampleRate > 0
        ? samplesForMs(sampleRate, kExtendedOnsetHistoryMs)
        : 0;
    if (m_onsetHistoryBuffer.capacity() != capacity)
    {
        m_onsetHistoryBuffer.setCapacity(capacity);
    }
}

void SpeechSegmenter::resetOnsetCandidate()
{
    m_candidateOnsetSample = -1;
    m_candidateOnsetMs = 0;
    m_candidateOnsetFrames = 0;
    m_candidateOnsetPeakLevel = 0.0;
}

void SpeechSegmenter::updateOnsetCandidate(const qint64 chunkStartSample,
                                           const int chunkDurationMs,
                                           const double detectionLevel,
                                           const double onsetThreshold)
{
    if (!m_extendedOnsetBackfillEnabled || detectionLevel < onsetThreshold)
    {
        resetOnsetCandidate();
        return;
    }

    if (m_candidateOnsetSample < 0)
    {
        m_candidateOnsetSample = chunkStartSample;
        m_candidateOnsetMs = 0;
        m_candidateOnsetFrames = 0;
        m_candidateOnsetPeakLevel = 0.0;
    }

    m_candidateOnsetMs += qMax(1, chunkDurationMs);
    ++m_candidateOnsetFrames;
    m_candidateOnsetPeakLevel = qMax(m_candidateOnsetPeakLevel, detectionLevel);
}

SpeechSegmenter::OnsetConfidence SpeechSegmenter::onsetConfidence(const double startThreshold) const
{
    if (m_candidateOnsetSample < 0
        || m_candidateOnsetFrames < kOnsetCandidateMinimumFrames
        || m_candidateOnsetMs < kOnsetMediumMinimumMs
        || startThreshold <= 0.0)
    {
        return OnsetConfidence::Weak;
    }

    const double startRatio = m_candidateOnsetPeakLevel / startThreshold;
    if (startRatio >= kOnsetMediumStartRatio)
    {
        return OnsetConfidence::Medium;
    }

    return OnsetConfidence::Weak;
}

int SpeechSegmenter::onsetBackfillSamples(const int sampleRate,
                                          const qint64 chunkStartSample,
                                          const double startThreshold) const
{
    if (!m_extendedOnsetBackfillEnabled || sampleRate <= 0)
    {
        return 0;
    }

    const int maximumSamples = samplesForMs(sampleRate, kExtendedOnsetWeakBackfillMs);
    const OnsetConfidence confidence = onsetConfidence(startThreshold);
    int desiredSamples = 0;

    if (confidence == OnsetConfidence::Medium || confidence == OnsetConfidence::Strong)
    {
        desiredSamples = samplesForMs(sampleRate, kExtendedOnsetWeakBackfillMs);
    }

    if (m_candidateOnsetSample >= 0 && chunkStartSample >= m_candidateOnsetSample)
    {
        const qint64 leadSamples = samplesForMs(sampleRate, kExtendedOnsetCandidateLeadMs);
        const qint64 targetStartSample = qMax<qint64>(0, m_candidateOnsetSample - leadSamples);
        const qint64 candidateBackfillSamples = qMax<qint64>(0, chunkStartSample - targetStartSample);
        desiredSamples = qMin(desiredSamples,
                              static_cast<int>(qMin<qint64>(candidateBackfillSamples, maximumSamples)));
    }

    return qBound(0, desiredSamples, maximumSamples);
}

QVector<float> SpeechSegmenter::trimQuietBackfill(const QVector<float> &samples,
                                                  const int sampleRate,
                                                  const double quietThreshold) const
{
    if (samples.isEmpty() || sampleRate <= 0 || quietThreshold <= 0.0)
    {
        return samples;
    }

    const int frameSamples = qMax(1, samplesForMs(sampleRate, kBackfillAnalysisFrameMs));
    for (int sampleIndex = 0; sampleIndex < samples.size(); sampleIndex += frameSamples)
    {
        const QVector<float> frame = samples.mid(sampleIndex, qMin(frameSamples, samples.size() - sampleIndex));
        const double frameRms = calculateRms(frame);
        const double frameDetection = calculateDetectionLevel(frame, frameRms);
        if (frameDetection >= quietThreshold)
        {
            const int leadSamples = samplesForMs(sampleRate, kBackfillQuietLeadMs);
            return samples.mid(qMax(0, sampleIndex - leadSamples));
        }
    }

    return {};
}

void SpeechSegmenter::maybeLogIdleDiagnostics(const AudioChunk &chunk,
                                              const double detectionLevel,
                                              const double startThreshold,
                                              const double continueThreshold,
                                              const qint64 nowMs)
{
    if (m_active)
    {
        m_idleBelowThresholdSinceMs = 0;
        m_peakIdleRms = 0.0;
        m_lastDiagnosticState = InputDiagnosticState::Unknown;
        return;
    }

    const bool approachingStart = detectionLevel >= continueThreshold && detectionLevel < startThreshold;
    const qint64 flowStartMs = m_firstChunkAtMs > 0 ? m_firstChunkAtMs : nowMs;
    const qint64 flowDurationMs = qMax<qint64>(0, nowMs - flowStartMs);

    m_idleBelowThresholdSinceMs = flowStartMs;
    m_peakIdleRms = qMax(m_peakIdleRms, detectionLevel);

    if (approachingStart)
    {
        m_hasApproachedThresholdSinceReset = true;
        if (m_lastDiagnosticState != InputDiagnosticState::ThresholdApproach
            || m_lastApproachDiagnosticAtMs <= 0
            || (nowMs - m_lastApproachDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs)
        {
            m_lastApproachDiagnosticAtMs = nowMs;
            m_lastDiagnosticState = InputDiagnosticState::ThresholdApproach;
            logDebug(kLatencyCategory,
                     QStringLiteral("SEGMENTER_THRESHOLD_APPROACH seq=%1 device=%2 rms=%3 start_threshold=%4 continue_threshold=%5 idle_ms=%6 active=0")
                         .arg(chunk.sequence)
                         .arg(m_currentDeviceName)
                         .arg(detectionLevel, 0, 'f', 4)
                         .arg(startThreshold, 0, 'f', 4)
                         .arg(continueThreshold, 0, 'f', 4)
                         .arg(flowDurationMs));
        }
    }
    else if (m_lastDiagnosticState != InputDiagnosticState::IdleBelowThreshold
             || m_lastIdleDiagnosticAtMs <= 0
             || (nowMs - m_lastIdleDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs)
    {
        m_lastIdleDiagnosticAtMs = nowMs;
        m_lastDiagnosticState = InputDiagnosticState::IdleBelowThreshold;
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENTER_IDLE_BELOW_THRESHOLD seq=%1 device=%2 rms=%3 start_threshold=%4 active=0 idle_ms=%5")
                     .arg(chunk.sequence)
                     .arg(m_currentDeviceName)
                     .arg(detectionLevel, 0, 'f', 4)
                     .arg(startThreshold, 0, 'f', 4)
                     .arg(flowDurationMs));
    }

    if (!m_hasOpenedSegmentSinceReset
        && !m_subThresholdStarvationReported
        && flowDurationMs >= kSegmenterSubThresholdStarvationMs)
    {
        m_subThresholdStarvationReported = true;
        const bool weakSpeechLike = m_hasApproachedThresholdSinceReset
            || (m_peakIdleRms >= continueThreshold * 0.92 && m_peakIdleRms < startThreshold);
        if (weakSpeechLike)
        {
            logWarning(kLatencyCategory,
                       QStringLiteral("SEGMENTER_WEAK_AUDIO_RESCUE_ARMED device=%1 flow_ms=%2 peak_idle_rms=%3 start_threshold=%4 continue_threshold=%5 action=diagnostic_prompt_volume_check")
                           .arg(m_currentDeviceName)
                           .arg(flowDurationMs)
                           .arg(m_peakIdleRms, 0, 'f', 4)
                           .arg(startThreshold, 0, 'f', 4)
                           .arg(continueThreshold, 0, 'f', 4));
        }
        else
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("SEGMENTER_WEAK_AUDIO_RESCUE_REJECTED_NOISE device=%1 flow_ms=%2 peak_idle_rms=%3 start_threshold=%4 continue_threshold=%5")
                        .arg(m_currentDeviceName)
                        .arg(flowDurationMs)
                        .arg(m_peakIdleRms, 0, 'f', 4)
                        .arg(startThreshold, 0, 'f', 4)
                        .arg(continueThreshold, 0, 'f', 4));
        }
        logWarning(kLatencyCategory,
                   QStringLiteral("SEGMENTER_STARVED_SUB_THRESHOLD device=%1 flow_ms=%2 peak_idle_rms=%3 start_threshold=%4 continue_threshold=%5 approached_threshold=%6")
                       .arg(m_currentDeviceName)
                       .arg(flowDurationMs)
                       .arg(m_peakIdleRms, 0, 'f', 4)
                       .arg(startThreshold, 0, 'f', 4)
                       .arg(continueThreshold, 0, 'f', 4)
                       .arg(m_hasApproachedThresholdSinceReset ? 1 : 0));
    }
}

bool SpeechSegmenter::processRollingAudioChunk(const AudioChunk &chunk)
{
    const qint64 nowMs = currentWallClockMs();
    if (chunk.samples.isEmpty() || chunk.sampleRate <= 0)
    {
        if (m_lastEmptyChunkDiagnosticAtMs <= 0
            || (nowMs - m_lastEmptyChunkDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs)
        {
            m_lastEmptyChunkDiagnosticAtMs = nowMs;
            logDebug(kLatencyCategory,
                     QStringLiteral("ROLLING_CHUNK_EMPTY seq=%1 device=%2 sample_rate=%3")
                         .arg(chunk.sequence)
                         .arg(m_currentDeviceName)
                         .arg(chunk.sampleRate));
        }
        return true;
    }

    if (m_currentSampleRate != chunk.sampleRate || m_continuousRingBuffer.capacity() <= 0)
    {
        m_currentSampleRate = chunk.sampleRate;
        configureContinuousRingBuffer(chunk.sampleRate);
        m_totalInputSamples = 0;
        m_captureBaseWallClockMs = 0;
        m_lastRollingDispatchEndSample = 0;
        m_lastRollingDispatchStartSample = 0;
        m_lastRollingDispatchedSequenceId = 0;
        m_rollingSpeechStartSample = -1;
        m_currentRollingWindowStartSample = -1;
        m_lastVoicedSampleIndex = -1;
        m_lastVoicedAtMs = 0;
        m_voiceMsSinceLastRollingDispatch = 0;
        m_rollingSpeechActive = false;
        m_rollingFinalizationEmitted = false;
        m_activeLogicalSegmentId.clear();
        logInfo(kLatencyCategory,
                QStringLiteral("ROLLING_CAPTURE_FORMAT sample_rate=%1 ring_ms=%2 window_ms=%3 cadence_ms=%4")
                    .arg(chunk.sampleRate)
                    .arg(kContinuousRingBufferMs)
                    .arg(effectiveRollingWindowMs(m_settings))
                    .arg(effectiveRollingCadenceMs(m_settings)));
    }

    const int chunkDurationMs = qMax(1, static_cast<int>((chunk.samples.size() * 1000LL) / chunk.sampleRate));
    recordAudioFlow(chunk, nowMs);
    const qint64 chunkStartSample = m_continuousRingBuffer.appendTimestamped(chunk.samples);
    const qint64 chunkEndSample = chunkStartSample + chunk.samples.size();
    PipelineDiagnostics::logEvent(QStringLiteral("audio_capture_frame"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(chunk.sequence)},
                                      {QStringLiteral("duration_ms"), chunkDurationMs},
                                      {QStringLiteral("audio_ms"), chunkDurationMs},
                                      {QStringLiteral("reason"), chunk.isSilent ? QStringLiteral("silent") : QStringLiteral("captured")}
                                  });
    m_totalInputSamples = m_continuousRingBuffer.totalSamplesWritten();
    if (m_captureBaseWallClockMs <= 0)
    {
        m_captureBaseWallClockMs = nowMs - chunkDurationMs;
    }

    const AudioFrontendAnalysis chunkAnalysis = AudioFrontendAnalyzer::analyze(chunk.samples, chunk.sampleRate);
    const double rms = calculateRms(chunk.samples);
    const double detectionLevel = calculateDetectionLevel(chunk.samples, rms);
    const double peak = calculatePeakAbs(chunk.samples);
    updateAdaptiveNoiseFloor(detectionLevel, chunkAnalysis);
    const double startThreshold = adaptiveVoiceStartThreshold();
    const double continueThreshold = adaptiveVoiceContinueThreshold();
    publishAudioActivity(detectionLevel, continueThreshold, peak > 0.00001 || rms > 0.00001);

    if (m_firstChunkAtMs <= 0)
    {
        m_firstChunkAtMs = nowMs;
        logDebug(kLatencyCategory,
                 QStringLiteral("ROLLING_INPUT_FLOW device=%1 sample_rate=%2 start_threshold=%3 continue_threshold=%4")
                     .arg(m_currentDeviceName)
                     .arg(chunk.sampleRate)
                     .arg(startThreshold, 0, 'f', 4)
                     .arg(continueThreshold, 0, 'f', 4));
    }
    m_lastChunkAtMs = nowMs;

    const bool rawThresholdVoiced = detectionLevel >= (m_rollingSpeechActive ? continueThreshold : startThreshold);
    const bool speechFeatureVoiced = chunkAnalysis.speechPresenceScore >= (m_rollingSpeechActive ? 0.34 : 0.48)
        && detectionLevel >= continueThreshold * (m_rollingSpeechActive ? 0.58 : 0.72);
    const bool loudBroadbandNoise = chunkAnalysis.noiseRisk == NoiseRisk::High
        && chunkAnalysis.speechPresenceScore < 0.24
        && chunkAnalysis.speechBandEnergyRatio < 0.26
        && chunkAnalysis.highFrequencyNoiseRatio > 0.24;
    const bool voiced = (rawThresholdVoiced || speechFeatureVoiced) && !(loudBroadbandNoise && !m_rollingSpeechActive);
    if (loudBroadbandNoise || speechFeatureVoiced || chunkAnalysis.noiseRisk != NoiseRisk::Low)
    {
        QJsonObject fields = AudioFrontendAnalyzer::toJson(chunkAnalysis);
        fields.insert(QStringLiteral("sequence_id"), QString::number(chunk.sequence));
        fields.insert(QStringLiteral("duration_ms"), chunkDurationMs);
        fields.insert(QStringLiteral("audio_ms"), chunkDurationMs);
        fields.insert(QStringLiteral("reason"), voiced ? QStringLiteral("speech_evidence") : QStringLiteral("noise_rejected"));
        fields.insert(QStringLiteral("raw_threshold_voiced"), rawThresholdVoiced);
        fields.insert(QStringLiteral("speech_feature_voiced"), speechFeatureVoiced);
        fields.insert(QStringLiteral("loud_broadband_noise"), loudBroadbandNoise);
        PipelineDiagnostics::logEvent(QStringLiteral("vad_noise_decision"), fields);
    }
    if (voiced)
    {
        if (!m_rollingSpeechActive)
        {
            m_rollingSpeechActive = true;
            m_rollingFinalizationEmitted = false;
            m_currentRollingChainWindowsDispatched = 0;
            m_activeLogicalSegmentId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            m_lastRollingDispatchEndSample = 0;
            m_lastRollingDispatchStartSample = 0;
            m_lastRollingDispatchedSequenceId = 0;
            m_rollingSpeechStartSample = qMax(m_continuousRingBuffer.oldestSampleIndex(),
                                              chunkStartSample - samplesForMs(chunk.sampleRate, kRollingFinalLeadInBackfillMs));
            m_currentRollingWindowStartSample = m_rollingSpeechStartSample;
            m_voiceMsSinceLastRollingDispatch = 0;
            logDebug(kLatencyCategory,
                      QStringLiteral("SEGMENT_OPEN mode=rolling chain=%1 sample=%2 context_start_sample=%3 threshold=%4 detection=%5")
                          .arg(m_activeLogicalSegmentId)
                          .arg(chunkStartSample)
                          .arg(m_rollingSpeechStartSample)
                          .arg(startThreshold, 0, 'f', 4)
                          .arg(detectionLevel, 0, 'f', 4));
            logInfo(kLatencyCategory,
                    QStringLiteral("[SEGMENT_EVENT] event_type=start duration_ms=0 voice_ms=0 silence_gap_ms=0 reason=rolling_threshold_cross chain=%1 source_id=%2")
                        .arg(m_activeLogicalSegmentId,
                             chunk.sourceId.trimmed().isEmpty() ? QStringLiteral("unknown") : chunk.sourceId.trimmed()));
            PipelineDiagnostics::logEvent(QStringLiteral("vad_speech_start"),
                                          {
                                              {QStringLiteral("sequence_id"), QString::number(chunk.sequence)},
                                              {QStringLiteral("parent_sequence_id"), 0},
                                              {QStringLiteral("reason"), QStringLiteral("threshold_cross")}
                                          });
            PipelineDiagnostics::logEvent(QStringLiteral("SpeechStarted"),
                                          {
                                              {QStringLiteral("stage"), QStringLiteral("SpeechStarted")},
                                              {QStringLiteral("segmentSeq"), QString::number(m_windowSequence + 1)},
                                              {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                              {QStringLiteral("durationMs"), 0},
                                              {QStringLiteral("inputBytes"), chunk.samples.size()},
                                              {QStringLiteral("outputBytes"), 0},
                                              {QStringLiteral("success"), true},
                                              {QStringLiteral("reason"), QStringLiteral("threshold_cross")}
                                          });
            PipelineDiagnostics::logEvent(QStringLiteral("segment_open"),
                                          {
                                              {QStringLiteral("sequence_id"), QString::number(m_windowSequence + 1)},
                                              {QStringLiteral("parent_sequence_id"), 0},
                                              {QStringLiteral("reason"), QStringLiteral("rolling_speech_start")}
                                          });
        }
        m_lastVoicedSampleIndex = chunkEndSample;
        m_lastVoicedAtMs = nowMs;
        m_voiceMsSinceLastRollingDispatch += chunkDurationMs;
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENT_APPEND mode=rolling chain=%1 seq=%2 voice_ms_since_dispatch=%3 chunk_ms=%4 detection=%5")
                     .arg(m_activeLogicalSegmentId)
                     .arg(chunk.sequence)
                     .arg(m_voiceMsSinceLastRollingDispatch)
                     .arg(chunkDurationMs)
                     .arg(detectionLevel, 0, 'f', 4));
        const qint64 chainAgeMs = m_rollingSpeechStartSample >= 0
            ? ((chunkEndSample - m_rollingSpeechStartSample) * 1000LL) / m_currentSampleRate
            : 0;
        if (chainAgeMs > 0 && (chainAgeMs % 1000) < chunkDurationMs)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("[SEGMENT_EVENT] event_type=extend duration_ms=%1 voice_ms=%2 silence_gap_ms=0 reason=rolling_voice_continues chain=%3")
                         .arg(chainAgeMs)
                         .arg(m_voiceMsSinceLastRollingDispatch)
                         .arg(m_activeLogicalSegmentId));
        }
        if (chainAgeMs >= kContinuousSpeechFailureThresholdMs
            && m_currentRollingChainWindowsDispatched <= 0
            && (m_lastContinuousSpeechFailureAtMs <= 0 || (nowMs - m_lastContinuousSpeechFailureAtMs) >= kContinuousSpeechFailureThresholdMs))
        {
            m_lastContinuousSpeechFailureAtMs = nowMs;
            logWarning(kLatencyCategory,
                       QStringLiteral("[CONTINUOUS_SPEECH_FAILURE] chain=%1 speech_ms=%2 reason=no_segment_emitted_after_threshold")
                           .arg(m_activeLogicalSegmentId)
                           .arg(chainAgeMs));
        }
    }
    else if (!m_rollingSpeechActive)
    {
        maybeLogIdleDiagnostics(chunk, detectionLevel, startThreshold, continueThreshold, nowMs);
    }

    maybeEmitRollingWindow(chunkStartSample, chunkEndSample, nowMs, detectionLevel, continueThreshold);
    maybeEmitFinalizationWindow(chunkEndSample, nowMs, detectionLevel, continueThreshold);
    return true;
}

void SpeechSegmenter::configureContinuousRingBuffer(const int sampleRate)
{
    m_continuousRingBuffer.setCapacityMs(sampleRate, kContinuousRingBufferMs);
}

void SpeechSegmenter::maybeEmitRollingWindow(const qint64,
                                             const qint64 chunkEndSample,
                                             const qint64,
                                             const double,
                                             const double)
{
    if (!m_rollingSpeechActive || m_currentSampleRate <= 0)
    {
        return;
    }

    const qint64 oldest = m_continuousRingBuffer.oldestSampleIndex();
    const qint64 newest = m_continuousRingBuffer.newestSampleIndex();
    const qint64 windowSamples = samplesForMs(m_currentSampleRate, effectiveRollingWindowMs(m_settings));
    const qint64 overlapSamples = samplesForMs(m_currentSampleRate, effectiveRollingOverlapMs(m_settings));
    qint64 windowStart = qMax(oldest, chunkEndSample - windowSamples);
    if (m_lastRollingDispatchEndSample > 0)
    {
        const qint64 overlapStart = qMax(oldest, m_lastRollingDispatchEndSample - overlapSamples);
        const qint64 targetStart = qMax(oldest, chunkEndSample - windowSamples);
        windowStart = qMax(overlapStart, targetStart);
    }
    const qint64 cadenceSamples = samplesForMs(
        m_currentSampleRate,
        m_lastRollingDispatchEndSample <= 0
            ? effectiveRollingStartupCadenceMs(m_settings)
            : effectiveRollingCadenceMs(m_settings));
    const qint64 openSegmentStart = m_lastRollingDispatchEndSample > 0
        ? m_lastRollingDispatchEndSample
        : qMax<qint64>(0, m_rollingSpeechStartSample);
    const qint64 chainSpeechStart = qMax<qint64>(0, m_rollingSpeechStartSample);
    const qint64 currentWindowStart = m_currentRollingWindowStartSample >= 0
        ? qMax(oldest, m_currentRollingWindowStartSample)
        : chainSpeechStart;
    const qint64 hardRolloverSamples = samplesForMs(m_currentSampleRate, effectiveRollingHardRolloverMs(m_settings));
    const bool hardRolloverDue = hardRolloverSamples > 0
        && m_lastRollingDispatchEndSample > 0
        && currentWindowStart >= 0
        && (chunkEndSample - currentWindowStart) >= hardRolloverSamples;
    if (hardRolloverDue)
    {
        windowStart = qMax(oldest, currentWindowStart - overlapSamples);
    }
    const qint64 windowDurationMs = ((chunkEndSample - windowStart) * 1000LL) / m_currentSampleRate;
    if (chunkEndSample > newest || windowDurationMs < kRollingMinimumWindowMs)
    {
        ++m_rollingWindowsSkippedStale;
        return;
    }

    const qint64 samplesSinceLastDispatch = m_lastRollingDispatchEndSample > 0
        ? (chunkEndSample - m_lastRollingDispatchEndSample)
        : 0;
    if (m_lastRollingDispatchEndSample > 0
        && !hardRolloverDue
        && samplesSinceLastDispatch < cadenceSamples)
    {
        return;
    }
    if (m_lastRollingDispatchEndSample <= 0
        && m_lastVoicedSampleIndex > 0
        && (chunkEndSample - qMax<qint64>(0, m_lastVoicedSampleIndex - samplesForMs(m_currentSampleRate, m_voiceMsSinceLastRollingDispatch))) < cadenceSamples
        && !hardRolloverDue)
    {
        return;
    }

    if (m_voiceMsSinceLastRollingDispatch < kRollingMinimumFreshVoiceMs)
    {
        ++m_rollingWindowsSkippedDuplicate;
        return;
    }

    const QString reason = hardRolloverDue ? QStringLiteral("forced_rollover") : QStringLiteral("cadence");
    if (m_lastRollingDispatchEndSample > 0 && m_currentSampleRate > 0)
    {
        const qint64 gapMs = (samplesSinceLastDispatch * 1000LL) / m_currentSampleRate;
        if (gapMs > 1500)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ROLLING_STT_CADENCE_GAP] speech_epoch_id=%1 gap_ms=%2 root_cause=%3")
                        .arg(m_activeLogicalSegmentId,
                             QString::number(gapMs),
                             hardRolloverDue ? QStringLiteral("hard_rollover_interval") : QStringLiteral("cadence_interval")));
        }
        if (!hardRolloverDue)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[ROLLING_STT_CADENCE_FIX_APPLIED] reason=post_first_cadence_window policy=honor_rolling_interim_cadence_before_hard_rollover"));
        }
    }
    if (hardRolloverDue)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("segment_forced_rollover"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(m_windowSequence + 1)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(m_lastRollingDispatchedSequenceId)},
                                          {QStringLiteral("chain_start_sample"), QString::number(chainSpeechStart)},
                                          {QStringLiteral("chain_age_ms"), static_cast<int>(((chunkEndSample - chainSpeechStart) * 1000LL) / m_currentSampleRate)},
                                          {QStringLiteral("window_start_sample"), QString::number(currentWindowStart)},
                                          {QStringLiteral("window_age_ms"), static_cast<int>(((chunkEndSample - currentWindowStart) * 1000LL) / m_currentSampleRate)},
                                          {QStringLiteral("emitted_duration_ms"), static_cast<int>(((chunkEndSample - windowStart) * 1000LL) / m_currentSampleRate)},
                                          {QStringLiteral("overlap_ms"), static_cast<int>(qMax<qint64>(0, ((currentWindowStart - windowStart) * 1000LL) / m_currentSampleRate))},
                                          {QStringLiteral("duration_ms"), static_cast<int>(((chunkEndSample - openSegmentStart) * 1000LL) / m_currentSampleRate)},
                                          {QStringLiteral("audio_ms"), static_cast<int>(((chunkEndSample - windowStart) * 1000LL) / m_currentSampleRate)},
                                          {QStringLiteral("reason"), reason}
                                      });
    }
    if (emitRollingWindow(windowStart, chunkEndSample, false, reason))
    {
        m_lastRollingDispatchStartSample = windowStart;
        m_lastRollingDispatchEndSample = chunkEndSample;
        m_lastRollingDispatchedSequenceId = m_windowSequence;
        m_voiceMsSinceLastRollingDispatch = 0;
        ++m_currentRollingChainWindowsDispatched;
        if (hardRolloverDue)
        {
            m_currentRollingWindowStartSample = chunkEndSample;
        }
    }
}

void SpeechSegmenter::maybeEmitFinalizationWindow(const qint64 chunkEndSample,
                                                  const qint64 nowMs,
                                                  const double detectionLevel,
                                                  const double continueThreshold)
{
    const qint64 silenceMs = m_lastVoicedAtMs > 0 ? nowMs - m_lastVoicedAtMs : 0;
    if (!m_rollingSpeechActive
        || m_rollingFinalizationEmitted
        || m_currentSampleRate <= 0
        || m_lastVoicedAtMs <= 0
        || silenceMs < effectiveRollingFinalSilenceMs(m_settings))
    {
        return;
    }

    const bool softPauseContinuationLikely = continueThreshold > 0.0
        && detectionLevel >= (continueThreshold * kRollingSoftPauseThresholdRatio)
        && detectionLevel < continueThreshold;
    const qint64 maximumSilenceMs = effectiveRollingFinalSilenceMs(m_settings)
        + effectiveRollingSoftPauseExtensionMs(m_settings);
    if (softPauseContinuationLikely && silenceMs < maximumSilenceMs)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[SEGMENT_EVENT] event_type=extend duration_ms=%1 voice_ms=%2 silence_gap_ms=%3 reason=soft_pause_continuation chain=%4")
                     .arg(m_rollingSpeechStartSample >= 0 ? ((chunkEndSample - m_rollingSpeechStartSample) * 1000LL) / m_currentSampleRate : 0)
                     .arg(m_voiceMsSinceLastRollingDispatch)
                     .arg(silenceMs)
                     .arg(m_activeLogicalSegmentId));
        return;
    }

    const qint64 windowSamples = samplesForMs(m_currentSampleRate, effectiveRollingWindowMs(m_settings));
    const qint64 oldest = m_continuousRingBuffer.oldestSampleIndex();
    const qint64 boundedFinalContextStart = qMax(oldest, chunkEndSample - samplesForMs(m_currentSampleRate, kRollingFinalContextMaxMs));
    const qint64 chainContextStart = m_rollingSpeechStartSample >= 0
        ? qMax(oldest, m_rollingSpeechStartSample)
        : qMax(oldest, chunkEndSample - windowSamples);
    const qint64 originalWindowStart = qMin(qMax(oldest, chunkEndSample - windowSamples),
                                            qMax(boundedFinalContextStart, chainContextStart));
    const qint64 targetBackfillSamples = samplesForMs(m_currentSampleRate, kRollingFinalBackfillTargetMs);
    const qint64 hardCapBackfillSamples = samplesForMs(m_currentSampleRate, kRollingFinalBackfillHardCapMs);
    const qint64 earliestAllowedStart = qMax(boundedFinalContextStart, oldest);
    const qint64 requestedBackfillStart = qMax(earliestAllowedStart, originalWindowStart - targetBackfillSamples);
    const qint64 cappedBackfillStart = qMax(originalWindowStart - hardCapBackfillSamples, requestedBackfillStart);
    const qint64 windowStart = qMin(originalWindowStart, cappedBackfillStart);
    const int contextBackfillMs = static_cast<int>(
        qMax<qint64>(0, ((originalWindowStart - windowStart) * 1000LL) / m_currentSampleRate));
    const QString reason = softPauseContinuationLikely
        ? QStringLiteral("soft_pause_finalization")
        : QStringLiteral("silence_finalization");
    if (contextBackfillMs > 0)
    {
        const qint64 originalWindowMs = qMax<qint64>(1, ((chunkEndSample - originalWindowStart) * 1000LL) / m_currentSampleRate);
        const qint64 finalWindowMs = qMax<qint64>(1, ((chunkEndSample - windowStart) * 1000LL) / m_currentSampleRate);
        logInfo(kLatencyCategory,
                QStringLiteral("STT_CONTEXT_BACKFILL_APPLIED chain=%1 backfill_ms=%2 original_window_ms=%3 final_window_ms=%4 reason=%5")
                    .arg(m_activeLogicalSegmentId,
                         QString::number(contextBackfillMs),
                         QString::number(originalWindowMs),
                         QString::number(finalWindowMs),
                         reason));
    }
    if (emitRollingWindow(windowStart, chunkEndSample, true, reason, originalWindowStart, contextBackfillMs))
    {
        PipelineDiagnostics::logEvent(QStringLiteral("vad_speech_end"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(m_windowSequence)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(m_lastRollingDispatchedSequenceId)},
                                          {QStringLiteral("duration_ms"), static_cast<int>(silenceMs)},
                                          {QStringLiteral("reason"), reason}
                                      });
        ++m_rollingFinalizationWindows;
        m_rollingFinalizationEmitted = true;
        logInfo(kLatencyCategory,
                QStringLiteral("[SEGMENT_EVENT] event_type=end duration_ms=%1 voice_ms=%2 silence_gap_ms=%3 reason=%4 chain=%5")
                    .arg(m_rollingSpeechStartSample >= 0 ? ((chunkEndSample - m_rollingSpeechStartSample) * 1000LL) / m_currentSampleRate : 0)
                    .arg(m_voiceMsSinceLastRollingDispatch)
                    .arg(silenceMs)
                    .arg(reason,
                         m_activeLogicalSegmentId));
        m_rollingSpeechActive = false;
        m_voiceMsSinceLastRollingDispatch = 0;
        m_lastRollingDispatchEndSample = 0;
        m_lastRollingDispatchStartSample = 0;
        m_lastRollingDispatchedSequenceId = 0;
        m_rollingSpeechStartSample = -1;
        m_currentRollingWindowStartSample = -1;
        m_currentRollingChainWindowsDispatched = 0;
        m_lastVoicedSampleIndex = -1;
        m_lastVoicedAtMs = 0;
        m_activeLogicalSegmentId.clear();
    }
}

bool SpeechSegmenter::emitRollingWindow(const qint64 windowStartSample,
                                        const qint64 windowEndSample,
                                        const bool finalizationWindow,
                                        const QString &reason,
                                        const qint64 originalWindowStartSample,
                                        const int contextBackfillMs)
{
    if (m_currentSampleRate <= 0 || windowEndSample <= windowStartSample)
    {
        ++m_rollingWindowsSkippedStale;
        logDebug(kLatencyCategory,
                 QStringLiteral("[ROLLING_SEGMENT_SKIPPED_ACOUSTIC_ONLY] reason=invalid_sample_range start_sample=%1 end_sample=%2 sample_rate=%3 stale_skips=%4")
                     .arg(windowStartSample)
                     .arg(windowEndSample)
                     .arg(m_currentSampleRate)
                     .arg(m_rollingWindowsSkippedStale));
        return false;
    }

    QVector<float> windowSamples;
    if (!m_continuousRingBuffer.readSampleRange(windowStartSample, windowEndSample, &windowSamples)
        || windowSamples.size() < kRollingDuplicateMinimumSamples)
    {
        ++m_rollingWindowsSkippedStale;
        logDebug(kLatencyCategory,
                 QStringLiteral("ROLLING_WINDOW_SKIP reason=stale_or_missing start_sample=%1 end_sample=%2 oldest=%3 newest=%4 stale_skips=%5")
                     .arg(windowStartSample)
                     .arg(windowEndSample)
                     .arg(m_continuousRingBuffer.oldestSampleIndex())
                      .arg(m_continuousRingBuffer.newestSampleIndex())
                      .arg(m_rollingWindowsSkippedStale));
        logDebug(kLatencyCategory,
                 QStringLiteral("[ROLLING_SEGMENT_SKIPPED_ACOUSTIC_ONLY] reason=stale_or_too_short start_sample=%1 end_sample=%2 samples=%3 stale_skips=%4")
                     .arg(windowStartSample)
                     .arg(windowEndSample)
                     .arg(windowSamples.size())
                     .arg(m_rollingWindowsSkippedStale));
        return false;
    }

    const qint64 durationMs = qMax<qint64>(1, (static_cast<qint64>(windowSamples.size()) * 1000LL) / m_currentSampleRate);
    const double continueThreshold = adaptiveVoiceContinueThreshold();
    const int voiceMs = estimateVoiceMs(windowSamples, m_currentSampleRate, continueThreshold);
    const AudioFrontendAnalysis analysis = AudioFrontendAnalyzer::analyze(windowSamples, m_currentSampleRate);
    const bool pureSilenceLike = analysis.rmsLevel < (kSttMinimumRms * 0.45)
        && analysis.peakLevel < (kSttMinimumPeak * 0.45);
    const bool shortRescueCandidate = finalizationWindow
        && durationMs >= kShortFinalRescueMinimumWindowMs
        && durationMs < kSttMinimumWindowMs
        && voiceMs >= kShortFinalRescueMinimumVoiceMs
        && analysis.speechPresenceScore >= kShortFinalRescueMinimumSpeechScore
        && !pureSilenceLike
        && analysis.noiseRisk != NoiseRisk::High;
    if (durationMs < kSttMinimumWindowMs && !shortRescueCandidate)
    {
        ++m_rollingWindowsSkippedDuplicate;
        logDebug(kLatencyCategory,
                 QStringLiteral("[ROLLING_SEGMENT_SKIPPED_ACOUSTIC_ONLY] reason=duration_below_minimum chain=%1 duration_ms=%2 minimum_ms=%3 voice_ms=%4 speech_score=%5 rms=%6 peak=%7 was_short_rescue_candidate=%8 was_low_energy_rescue_candidate=0 final=%9 duplicate_skips=%10")
                     .arg(m_activeLogicalSegmentId)
                     .arg(durationMs)
                     .arg(kSttMinimumWindowMs)
                     .arg(voiceMs)
                     .arg(analysis.speechPresenceScore, 0, 'f', 3)
                     .arg(analysis.rmsLevel, 0, 'f', 5)
                     .arg(analysis.peakLevel, 0, 'f', 5)
                     .arg(shortRescueCandidate ? 1 : 0)
                     .arg(finalizationWindow ? 1 : 0)
                     .arg(m_rollingWindowsSkippedDuplicate));
        PipelineDiagnostics::logEvent(QStringLiteral("shortSpeechDropped"),
                                      {
                                          {QStringLiteral("reason"), QStringLiteral("duration_below_minimum")},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore},
                                          {QStringLiteral("rms"), analysis.rmsLevel},
                                          {QStringLiteral("peak"), analysis.peakLevel},
                                          {QStringLiteral("was_short_rescue_candidate"), shortRescueCandidate},
                                          {QStringLiteral("final"), finalizationWindow}
                                      });
        return false;
    }
    if (shortRescueCandidate)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("shortSpeechRescued chain=%1 duration_ms=%2 voice_ms=%3 speech_score=%4 rms=%5 peak=%6 reason=final_short_high_confidence_rescue")
                    .arg(m_activeLogicalSegmentId,
                         QString::number(durationMs),
                         QString::number(voiceMs),
                         QString::number(analysis.speechPresenceScore, 'f', 3),
                         QString::number(analysis.rmsLevel, 'f', 5),
                         QString::number(analysis.peakLevel, 'f', 5)));
        PipelineDiagnostics::logEvent(QStringLiteral("shortSpeechRescued"),
                                      {
                                          {QStringLiteral("reason"), QStringLiteral("final_short_high_confidence_rescue")},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore},
                                          {QStringLiteral("rms"), analysis.rmsLevel},
                                          {QStringLiteral("peak"), analysis.peakLevel}
                                      });
    }

    const int minimumUsableVoiceMs = finalizationWindow
        ? qMax(kSttMinimumVoiceMs, qMin(effectiveRollingMinimumVoiceMs(m_settings), 420))
        : effectiveRollingMinimumVoiceMs(m_settings);
    const bool lowVoiceRescueCandidate = finalizationWindow
        && voiceMs >= kShortFinalRescueMinimumVoiceMs
        && analysis.speechPresenceScore >= kShortFinalRescueMinimumSpeechScore
        && !pureSilenceLike
        && analysis.noiseRisk != NoiseRisk::High;
    if (voiceMs < minimumUsableVoiceMs && !shortRescueCandidate && !lowVoiceRescueCandidate)
    {
        ++m_rollingWindowsSkippedDuplicate;
        logDebug(kLatencyCategory,
                 QStringLiteral("ROLLING_WINDOW_SKIP reason=insufficient_voice chain=%1 voice_ms=%2 duplicate_skips=%3")
                      .arg(m_activeLogicalSegmentId)
                      .arg(voiceMs)
                      .arg(m_rollingWindowsSkippedDuplicate));
        logDebug(kLatencyCategory,
                 QStringLiteral("[SEGMENT_EVENT] event_type=drop duration_ms=%1 voice_ms=%2 silence_gap_ms=0 reason=rolling_insufficient_voice chain=%3")
                     .arg((windowEndSample - windowStartSample) * 1000LL / m_currentSampleRate)
                      .arg(voiceMs)
                      .arg(m_activeLogicalSegmentId));
        logDebug(kLatencyCategory,
                 QStringLiteral("[ROLLING_SEGMENT_SKIPPED_ACOUSTIC_ONLY] reason=voice_below_minimum chain=%1 duration_ms=%2 voice_ms=%3 minimum_voice_ms=%4 speech_score=%5 rms=%6 peak=%7 was_short_rescue_candidate=%8 was_low_energy_rescue_candidate=0 finalization=%9 duplicate_skips=%10")
                     .arg(m_activeLogicalSegmentId)
                     .arg(durationMs)
                     .arg(voiceMs)
                     .arg(minimumUsableVoiceMs)
                     .arg(analysis.speechPresenceScore, 0, 'f', 3)
                     .arg(analysis.rmsLevel, 0, 'f', 5)
                     .arg(analysis.peakLevel, 0, 'f', 5)
                     .arg(shortRescueCandidate ? 1 : 0)
                     .arg(finalizationWindow ? 1 : 0)
                     .arg(m_rollingWindowsSkippedDuplicate));
        PipelineDiagnostics::logEvent(QStringLiteral("shortSpeechDropped"),
                                      {
                                          {QStringLiteral("reason"), QStringLiteral("voice_below_minimum")},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore},
                                          {QStringLiteral("rms"), analysis.rmsLevel},
                                          {QStringLiteral("peak"), analysis.peakLevel},
                                          {QStringLiteral("was_short_rescue_candidate"), shortRescueCandidate},
                                          {QStringLiteral("final"), finalizationWindow}
                                      });
        return false;
    }
    if (lowVoiceRescueCandidate && voiceMs < minimumUsableVoiceMs)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("shortSpeechRescued chain=%1 duration_ms=%2 voice_ms=%3 minimum_voice_ms=%4 speech_score=%5 reason=final_low_voice_high_confidence_rescue")
                    .arg(m_activeLogicalSegmentId,
                         QString::number(durationMs),
                         QString::number(voiceMs),
                         QString::number(minimumUsableVoiceMs),
                         QString::number(analysis.speechPresenceScore, 'f', 3)));
        PipelineDiagnostics::logEvent(QStringLiteral("shortSpeechRescued"),
                                      {
                                          {QStringLiteral("reason"), QStringLiteral("final_low_voice_high_confidence_rescue")},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore}
                                      });
    }

    QString sttGateReason;
    const bool speechLikeForStt = isSpeechLikeForStt(analysis, static_cast<int>(durationMs), voiceMs, finalizationWindow, &sttGateReason);
    const bool finalLowEnergyRescue = finalizationWindow
        && sttGateReason == QStringLiteral("low_energy_before_stt")
        && analysis.speechPresenceScore >= kLowEnergyRescueMinimumSpeechScore
        && voiceMs >= kShortFinalRescueMinimumVoiceMs
        && analysis.noiseRisk != NoiseRisk::High;
    if (!speechLikeForStt && !shortRescueCandidate && !finalLowEnergyRescue)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[NOISE_DECISION_METADATA_ONLY] reason=%1 chain=%2 seq=%3 final=%4 duration_ms=%5 voice_ms=%6 rms=%7 peak=%8 speech_score=%9 voiced_ratio=%10 speech_band=%11 noise=%12 was_short_rescue_candidate=%13 was_low_energy_rescue_candidate=%14")
                    .arg(sttGateReason,
                         m_activeLogicalSegmentId,
                         QString::number(m_windowSequence + 1),
                         finalizationWindow ? QStringLiteral("1") : QStringLiteral("0"),
                         QString::number(durationMs),
                         QString::number(voiceMs),
                         QString::number(analysis.rmsLevel, 'f', 5),
                         QString::number(analysis.peakLevel, 'f', 5),
                         QString::number(analysis.speechPresenceScore, 'f', 3),
                         QString::number(analysis.voicedFrameRatio, 'f', 3),
                         QString::number(analysis.speechBandEnergyRatio, 'f', 3),
                         AudioFrontendAnalyzer::noiseRiskLabel(analysis.noiseRisk),
                         shortRescueCandidate ? QStringLiteral("1") : QStringLiteral("0"),
                         finalLowEnergyRescue ? QStringLiteral("1") : QStringLiteral("0")));
        PipelineDiagnostics::logEvent(QStringLiteral("lowEnergySpeechDropped"),
                                      {
                                          {QStringLiteral("reason"), sttGateReason},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore},
                                          {QStringLiteral("rms"), analysis.rmsLevel},
                                          {QStringLiteral("peak"), analysis.peakLevel},
                                          {QStringLiteral("was_short_rescue_candidate"), shortRescueCandidate},
                                          {QStringLiteral("was_low_energy_rescue_candidate"), finalLowEnergyRescue},
                                          {QStringLiteral("final"), finalizationWindow}
                                      });
        return false;
    }
    if (finalLowEnergyRescue)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("lowEnergySpeechRescued chain=%1 seq=%2 final=1 duration_ms=%3 voice_ms=%4 rms=%5 peak=%6 speech_score=%7 reason=final_low_energy_rescue")
                    .arg(m_activeLogicalSegmentId,
                         QString::number(m_windowSequence + 1),
                         QString::number(durationMs),
                         QString::number(voiceMs),
                         QString::number(analysis.rmsLevel, 'f', 5),
                         QString::number(analysis.peakLevel, 'f', 5),
                         QString::number(analysis.speechPresenceScore, 'f', 3)));
        PipelineDiagnostics::logEvent(QStringLiteral("lowEnergySpeechRescued"),
                                      {
                                          {QStringLiteral("reason"), QStringLiteral("final_low_energy_rescue")},
                                          {QStringLiteral("duration_ms"), static_cast<int>(durationMs)},
                                          {QStringLiteral("voice_ms"), voiceMs},
                                          {QStringLiteral("speech_score"), analysis.speechPresenceScore},
                                          {QStringLiteral("rms"), analysis.rmsLevel},
                                          {QStringLiteral("peak"), analysis.peakLevel}
                                      });
    }
    const bool shouldPrepareVoiceFocusedVariant = analysis.noiseRisk != NoiseRisk::Low
        || analysis.lowFrequencyNoiseRatio > 0.25
        || analysis.highFrequencyNoiseRatio > 0.18;
    const QVector<float> voiceFocusedSamples = shouldPrepareVoiceFocusedVariant
        ? VoiceFocusedAudioPreprocessor::process(windowSamples,
                                                 m_currentSampleRate,
                                                 AudioProcessingMode::VoiceFocused,
                                                 analysis)
        : QVector<float>{};
    const QVector<float> voiceFocusedLightSamples = shouldPrepareVoiceFocusedVariant
        ? VoiceFocusedAudioPreprocessor::process(windowSamples,
                                                 m_currentSampleRate,
                                                 AudioProcessingMode::VoiceFocusedLight,
                                                 analysis)
        : QVector<float>{};

    SpeechSegment segment;
    segment.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    segment.logicalSegmentId = m_activeLogicalSegmentId.trimmed().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
        : m_activeLogicalSegmentId;
    segment.segmentRevision = static_cast<int>(++m_windowSequence);
    segment.interim = !finalizationWindow;
    segment.rollingWindow = true;
    segment.finalizationWindow = finalizationWindow;
    segment.continuation = !finalizationWindow && m_lastRollingDispatchEndSample > 0;
    segment.hasOverlap = segment.continuation && windowStartSample < m_lastRollingDispatchEndSample;
    segment.previousWindowSequenceId = segment.continuation ? m_lastRollingDispatchedSequenceId : 0;
    segment.overlapMs = segment.hasOverlap
        ? static_cast<int>(qMax<qint64>(0, ((m_lastRollingDispatchEndSample - windowStartSample) * 1000LL) / m_currentSampleRate))
        : 0;
    segment.windowSequenceId = m_windowSequence;
    segment.windowStartSample = windowStartSample;
    segment.windowEndSample = windowEndSample;
    segment.windowStartMs = sampleIndexToWallClockMs(windowStartSample);
    segment.windowEndMs = sampleIndexToWallClockMs(windowEndSample);
    segment.originalWindowStartSample = originalWindowStartSample >= 0 ? originalWindowStartSample : windowStartSample;
    segment.originalWindowStartMs = sampleIndexToWallClockMs(segment.originalWindowStartSample);
    segment.contextBackfillMs = qMax(0, contextBackfillMs);
    segment.wavData = Utility::encodeWavFromMonoFloat(windowSamples, m_currentSampleRate);
    segment.audioAnalysis = analysis;
    if (!voiceFocusedSamples.isEmpty())
    {
        segment.voiceFocusedWavData = Utility::encodeWavFromMonoFloat(voiceFocusedSamples, m_currentSampleRate);
    }
    if (!voiceFocusedLightSamples.isEmpty())
    {
        segment.voiceFocusedLightWavData = Utility::encodeWavFromMonoFloat(voiceFocusedLightSamples, m_currentSampleRate);
    }
    segment.sampleRate = m_currentSampleRate;
    segment.channels = 1;
    segment.durationMs = durationMs;
    segment.voiceMs = voiceMs;
    segment.rms = calculateRms(windowSamples);
    segment.peak = calculatePeakAbs(windowSamples);
    segment.sourceDevice = m_currentDeviceName;
    segment.openedAtMs = segment.windowStartMs;
    segment.emittedAtMs = currentWallClockMs();
    segment.capturedAt = QDateTime::currentDateTimeUtc();

    ++m_rollingWindowsDispatched;
    emit segmentReady(segment);
    logInfo(kLatencyCategory,
            QStringLiteral("[ROLLING_STT_WINDOW_CREATED] speech_epoch_id=%1 window_sequence_id=%2 audio_window_ms=%3 active_speech=%4")
                .arg(segment.logicalSegmentId,
                     QString::number(segment.windowSequenceId),
                     QString::number(segment.durationMs),
                     m_rollingSpeechActive ? QStringLiteral("true") : QStringLiteral("false")));
    logInfo(kLatencyCategory,
            QStringLiteral("[ROLLING_SEGMENT_EMITTED] speech_epoch_id=%1 window_sequence_id=%2 finalization=%3 duration_ms=%4 voice_ms=%5 reason=%6")
                .arg(segment.logicalSegmentId,
                     QString::number(segment.windowSequenceId),
                     finalizationWindow ? QStringLiteral("1") : QStringLiteral("0"),
                     QString::number(segment.durationMs),
                     QString::number(segment.voiceMs),
                     reason));
    if (finalizationWindow)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[ROLLING_FINALIZATION_EMITTED] speech_epoch_id=%1 window_sequence_id=%2 duration_ms=%3 voice_ms=%4 reason=%5")
                    .arg(segment.logicalSegmentId,
                         QString::number(segment.windowSequenceId),
                         QString::number(segment.durationMs),
                         QString::number(segment.voiceMs),
                         reason));
    }
    logInfo(kLatencyCategory,
            QStringLiteral("[SEGMENT_EVENT] event_type=%1 duration_ms=%2 voice_ms=%3 silence_gap_ms=%4 reason=%5 chain=%6")
                .arg(finalizationWindow ? QStringLiteral("end") : QStringLiteral("extend"),
                     QString::number(segment.durationMs),
                     QString::number(segment.voiceMs),
                     finalizationWindow && m_lastVoicedAtMs > 0 ? QString::number(qMax<qint64>(0, segment.emittedAtMs - m_lastVoicedAtMs)) : QStringLiteral("0"),
                     reason,
                     segment.logicalSegmentId));
    QJsonObject noiseFields = AudioFrontendAnalyzer::toJson(segment.audioAnalysis);
    noiseFields.insert(QStringLiteral("sequence_id"), QString::number(segment.windowSequenceId));
    noiseFields.insert(QStringLiteral("parent_sequence_id"), QString::number(segment.previousWindowSequenceId));
    noiseFields.insert(QStringLiteral("duration_ms"), static_cast<int>(segment.durationMs));
    noiseFields.insert(QStringLiteral("audio_ms"), static_cast<int>(segment.durationMs));
    noiseFields.insert(QStringLiteral("reason"), reason);
    noiseFields.insert(QStringLiteral("has_voice_focused_variant"), !segment.voiceFocusedWavData.isEmpty());
    PipelineDiagnostics::logEvent(QStringLiteral("audio_noise_analysis"), noiseFields);
    PipelineDiagnostics::logEvent(QStringLiteral("segment_committed"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(segment.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(segment.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(segment.durationMs)},
                                      {QStringLiteral("audio_ms"), static_cast<int>(segment.durationMs)},
                                      {QStringLiteral("source_text_length"), 0},
                                      {QStringLiteral("queue_depth"), 0},
                                      {QStringLiteral("reason"), reason},
                                      {QStringLiteral("continuation"), segment.continuation},
                                      {QStringLiteral("has_overlap"), segment.hasOverlap},
                                      {QStringLiteral("overlap_ms"), segment.overlapMs},
                                      {QStringLiteral("noise_risk"), AudioFrontendAnalyzer::noiseRiskLabel(segment.audioAnalysis.noiseRisk)},
                                      {QStringLiteral("speech_presence_score"), segment.audioAnalysis.speechPresenceScore}
                                  });
    PipelineDiagnostics::logEvent(QStringLiteral("SpeechSegmentFinalized"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("SpeechSegmentFinalized")},
                                      {QStringLiteral("segmentSeq"), QString::number(segment.windowSequenceId)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(segment.durationMs)},
                                      {QStringLiteral("inputBytes"), segment.wavData.size()},
                                      {QStringLiteral("outputBytes"), segment.wavData.size()},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), reason}
                                  });

    logDebug(kLatencyCategory,
             QStringLiteral("ROLLING_WINDOW_DISPATCH chain=%1 seq=%2 rev=%3 finalization=%4 reason=%5 start_ms=%6 end_ms=%7 duration_ms=%8 voice_ms=%9 rms=%10 peak=%11 dispatched=%12 skipped_duplicate=%13 skipped_stale=%14")
                 .arg(segment.logicalSegmentId)
                 .arg(segment.windowSequenceId)
                 .arg(segment.segmentRevision)
                 .arg(finalizationWindow ? 1 : 0)
                 .arg(reason)
                 .arg(segment.windowStartMs)
                 .arg(segment.windowEndMs)
                 .arg(segment.durationMs)
                 .arg(segment.voiceMs)
                 .arg(segment.rms, 0, 'f', 5)
                 .arg(segment.peak, 0, 'f', 5)
                 .arg(m_rollingWindowsDispatched)
                 .arg(m_rollingWindowsSkippedDuplicate)
                 .arg(m_rollingWindowsSkippedStale));
    logInfo(kLatencyCategory,
            QStringLiteral("AUDIO_WINDOW_DISPATCH chain=%1 seq=%2 rev=%3 final=%4 duration_ms=%5 voice_ms=%6 voice_ratio=%7 rms=%8 peak=%9 model_stage=segmenter")
                .arg(segment.logicalSegmentId)
                .arg(segment.windowSequenceId)
                .arg(segment.segmentRevision)
                .arg(finalizationWindow ? 1 : 0)
                .arg(segment.durationMs)
                .arg(segment.voiceMs)
                .arg(segment.durationMs > 0 ? static_cast<double>(segment.voiceMs) / static_cast<double>(segment.durationMs) : 0.0, 0, 'f', 3)
                .arg(segment.rms, 0, 'f', 5)
                .arg(segment.peak, 0, 'f', 5));
    const QString classification = finalizationWindow
        ? QStringLiteral("final_chain_close")
        : QStringLiteral("interim_useful");
    logInfo(kLatencyCategory,
            QStringLiteral("STT_WINDOW_AUDIO_STATS window=%1 chain=%2 duration_ms=%3 rms=%4 peak=%5 voice_ms=%6 voice_ratio=%7 classification=%8 final=%9 action=dispatch")
                .arg(segment.windowSequenceId)
                .arg(segment.logicalSegmentId)
                .arg(segment.durationMs)
                .arg(segment.rms, 0, 'f', 5)
                .arg(segment.peak, 0, 'f', 5)
                .arg(segment.voiceMs)
                .arg(segment.durationMs > 0 ? static_cast<double>(segment.voiceMs) / static_cast<double>(segment.durationMs) : 0.0, 0, 'f', 3)
                .arg(classification)
                .arg(finalizationWindow ? 1 : 0));
    if (finalizationWindow)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENT_CLOSE mode=rolling chain=%1 seq=%2 rev=%3 reason=%4 duration_ms=%5 voice_ms=%6")
                     .arg(segment.logicalSegmentId)
                     .arg(segment.windowSequenceId)
                     .arg(segment.segmentRevision)
                     .arg(reason)
                     .arg(segment.durationMs)
                     .arg(segment.voiceMs));
    }
    return true;
}

int SpeechSegmenter::estimateVoiceMs(const QVector<float> &samples,
                                      const int sampleRate,
                                      const double continueThreshold) const
{
    if (samples.isEmpty() || sampleRate <= 0)
    {
        return 0;
    }

    const int frameSamples = qMax(1, samplesForMs(sampleRate, kVoiceEstimateFrameMs));
    int voicedSamples = 0;
    for (int offset = 0; offset < samples.size(); offset += frameSamples)
    {
        const int count = qMin(frameSamples, samples.size() - offset);
        double sumSquares = 0.0;
        double peak = 0.0;
        for (int index = 0; index < count; ++index)
        {
            const double sample = samples.at(offset + index);
            sumSquares += sample * sample;
            peak = qMax(peak, qAbs(sample));
        }
        const double rms = qSqrt(sumSquares / static_cast<double>(count));
        const double detection = peak >= kDetectionPeakAssistMinimum
            ? qMax(rms, peak * kDetectionPeakAssistFactor)
            : rms;
        if (detection >= continueThreshold)
        {
            voicedSamples += count;
        }
    }

    return static_cast<int>((static_cast<qint64>(voicedSamples) * 1000LL) / sampleRate);
}

qint64 SpeechSegmenter::sampleIndexToWallClockMs(const qint64 sampleIndex) const
{
    if (m_currentSampleRate <= 0 || m_captureBaseWallClockMs <= 0)
    {
        return currentWallClockMs();
    }

    return m_captureBaseWallClockMs + ((sampleIndex * 1000LL) / m_currentSampleRate);
}

void SpeechSegmenter::processAudioChunk(const AudioChunk &chunk)
{
    const qint64 audioInNowMs = currentWallClockMs();
    if (m_lastAudioInDiagnosticAtMs <= 0
        || (audioInNowMs - m_lastAudioInDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs)
    {
        m_lastAudioInDiagnosticAtMs = audioInNowMs;
        const double rms = calculateRms(chunk.samples);
        const double peak = calculatePeakAbs(chunk.samples);
        logDebug(kLatencyCategory,
                 QStringLiteral("AUDIO_IN frames=%1 sample_rate=%2 channels=%3 peak=%4 rms=%5 silent_flag=%6 seq=%7")
                     .arg(chunk.samples.size())
                     .arg(chunk.sampleRate)
                     .arg(chunk.channels)
                     .arg(peak, 0, 'f', 4)
                     .arg(rms, 0, 'f', 4)
                     .arg(chunk.isSilent ? 1 : 0)
                     .arg(chunk.sequence));
    }

    if (processRollingAudioChunk(chunk))
    {
        return;
    }

    if (chunk.samples.isEmpty() || chunk.sampleRate <= 0)
    {
        const qint64 nowMs = currentWallClockMs();
        if (m_lastEmptyChunkDiagnosticAtMs <= 0
            || (nowMs - m_lastEmptyChunkDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs)
        {
            m_lastEmptyChunkDiagnosticAtMs = nowMs;
            m_lastDiagnosticState = InputDiagnosticState::EmptyChunk;
            logDebug(kLatencyCategory,
                     QStringLiteral("SEGMENTER_CHUNK_EMPTY seq=%1 device=%2 sample_rate=%3 active=%4")
                         .arg(chunk.sequence)
                         .arg(m_currentDeviceName)
                         .arg(chunk.sampleRate)
                         .arg(m_active ? 1 : 0));
        }
        return;
    }

    const qint64 nowMs = currentWallClockMs();
    const bool firstInputChunk = m_firstChunkAtMs <= 0;
    if (firstInputChunk)
    {
        m_firstChunkAtMs = nowMs;
    }

    if (m_currentSampleRate != chunk.sampleRate)
    {
        emitSegment(EmissionReason::ForcedFlush);
        m_currentSampleRate = chunk.sampleRate;
        const int preRollSamples = qMax(1, chunk.sampleRate * effectivePreRollMs(m_settings) / 1000);
        m_preRollBuffer.setCapacity(preRollSamples);
        m_onsetHistoryBuffer.clear();
        resetOnsetCandidate();
        configureOnsetHistoryBuffer(chunk.sampleRate);
    }

    const qint64 chunkStartSample = m_totalInputSamples;
    m_totalInputSamples += chunk.samples.size();
    const double rms = calculateRms(chunk.samples);
    const double detectionLevel = calculateDetectionLevel(chunk.samples, rms);
    const double peak = calculatePeakAbs(chunk.samples);
    const int chunkDurationMs = qMax(1, static_cast<int>((chunk.samples.size() * 1000LL) / chunk.sampleRate));
    const AudioFrontendAnalysis chunkAnalysis = AudioFrontendAnalyzer::analyze(chunk.samples, chunk.sampleRate);
    updateAdaptiveNoiseFloor(detectionLevel, chunkAnalysis);
    const double startThreshold = adaptiveVoiceStartThreshold();
    const double continueThreshold = adaptiveVoiceContinueThreshold();
    publishAudioActivity(detectionLevel, continueThreshold, peak > 0.00001 || rms > 0.00001);
    if (m_lastChunkAtMs <= 0 || nowMs > m_lastChunkAtMs)
    {
        m_lastChunkAtMs = nowMs;
    }
    if (firstInputChunk)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENTER_INPUT_FLOW device=%1 sample_rate=%2 base_start=%3 base_continue=%4 effective_start=%5 effective_continue=%6")
                     .arg(m_currentDeviceName)
                     .arg(chunk.sampleRate)
                     .arg(startThreshold, 0, 'f', 4)
                     .arg(continueThreshold, 0, 'f', 4)
                     .arg(startThreshold, 0, 'f', 4)
                     .arg(continueThreshold, 0, 'f', 4));
    }

    if (!m_active)
    {
        if (m_extendedOnsetBackfillEnabled)
        {
            const double onsetThreshold = candidateOnsetThreshold(startThreshold, continueThreshold);
            updateOnsetCandidate(chunkStartSample, chunkDurationMs, detectionLevel, onsetThreshold);
        }

        const bool opensSegment = detectionLevel >= startThreshold;
        if (m_generalModeFrontendDiagnosticsEnabled
            && (opensSegment
                || m_lastGeneralModeGateDiagnosticAtMs <= 0
                || (nowMs - m_lastGeneralModeGateDiagnosticAtMs) >= kSegmenterDiagnosticIntervalMs))
        {
            m_lastGeneralModeGateDiagnosticAtMs = nowMs;
            logInfo(kLatencyCategory,
                    QStringLiteral("GENERAL_MODE_SEGMENT_GATE seq=%1 device=%2 detection=%3 rms=%4 peak=%5 start_threshold=%6 open=%7 active=%8")
                        .arg(chunk.sequence)
                        .arg(m_currentDeviceName)
                        .arg(detectionLevel, 0, 'f', 4)
                        .arg(rms, 0, 'f', 4)
                        .arg(peak, 0, 'f', 4)
                        .arg(startThreshold, 0, 'f', 4)
                        .arg(opensSegment ? 1 : 0)
                        .arg(m_active ? 1 : 0));
        }
        if (opensSegment)
        {
            beginSegment(chunk.sampleRate, chunkStartSample, startThreshold, continueThreshold);
            appendActiveSamples(chunk.samples, true);
            m_peakRms = detectionLevel;
        }
        else
        {
            maybeLogIdleDiagnostics(chunk, detectionLevel, startThreshold, continueThreshold, nowMs);
            m_preRollBuffer.append(chunk.samples);
            if (m_extendedOnsetBackfillEnabled)
            {
                m_onsetHistoryBuffer.append(chunk.samples);
            }
        }
        return;
    }

    m_lastDiagnosticState = InputDiagnosticState::Unknown;
    m_peakRms = qMax(m_peakRms, detectionLevel);

    if (detectionLevel >= continueThreshold)
    {
        const int resumedAfterSilenceMs = m_silenceMs;
        if (m_finalGraceTimer != nullptr)
        {
            m_finalGraceTimer->stop();
        }
        appendActiveSamples(chunk.samples, true);
        if (resumedAfterSilenceMs > 0)
        {
            const int totalDurationMs = qMax(1, static_cast<int>((m_activeSamples.size() * 1000LL) / chunk.sampleRate));
            logDebug(kLatencyCategory,
                     QStringLiteral("[SEGMENT] continue chain=%1 voice_ms=%2 segment_ms=%3 resumed_after_silence_ms=%4 voice_ratio=%5")
                         .arg(m_activeLogicalSegmentId)
                         .arg(m_voiceMs)
                         .arg(totalDurationMs)
                         .arg(resumedAfterSilenceMs)
                         .arg(voiceRatioForDuration(totalDurationMs), 0, 'f', 3));
        }
    }
    else
    {
        appendActiveSamples(chunk.samples, false);
        m_silenceMs += chunkDurationMs;
    }

    const int totalDurationMs = qMax(1, static_cast<int>((m_activeSamples.size() * 1000LL) / chunk.sampleRate));
    maybeEmitInterimSegment(totalDurationMs);

    const int trailingSilenceFinalizeMs = effectiveTrailingSilenceMs(m_settings,
                                                                     totalDurationMs,
                                                                     m_voiceMs,
                                                                     m_adaptiveTrailingSilenceMultiplier,
                                                                     m_interimCount);
    const int naturalSilenceThresholdMs = naturalFinalSilenceThresholdMs(trailingSilenceFinalizeMs);
    const bool maxDurationReached = totalDurationMs >= m_settings.maxSegmentMs;
    const bool naturalSilenceReached = m_silenceMs >= naturalSilenceThresholdMs;
    if (maxDurationReached || naturalSilenceReached)
    {
        const EmissionReason emissionReason = maxDurationReached
            ? EmissionReason::MaxDurationFinal
            : EmissionReason::NaturalFinal;
        emitSegment(emissionReason);
    }
    else if (m_silenceMs >= trailingSilenceFinalizeMs && naturalFinalReady(totalDurationMs))
    {
        bool graceStarted = false;
        if (m_finalGraceTimer != nullptr && !m_finalGraceTimer->isActive())
        {
            m_finalGraceTimer->start(qMax(1, naturalSilenceThresholdMs - m_silenceMs));
            graceStarted = true;
        }
        if (graceStarted)
        {
            logDebug(kLatencyCategory,
                     QStringLiteral("[SEGMENT] continue chain=%1 reason=%2 voice_ms=%3 segment_ms=%4 silence_ms=%5 target_silence_ms=%6 grace_silence_ms=%7 voice_ratio=%8")
                         .arg(m_activeLogicalSegmentId)
                         .arg(QStringLiteral("continuation_grace"))
                         .arg(m_voiceMs)
                         .arg(totalDurationMs)
                         .arg(m_silenceMs)
                         .arg(trailingSilenceFinalizeMs)
                         .arg(naturalSilenceThresholdMs)
                         .arg(voiceRatioForDuration(totalDurationMs), 0, 'f', 3));
        }
    }
    else if (m_silenceMs >= trailingSilenceFinalizeMs)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENT_FINAL_HOLD chain=%1 reason=minimum_final_guard voice_ms=%2 segment_ms=%3 silence_ms=%4 target_silence_ms=%5 grace_silence_ms=%6")
                     .arg(m_activeLogicalSegmentId)
                     .arg(m_voiceMs)
                     .arg(totalDurationMs)
                     .arg(m_silenceMs)
                     .arg(trailingSilenceFinalizeMs)
                     .arg(naturalSilenceThresholdMs));
    }
}

void SpeechSegmenter::setCurrentDeviceName(const QString &deviceName)
{
    m_currentDeviceName = deviceName;
}

void SpeechSegmenter::reset()
{
    if (m_finalGraceTimer != nullptr)
    {
        m_finalGraceTimer->stop();
    }
    m_preRollBuffer.clear();
    m_onsetHistoryBuffer.clear();
    m_activeSamples.clear();
    m_activeLogicalSegmentId.clear();
    m_silenceMs = 0;
    m_voiceMs = 0;
    m_trailingSilenceSamples = 0;
    m_segmentRevision = 0;
    m_lastInterimVoiceMs = 0;
    m_lastInterimTotalMs = 0;
    m_interimCount = 0;
    m_segmentOpenedAtMs = 0;
    m_totalInputSamples = 0;
    m_captureBaseWallClockMs = 0;
    m_lastRollingDispatchEndSample = 0;
    m_lastRollingDispatchStartSample = 0;
    m_lastRollingDispatchedSequenceId = 0;
    m_rollingSpeechStartSample = -1;
    m_currentRollingWindowStartSample = -1;
    m_lastVoicedSampleIndex = -1;
    m_lastVoicedAtMs = 0;
    m_voiceMsSinceLastRollingDispatch = 0;
    m_rollingSpeechActive = false;
    m_rollingFinalizationEmitted = false;
    m_continuousRingBuffer.clear();
    resetOnsetCandidate();
    m_peakRms = 0.0;
    m_visualLevel = 0.0;
    m_visualPeak = 0.0;
    m_active = false;
    resetAdaptiveNoiseFloor();
    resetDiagnosticState();

    emit audioActivityChanged(AudioActivitySnapshot{});
}

void SpeechSegmenter::resetForSession()
{
    reset();
    m_recentSegments.clear();
    m_tempoBand = TempoBand::Unknown;
    m_adaptiveTrailingSilenceMultiplier = kAdaptiveNormalMultiplier;
    m_adaptiveInterimMinimumMultiplier = kAdaptiveNormalMultiplier;
    m_adaptiveInterimGrowthMultiplier = kAdaptiveNormalMultiplier;
    m_windowSequence = 0;
    m_rollingWindowsDispatched = 0;
    m_rollingWindowsSkippedDuplicate = 0;
    m_rollingWindowsSkippedStale = 0;
    m_rollingFinalizationWindows = 0;
}

void SpeechSegmenter::beginSegment(const int sampleRate,
                                   const qint64 chunkStartSample,
                                   const double startThreshold,
                                   const double continueThreshold)
{
    m_active = true;
    m_hasOpenedSegmentSinceReset = true;
    m_subThresholdStarvationReported = false;
    m_peakIdleRms = 0.0;
    m_idleBelowThresholdSinceMs = 0;
    m_lastDiagnosticState = InputDiagnosticState::Unknown;
    m_silenceMs = 0;
    m_voiceMs = 0;
    m_trailingSilenceSamples = 0;
    m_segmentRevision = 0;
    m_lastInterimVoiceMs = 0;
    m_lastInterimTotalMs = 0;
    m_interimCount = 0;
    m_segmentOpenedAtMs = currentWallClockMs();
    if (m_finalGraceTimer != nullptr)
    {
        m_finalGraceTimer->stop();
    }
    m_peakRms = 0.0;
    m_activeLogicalSegmentId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString prefixSource = QStringLiteral("none");
    if (m_extendedOnsetBackfillEnabled)
    {
        QVector<float> onsetHistory = m_onsetHistoryBuffer.readAll();
        const int requestedBackfillSamples = onsetBackfillSamples(sampleRate, chunkStartSample, startThreshold);
        const int retainedBackfillSamples = qMin(requestedBackfillSamples, onsetHistory.size());
        if (retainedBackfillSamples > 0 && retainedBackfillSamples < onsetHistory.size())
        {
            onsetHistory = onsetHistory.mid(onsetHistory.size() - retainedBackfillSamples);
        }
        else if (retainedBackfillSamples <= 0)
        {
            onsetHistory.clear();
        }
        onsetHistory = trimQuietBackfill(onsetHistory,
                                         sampleRate,
                                         candidateOnsetThreshold(startThreshold, continueThreshold));
        if (onsetHistory.isEmpty())
        {
            m_activeSamples = m_preRollBuffer.readAll();
            prefixSource = m_activeSamples.isEmpty()
                ? QStringLiteral("none")
                : QStringLiteral("preroll");
        }
        else
        {
            m_activeSamples = onsetHistory;
            prefixSource = QStringLiteral("game_validated_onset");
        }
        m_onsetHistoryBuffer.clear();
        resetOnsetCandidate();
    }
    else
    {
        m_activeSamples = m_preRollBuffer.readAll();
        prefixSource = m_activeSamples.isEmpty()
            ? QStringLiteral("none")
            : QStringLiteral("preroll");
    }
    m_activeSamples.reserve(m_activeSamples.size() + qMax(1024, (sampleRate * m_settings.maxSegmentMs) / 1000));
    m_preRollBuffer.clear();
    m_currentSampleRate = sampleRate;

    logDebug(kLatencyCategory,
             QStringLiteral("SEGMENT_OPEN mode=legacy chain=%1 sample_rate=%2 preroll_samples=%3 prefix_source=%4")
                 .arg(m_activeLogicalSegmentId)
                 .arg(m_currentSampleRate)
                 .arg(m_activeSamples.size())
                 .arg(prefixSource));
    logInfo(kLatencyCategory,
            QStringLiteral("[SEGMENT_EVENT] event_type=start duration_ms=0 voice_ms=0 silence_gap_ms=0 reason=legacy_threshold_cross chain=%1")
                .arg(m_activeLogicalSegmentId));
    if (m_generalModeFrontendDiagnosticsEnabled)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("GENERAL_MODE_SEGMENT_OPEN chain=%1 device=%2 sample_rate=%3 start_threshold=%4 continue_threshold=%5")
                    .arg(m_activeLogicalSegmentId)
                    .arg(m_currentDeviceName)
                    .arg(m_currentSampleRate)
                    .arg(startThreshold, 0, 'f', 4)
                    .arg(continueThreshold, 0, 'f', 4));
    }
}

void SpeechSegmenter::maybeEmitInterimSegment(const int totalDurationMs)
{
    if (!m_active || m_currentSampleRate <= 0)
    {
        return;
    }

    if (m_interimCount >= kMaximumInterimSegmentsPerChain)
    {
        return;
    }

    const int trailingSilenceFinalizeMs = effectiveTrailingSilenceMs(m_settings,
                                                                     totalDurationMs,
                                                                     m_voiceMs,
                                                                     m_adaptiveTrailingSilenceMultiplier,
                                                                     m_interimCount);
    if (m_silenceMs >= qMax(90, trailingSilenceFinalizeMs / 4))
    {
        return;
    }

    const int minimumSegmentMs = scaledThreshold(qMax(relaxedMinSegmentMs(m_settings), kReliableInterimMinimumSegmentMs),
                                                 m_adaptiveInterimMinimumMultiplier,
                                                 kAdaptiveInterimMinimumSegmentFloorMs);
    const int minimumVoiceMs = scaledThreshold(qMax(relaxedMinSpeechMs(m_settings), kReliableInterimMinimumVoiceMs),
                                               m_adaptiveInterimMinimumMultiplier,
                                               kAdaptiveInterimMinimumVoiceFloorMs);
    if (totalDurationMs < minimumSegmentMs || m_voiceMs < minimumVoiceMs)
    {
        return;
    }

    QString usabilityReason;
    if (!isInterimSpeechUsable(totalDurationMs, &usabilityReason))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[SEGMENT] rejected_low_voice_ratio chain=%1 kind=interim reason=%2 voice_ms=%3 segment_ms=%4 silence_ms=%5 voice_ratio=%6")
                     .arg(m_activeLogicalSegmentId)
                     .arg(usabilityReason)
                     .arg(m_voiceMs)
                     .arg(totalDurationMs)
                     .arg(m_silenceMs)
                     .arg(voiceRatioForDuration(totalDurationMs), 0, 'f', 3));
        return;
    }

    if (m_interimCount > 0)
    {
        const int totalGrowthMs = totalDurationMs - m_lastInterimTotalMs;
        const int voiceGrowthMs = m_voiceMs - m_lastInterimVoiceMs;
        const int minimumGrowthMs = qRound(static_cast<double>(kReliableInterimGrowthMs)
                                           * clampedAdaptiveMultiplier(m_adaptiveInterimGrowthMultiplier));
        const int minimumVoiceGrowthMs = qRound(static_cast<double>(kReliableInterimVoiceGrowthMs)
                                                * clampedAdaptiveMultiplier(m_adaptiveInterimGrowthMultiplier));
        if (totalGrowthMs < minimumGrowthMs && voiceGrowthMs < minimumVoiceGrowthMs)
        {
            return;
        }
    }

    emitSegment(EmissionReason::Interim);
}

void SpeechSegmenter::handleFinalGraceTimeout()
{
    if (!m_active || m_currentSampleRate <= 0)
    {
        return;
    }

    const int totalDurationMs = qMax(1, static_cast<int>((m_activeSamples.size() * 1000LL) / m_currentSampleRate));
    const int trailingSilenceFinalizeMs = effectiveTrailingSilenceMs(m_settings,
                                                                     totalDurationMs,
                                                                     m_voiceMs,
                                                                     m_adaptiveTrailingSilenceMultiplier,
                                                                     m_interimCount);
    if (m_silenceMs < trailingSilenceFinalizeMs || !naturalFinalReady(totalDurationMs))
    {
        return;
    }

    logDebug(kLatencyCategory,
             QStringLiteral("SEGMENT_FINAL_GRACE_EXPIRED chain=%1 voice_ms=%2 segment_ms=%3 silence_ms=%4 target_silence_ms=%5")
                 .arg(m_activeLogicalSegmentId)
                 .arg(m_voiceMs)
                 .arg(totalDurationMs)
                 .arg(m_silenceMs)
                 .arg(trailingSilenceFinalizeMs));
    emitSegment(EmissionReason::NaturalFinal);
}

bool SpeechSegmenter::naturalFinalReady(const int totalDurationMs) const
{
    return isFinalSpeechUsable(EmissionReason::NaturalFinal, totalDurationMs);
}

int SpeechSegmenter::naturalFinalSilenceThresholdMs(const int baseSilenceMs) const
{
    const int boundedBaseSilenceMs = qMax(kFinalSilenceHardFloorMs, baseSilenceMs);
    if (m_voiceMs < qMax(kMinimumFinalVoiceMs, m_settings.minSpeechMs))
    {
        return boundedBaseSilenceMs;
    }

    return boundedBaseSilenceMs + kContinuationGraceMs;
}

double SpeechSegmenter::voiceRatioForDuration(const int totalDurationMs) const
{
    if (totalDurationMs <= 0 || m_voiceMs <= 0)
    {
        return 0.0;
    }

    return qBound(0.0,
                  static_cast<double>(m_voiceMs) / static_cast<double>(totalDurationMs),
                  1.0);
}

bool SpeechSegmenter::isInterimSpeechUsable(const int totalDurationMs, QString *reason) const
{
    const double voiceRatio = voiceRatioForDuration(totalDurationMs);
    const int minimumVoiceMs = qMax(relaxedMinSpeechMs(m_settings), kReliableInterimMinimumVoiceMs);
    if (m_voiceMs < minimumVoiceMs)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("voice_ms_below_interim_minimum");
        }
        return false;
    }
    if (voiceRatio < kMinimumInterimVoiceRatio)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("voice_ratio_below_interim_minimum");
        }
        return false;
    }

    if (reason != nullptr)
    {
        *reason = QStringLiteral("usable_interim");
    }
    return true;
}

bool SpeechSegmenter::isFinalSpeechUsable(const EmissionReason reason,
                                          const int totalDurationMs,
                                          QString *reasonDetail) const
{
    const double voiceRatio = voiceRatioForDuration(totalDurationMs);
    const int requiredVoiceMs = qMax(kMinimumFinalVoiceMs, m_settings.minSpeechMs);
    const int requiredSegmentMs = qMax(kMinimumFinalSegmentMs, m_settings.minSegmentMs);
    const bool forced = reason == EmissionReason::MaxDurationFinal || reason == EmissionReason::ForcedFlush;

    if (m_voiceMs < (forced ? kForcedFinalMinimumVoiceMs : requiredVoiceMs))
    {
        if (reasonDetail != nullptr)
        {
            *reasonDetail = QStringLiteral("voice_ms_below_final_minimum");
        }
        return false;
    }

    if (totalDurationMs < requiredSegmentMs && reason == EmissionReason::NaturalFinal)
    {
        if (reasonDetail != nullptr)
        {
            *reasonDetail = QStringLiteral("segment_ms_below_final_minimum");
        }
        return false;
    }

    if (voiceRatio >= kMinimumFinalVoiceRatio)
    {
        if (reasonDetail != nullptr)
        {
            *reasonDetail = QStringLiteral("usable_final");
        }
        return true;
    }

    if (m_voiceMs >= kLongFinalMinimumVoiceMs && voiceRatio >= kMinimumLongFinalVoiceRatio)
    {
        if (reasonDetail != nullptr)
        {
            *reasonDetail = QStringLiteral("usable_long_final");
        }
        return true;
    }

    if (forced && m_voiceMs >= kLongFinalMinimumVoiceMs && voiceRatio >= kMinimumForcedFinalVoiceRatio)
    {
        if (reasonDetail != nullptr)
        {
            *reasonDetail = QStringLiteral("usable_forced_final");
        }
        return true;
    }

    if (reasonDetail != nullptr)
    {
        *reasonDetail = QStringLiteral("voice_ratio_below_final_minimum");
    }
    return false;
}

bool SpeechSegmenter::isSpeechLikeForStt(const AudioFrontendAnalysis &analysis,
                                         const int durationMs,
                                         const int voiceMs,
                                         const bool finalizationWindow,
                                         QString *reason) const
{
    if (durationMs < kSttMinimumWindowMs)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("duration_below_stt_minimum");
        }
        return false;
    }

    const int requiredVoiceMs = finalizationWindow
        ? qMax(kSttMinimumVoiceMs, qMin(effectiveRollingMinimumVoiceMs(m_settings), 420))
        : qMax(kSttMinimumVoiceMs, qMin(effectiveRollingMinimumVoiceMs(m_settings), 360));
    if (voiceMs < requiredVoiceMs)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("voice_ms_below_stt_minimum");
        }
        return false;
    }

    if (analysis.rmsLevel < kSttMinimumRms && analysis.peakLevel < kSttMinimumPeak)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("low_energy_before_stt");
        }
        return false;
    }

    const bool hasSpeechFeatures = analysis.speechPresenceScore >= 0.30
        || analysis.voicedFrameRatio >= 0.20
        || (analysis.speechBandEnergyRatio >= 0.30 && analysis.snrEstimateDb >= 5.0);
    const bool loudNoiseWithoutSpeech = analysis.noiseRisk == NoiseRisk::High
        && analysis.speechPresenceScore < 0.34
        && analysis.speechBandEnergyRatio < 0.30
        && analysis.voicedFrameRatio < 0.20;
    if (loudNoiseWithoutSpeech)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("noise_without_speech_features");
        }
        return false;
    }

    if (!hasSpeechFeatures && analysis.peakLevel < 0.030)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("weak_speech_features");
        }
        return false;
    }

    if (reason != nullptr)
    {
        *reason = QStringLiteral("speech_like_audio");
    }
    return true;
}

void SpeechSegmenter::recordCompletedSegmentStats(const int durationMs, const int voiceMs)
{
    if (durationMs <= 0 || voiceMs <= 0)
    {
        return;
    }

    m_recentSegments.push_back(RecentSegmentStats{durationMs, voiceMs});
    while (m_recentSegments.size() > kAdaptiveRecentSegmentWindowSize)
    {
        m_recentSegments.pop_front();
    }

    recomputeAdaptiveThresholds();
}

void SpeechSegmenter::recomputeAdaptiveThresholds()
{
    m_tempoBand = TempoBand::Normal;
    m_adaptiveTrailingSilenceMultiplier = kAdaptiveNormalMultiplier;
    m_adaptiveInterimMinimumMultiplier = kAdaptiveNormalMultiplier;
    m_adaptiveInterimGrowthMultiplier = kAdaptiveNormalMultiplier;
}

void SpeechSegmenter::emitSegment(const EmissionReason reason)
{
    if (!m_active || m_currentSampleRate <= 0)
    {
        reset();
        return;
    }

    const bool interim = reason == EmissionReason::Interim;
    const bool forced = reason == EmissionReason::MaxDurationFinal || reason == EmissionReason::ForcedFlush;
    const bool preserveTrailingSilence = reason == EmissionReason::ForcedFlush || interim;
    const QVector<float> samplesToEmit = trimmedActiveSamples(preserveTrailingSilence);
    const qint64 durationMs = qMax<qint64>(1, (static_cast<qint64>(samplesToEmit.size()) * 1000LL) / m_currentSampleRate);
    const int minimumSamples = qMax(1, m_currentSampleRate / 6);
    const bool configuredLength = durationMs >= m_settings.minSegmentMs && m_voiceMs >= m_settings.minSpeechMs;
    const bool interimLength = configuredLength
        || (durationMs >= relaxedMinSegmentMs(m_settings)
            && m_voiceMs >= relaxedMinSpeechMs(m_settings));
    QString usabilityReason;
    const bool finalLength = isFinalSpeechUsable(reason, static_cast<int>(durationMs), &usabilityReason);
    const bool validLength = interim ? interimLength : finalLength;
    const double continueThreshold = adaptiveVoiceContinueThreshold();
    const bool voiceStrongEnough = interim
        ? m_peakRms >= continueThreshold
        : (forced ? m_peakRms >= continueThreshold
                  : m_peakRms >= (continueThreshold * 1.12));
    const int closeBaseSilenceMs = effectiveTrailingSilenceMs(m_settings,
                                                              static_cast<int>(durationMs),
                                                              m_voiceMs,
                                                              m_adaptiveTrailingSilenceMultiplier,
                                                              m_interimCount);
    const int closeEffectiveSilenceMs = naturalFinalSilenceThresholdMs(closeBaseSilenceMs);
    const bool closeGraceApplied = closeEffectiveSilenceMs > closeBaseSilenceMs;

    const auto reasonName = [reason]() {
        switch (reason)
        {
        case EmissionReason::NaturalFinal:
            return QStringLiteral("silence");
        case EmissionReason::MaxDurationFinal:
            return QStringLiteral("max_duration");
        case EmissionReason::ForcedFlush:
            return QStringLiteral("forced_flush");
        case EmissionReason::Interim:
            return QStringLiteral("interim");
        }

        return QStringLiteral("unknown");
    };

    if (validLength && voiceStrongEnough && samplesToEmit.size() >= minimumSamples)
    {
        const AudioFrontendAnalysis analysis = AudioFrontendAnalyzer::analyze(samplesToEmit, m_currentSampleRate);
        QString sttGateReason;
        if (!isSpeechLikeForStt(analysis, static_cast<int>(durationMs), m_voiceMs, !interim, &sttGateReason))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("STT_AUDIO_WEAK_SKIP reason=%1 chain=%2 rev=%3 final=%4 duration_ms=%5 voice_ms=%6 rms=%7 peak=%8 speech_score=%9 voiced_ratio=%10 speech_band=%11 noise=%12")
                        .arg(sttGateReason,
                             m_activeLogicalSegmentId,
                             QString::number(m_segmentRevision + 1),
                             interim ? QStringLiteral("0") : QStringLiteral("1"),
                             QString::number(durationMs),
                             QString::number(m_voiceMs),
                             QString::number(analysis.rmsLevel, 'f', 5),
                             QString::number(analysis.peakLevel, 'f', 5),
                             QString::number(analysis.speechPresenceScore, 'f', 3),
                             QString::number(analysis.voicedFrameRatio, 'f', 3),
                             QString::number(analysis.speechBandEnergyRatio, 'f', 3),
                             AudioFrontendAnalyzer::noiseRiskLabel(analysis.noiseRisk)));
            if (!interim)
            {
                reset();
            }
            return;
        }
        const bool shouldPrepareVoiceFocusedVariant = analysis.noiseRisk != NoiseRisk::Low
            || analysis.lowFrequencyNoiseRatio > 0.25
            || analysis.highFrequencyNoiseRatio > 0.18;
        const QVector<float> voiceFocusedSamples = shouldPrepareVoiceFocusedVariant
            ? VoiceFocusedAudioPreprocessor::process(samplesToEmit,
                                                     m_currentSampleRate,
                                                     AudioProcessingMode::VoiceFocused,
                                                     analysis)
            : QVector<float>{};
        const QVector<float> voiceFocusedLightSamples = shouldPrepareVoiceFocusedVariant
            ? VoiceFocusedAudioPreprocessor::process(samplesToEmit,
                                                     m_currentSampleRate,
                                                     AudioProcessingMode::VoiceFocusedLight,
                                                     analysis)
            : QVector<float>{};
        SpeechSegment segment;
        segment.requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        segment.logicalSegmentId = m_activeLogicalSegmentId;
        segment.segmentRevision = ++m_segmentRevision;
        segment.interim = interim;
        segment.wavData = Utility::encodeWavFromMonoFloat(samplesToEmit, m_currentSampleRate);
        segment.audioAnalysis = analysis;
        if (!voiceFocusedSamples.isEmpty())
        {
            segment.voiceFocusedWavData = Utility::encodeWavFromMonoFloat(voiceFocusedSamples, m_currentSampleRate);
        }
        if (!voiceFocusedLightSamples.isEmpty())
        {
            segment.voiceFocusedLightWavData = Utility::encodeWavFromMonoFloat(voiceFocusedLightSamples, m_currentSampleRate);
        }
        segment.sampleRate = m_currentSampleRate;
        segment.channels = 1;
        segment.durationMs = durationMs;
        segment.voiceMs = m_voiceMs;
        segment.rms = analysis.rmsLevel;
        segment.peak = analysis.peakLevel;
        segment.sourceDevice = m_currentDeviceName;
        segment.openedAtMs = m_segmentOpenedAtMs;
        segment.emittedAtMs = currentWallClockMs();
        segment.capturedAt = QDateTime::currentDateTimeUtc();
        emit segmentReady(segment);
        logInfo(kLatencyCategory,
                QStringLiteral("[SEGMENT_EVENT] event_type=%1 duration_ms=%2 voice_ms=%3 silence_gap_ms=%4 reason=%5 chain=%6")
                    .arg(interim ? QStringLiteral("extend") : QStringLiteral("end"),
                         QString::number(segment.durationMs),
                         QString::number(segment.voiceMs),
                         QString::number(m_silenceMs),
                         reasonName(),
                         segment.logicalSegmentId));
        QJsonObject noiseFields = AudioFrontendAnalyzer::toJson(segment.audioAnalysis);
        noiseFields.insert(QStringLiteral("sequence_id"), QString::number(segment.segmentRevision));
        noiseFields.insert(QStringLiteral("duration_ms"), static_cast<int>(segment.durationMs));
        noiseFields.insert(QStringLiteral("audio_ms"), static_cast<int>(segment.durationMs));
        noiseFields.insert(QStringLiteral("reason"), reasonName());
        noiseFields.insert(QStringLiteral("has_voice_focused_variant"), !segment.voiceFocusedWavData.isEmpty());
        PipelineDiagnostics::logEvent(QStringLiteral("audio_noise_analysis"), noiseFields);

        const qint64 openToEmitMs = (segment.openedAtMs > 0 && segment.emittedAtMs >= segment.openedAtMs)
            ? (segment.emittedAtMs - segment.openedAtMs)
            : -1;
        const QString emissionKind = interim
            ? QStringLiteral("[SEGMENT] interim_emit")
            : QStringLiteral("[SEGMENT] final_emit");
        logDebug(kLatencyCategory,
                 QStringLiteral("%1 chain=%2 rev=%3 voice_ms=%4 segment_ms=%5 silence_ms=%6 open_to_emit_ms=%7 reason=%8 base_silence_ms=%9 effective_silence_ms=%10 grace_applied=%11 voice_ratio=%12 forced_emit_reason=%13")
                     .arg(emissionKind)
                     .arg(segment.logicalSegmentId)
                     .arg(segment.segmentRevision)
                     .arg(m_voiceMs)
                     .arg(segment.durationMs)
                     .arg(m_silenceMs)
                     .arg(openToEmitMs)
                     .arg(reasonName())
                     .arg(closeBaseSilenceMs)
                     .arg(closeEffectiveSilenceMs)
                     .arg(closeGraceApplied ? 1 : 0)
                     .arg(voiceRatioForDuration(static_cast<int>(durationMs)), 0, 'f', 3)
                     .arg(forced ? reasonName() : QStringLiteral("none")));
        logDebug(kLatencyCategory,
                 QStringLiteral("SEGMENT_CLOSE mode=legacy chain=%1 rev=%2 final=%3 reason=%4 duration_ms=%5 voice_ms=%6")
                     .arg(segment.logicalSegmentId)
                     .arg(segment.segmentRevision)
                     .arg(interim ? 0 : 1)
                     .arg(reasonName())
                     .arg(segment.durationMs)
                     .arg(m_voiceMs));

        if (interim)
        {
            m_lastInterimVoiceMs = m_voiceMs;
            m_lastInterimTotalMs = static_cast<int>(durationMs);
            ++m_interimCount;
            return;
        }

        if (reason != EmissionReason::ForcedFlush)
        {
            recordCompletedSegmentStats(static_cast<int>(durationMs), m_voiceMs);
        }
    }
    else if (reason == EmissionReason::NaturalFinal)
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[SEGMENT] rejected_low_voice_ratio chain=%1 kind=final reason=%2 voice_ms=%3 segment_ms=%4 silence_ms=%5 valid_length=%6 voice_strong=%7 samples=%8 minimum_samples=%9 voice_ratio=%10")
                     .arg(m_activeLogicalSegmentId)
                     .arg(usabilityReason)
                     .arg(m_voiceMs)
                     .arg(durationMs)
                     .arg(m_silenceMs)
                     .arg(validLength ? 1 : 0)
                     .arg(voiceStrongEnough ? 1 : 0)
                     .arg(samplesToEmit.size())
                     .arg(minimumSamples)
                     .arg(voiceRatioForDuration(static_cast<int>(durationMs)), 0, 'f', 3));
        logDebug(kLatencyCategory,
                 QStringLiteral("[SEGMENT_EVENT] event_type=drop duration_ms=%1 voice_ms=%2 silence_gap_ms=%3 reason=%4 chain=%5")
                     .arg(durationMs)
                     .arg(m_voiceMs)
                     .arg(m_silenceMs)
                     .arg(usabilityReason)
                     .arg(m_activeLogicalSegmentId));
    }

    if (!interim)
    {
        reset();
    }
}

void SpeechSegmenter::updateAdaptiveNoiseFloor(const double detectionLevel, const AudioFrontendAnalysis &analysis)
{
    if (detectionLevel <= 0.0)
    {
        return;
    }

    const double configuredContinue = effectiveVoiceContinueThreshold(m_settings);
    const bool lowEnergyWindow = detectionLevel <= qMax(kAdaptiveContinueThresholdMinimum, configuredContinue * 0.75);
    const bool speechUnlikely = analysis.speechPresenceScore < 0.30
        || analysis.voicedFrameRatio < 0.18
        || analysis.silenceRatio > 0.55;
    if (!lowEnergyWindow || !speechUnlikely)
    {
        return;
    }

    m_recentNoiseLevels.push_back(qBound(kAdaptiveNoiseFloorMinimum, detectionLevel, kAdaptiveNoiseFloorMaximum));
    while (static_cast<int>(m_recentNoiseLevels.size()) > kAdaptiveNoiseWindowCount)
    {
        m_recentNoiseLevels.pop_front();
    }

    QVector<double> sorted;
    sorted.reserve(static_cast<int>(m_recentNoiseLevels.size()));
    for (const double level : m_recentNoiseLevels)
    {
        sorted.append(level);
    }
    std::sort(sorted.begin(), sorted.end());
    if (!sorted.isEmpty())
    {
        const int floorIndex = qBound(0, sorted.size() / 4, sorted.size() - 1);
        m_adaptiveNoiseFloor = qBound(kAdaptiveNoiseFloorMinimum,
                                      sorted.at(floorIndex),
                                      kAdaptiveNoiseFloorMaximum);
    }
}

double SpeechSegmenter::adaptiveVoiceContinueThreshold() const
{
    const double configuredContinue = effectiveVoiceContinueThreshold(m_settings);
    const double noiseFloor = qBound(kAdaptiveNoiseFloorMinimum,
                                     m_adaptiveNoiseFloor,
                                     kAdaptiveNoiseFloorMaximum);
    return qBound(kAdaptiveContinueThresholdMinimum,
                  noiseFloor * kAdaptiveContinueNoiseMultiplier,
                  configuredContinue);
}

double SpeechSegmenter::adaptiveVoiceStartThreshold() const
{
    const double configuredStart = effectiveVoiceStartThreshold(m_settings);
    const double continueThreshold = adaptiveVoiceContinueThreshold();
    const double noiseFloor = qBound(kAdaptiveNoiseFloorMinimum,
                                     m_adaptiveNoiseFloor,
                                     kAdaptiveNoiseFloorMaximum);
    const double adaptiveStart = qMax(continueThreshold * kAdaptiveStartContinueMultiplier,
                                      noiseFloor * kAdaptiveStartNoiseMultiplier);
    return qBound(kAdaptiveStartThresholdMinimum, adaptiveStart, configuredStart);
}

void SpeechSegmenter::resetAdaptiveNoiseFloor()
{
    m_recentNoiseLevels.clear();
    m_adaptiveNoiseFloor = kAdaptiveNoiseFloorDefault;
}

void SpeechSegmenter::publishAudioActivity(const double rms, const double continueThreshold, const bool inputPresent)
{
    const double normalized = qBound(0.0, qLn(1.0 + (rms * 90.0)) / qLn(10.0), 1.0);
    const double visibleNormalized = inputPresent && normalized > 0.0
        ? qMax(0.035, normalized)
        : normalized;
    const double smoothing = visibleNormalized >= m_visualLevel ? 0.62 : 0.18;
    m_visualLevel += (visibleNormalized - m_visualLevel) * smoothing;
    m_visualPeak = qMax(m_visualPeak * 0.92, m_visualLevel);

    AudioActivitySnapshot activity;
    activity.level = qBound(0.0, m_visualLevel, 1.0);
    activity.peak = qBound(0.0, m_visualPeak, 1.0);
    activity.aboveThreshold = rms >= continueThreshold;
    activity.captureActive = inputPresent || m_active || m_rollingSpeechActive || activity.aboveThreshold;
    emit audioActivityChanged(activity);
}

void SpeechSegmenter::recordAudioFlow(const AudioChunk &chunk, const qint64 nowMs)
{
    const QString sourceId = chunk.sourceId.trimmed().isEmpty() ? QStringLiteral("unknown") : chunk.sourceId.trimmed();
    const QString sourceType = chunk.sourceType.trimmed().isEmpty() ? QStringLiteral("unknown") : chunk.sourceType.trimmed();
    const QString deviceName = chunk.deviceName.trimmed().isEmpty() ? m_currentDeviceName : chunk.deviceName.trimmed();
    if (!m_audioFlowSourceId.isEmpty() && m_audioFlowSourceId.compare(sourceId, Qt::CaseInsensitive) != 0)
    {
        ++m_audioSourceSwitchCount;
        const qint64 switchGapMs = m_lastAudioSourceSwitchAtMs > 0 ? nowMs - m_lastAudioSourceSwitchAtMs : -1;
        m_lastAudioSourceSwitchAtMs = nowMs;
        logWarning(kLatencyCategory,
                   QStringLiteral("[AUDIO_CONFLICT] sources=%1->%2 switching_frequency=%3 switch_gap_ms=%4 amplitude_comparison=prev_peak:%5 current_peak:%6")
                       .arg(m_audioFlowSourceId,
                            sourceId,
                            QString::number(m_audioSourceSwitchCount),
                            QString::number(switchGapMs),
                            QString::number(m_audioFlowPeakAmplitude, 'f', 5),
                            QString::number(calculatePeakAbs(chunk.samples), 'f', 5)));
        m_audioFlowFramesReceived = 0;
        m_audioFlowSilentFrames = 0;
        m_audioFlowAbsoluteSum = 0.0;
        m_audioFlowPeakAmplitude = 0.0;
        m_audioFlowLastReportMs = nowMs;
    }

    m_audioFlowSourceId = sourceId;
    m_audioFlowSourceType = sourceType;
    m_audioFlowDeviceName = deviceName;
    for (const float sample : chunk.samples)
    {
        const double amplitude = std::fabs(static_cast<double>(sample));
        m_audioFlowAbsoluteSum += amplitude;
        m_audioFlowPeakAmplitude = qMax(m_audioFlowPeakAmplitude, amplitude);
        if (amplitude < 0.001)
        {
            ++m_audioFlowSilentFrames;
        }
    }
    m_audioFlowFramesReceived += chunk.samples.size();

    if (m_audioFlowLastReportMs <= 0)
    {
        m_audioFlowLastReportMs = nowMs;
    }
    if ((nowMs - m_audioFlowLastReportMs) < kAudioFlowDiagnosticIntervalMs)
    {
        return;
    }

    const double avgAmplitude = m_audioFlowFramesReceived > 0
        ? m_audioFlowAbsoluteSum / static_cast<double>(m_audioFlowFramesReceived)
        : 0.0;
    const double silenceRatio = m_audioFlowFramesReceived > 0
        ? static_cast<double>(m_audioFlowSilentFrames) / static_cast<double>(m_audioFlowFramesReceived)
        : 1.0;
    logInfo(kLatencyCategory,
            QStringLiteral("[AUDIO_FLOW] source_id=%1 type=%2 avg_amplitude=%3 peak_amplitude=%4 silence_ratio=%5 frames_received=%6 sample_rate=%7 channel_count=%8 buffer_size=%9 device_name='%10'")
                .arg(sourceId,
                     sourceType,
                     QString::number(avgAmplitude, 'f', 6),
                     QString::number(m_audioFlowPeakAmplitude, 'f', 6),
                     QString::number(silenceRatio, 'f', 3),
                     QString::number(m_audioFlowFramesReceived),
                     QString::number(chunk.sampleRate),
                     QString::number(chunk.channels),
                     QString::number(chunk.bufferFrames > 0 ? chunk.bufferFrames : chunk.samples.size()),
                     deviceName));
    PipelineDiagnostics::logEvent(QStringLiteral("audio_flow"),
                                  {
                                      {QStringLiteral("source_id"), sourceId},
                                      {QStringLiteral("source_type"), sourceType},
                                      {QStringLiteral("avg_amplitude"), avgAmplitude},
                                      {QStringLiteral("peak_amplitude"), m_audioFlowPeakAmplitude},
                                      {QStringLiteral("silence_ratio"), silenceRatio},
                                      {QStringLiteral("frames_received"), QString::number(m_audioFlowFramesReceived)}
                                  });
    PipelineDiagnostics::logEvent(QStringLiteral("AudioLevelObserved"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("AudioLevelObserved")},
                                      {QStringLiteral("segmentSeq"), QString::number(chunk.sequence)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), 0},
                                      {QStringLiteral("inputBytes"), chunk.samples.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), QStringLiteral("audio_flow")},
                                      {QStringLiteral("avgAmplitude"), avgAmplitude},
                                      {QStringLiteral("peakAmplitude"), m_audioFlowPeakAmplitude}
                                  });
    m_audioFlowLastReportMs = nowMs;
    m_audioFlowFramesReceived = 0;
    m_audioFlowSilentFrames = 0;
    m_audioFlowAbsoluteSum = 0.0;
    m_audioFlowPeakAmplitude = 0.0;
}

double SpeechSegmenter::calculateRms(const QVector<float> &samples) const
{
    if (samples.isEmpty())
    {
        return 0.0;
    }

    double sumSquares = 0.0;
    for (const float sample : samples)
    {
        sumSquares += static_cast<double>(sample) * static_cast<double>(sample);
    }

    return qSqrt(sumSquares / static_cast<double>(samples.size()));
}

double SpeechSegmenter::calculatePeakAbs(const QVector<float> &samples) const
{
    double peak = 0.0;
    for (const float sample : samples)
    {
        peak = qMax(peak, static_cast<double>(qAbs(sample)));
    }

    return peak;
}

double SpeechSegmenter::calculateDetectionLevel(const QVector<float> &samples, const double rms) const
{
    if (samples.isEmpty() || rms <= 0.0)
    {
        return 0.0;
    }

    const double peak = calculatePeakAbs(samples);
    if (peak < kDetectionPeakAssistMinimum)
    {
        return rms;
    }

    return qMax(rms, peak * kDetectionPeakAssistFactor);
}

void SpeechSegmenter::appendActiveSamples(const QVector<float> &samples, const bool countsAsSpeech)
{
    if (samples.isEmpty())
    {
        return;
    }

    m_activeSamples += samples;
    if (countsAsSpeech)
    {
        const int chunkDurationMs = qMax(1, static_cast<int>((samples.size() * 1000LL) / m_currentSampleRate));
        m_voiceMs += chunkDurationMs;
        m_silenceMs = 0;
        m_trailingSilenceSamples = 0;
    }
    else
    {
        m_trailingSilenceSamples += samples.size();
    }
}

QVector<float> SpeechSegmenter::trimmedActiveSamples(const bool preserveTrailingSilence) const
{
    QVector<float> samples = m_activeSamples;
    if (!preserveTrailingSilence && m_trailingSilenceSamples > 0)
    {
        const int preservedTrailingSamples = qMin(samples.size(), (m_currentSampleRate * kTrailingSpeechPadMs) / 1000);
        const int trimCount = qMax(0, qMin(m_trailingSilenceSamples - preservedTrailingSamples, samples.size()));
        samples.resize(samples.size() - trimCount);
    }
    return samples;
}
