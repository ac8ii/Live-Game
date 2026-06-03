#pragma once

#include <deque>

#include <QObject>

#include "audio/audio_ring_buffer.h"
#include "core/config_manager.h"
#include "core/types.h"

class QTimer;

class SpeechSegmenter final : public QObject
{
    Q_OBJECT

public:
    explicit SpeechSegmenter(QObject *parent = nullptr);

public slots:
    void applySettings(const AppSettings &settings);
    void setExtendedOnsetBackfillEnabled(bool enabled);
    void setGeneralModeFrontendDiagnosticsEnabled(bool enabled);
    void processAudioChunk(const AudioChunk &chunk);
    void setCurrentDeviceName(const QString &deviceName);
    void reset();
    void resetForSession();

signals:
    void segmentReady(const SpeechSegment &segment);
    void audioActivityChanged(const AudioActivitySnapshot &activity);

private:
    struct RecentSegmentStats
    {
        int durationMs = 0;
        int voiceMs = 0;
    };

    enum class EmissionReason
    {
        NaturalFinal,
        MaxDurationFinal,
        ForcedFlush,
        Interim
    };

    enum class TempoBand
    {
        Unknown,
        Fast,
        Normal,
        Slow
    };

    enum class InputDiagnosticState
    {
        Unknown,
        EmptyChunk,
        IdleBelowThreshold,
        ThresholdApproach
    };

    enum class OnsetConfidence
    {
        Weak,
        Medium,
        Strong
    };

    void beginSegment(int sampleRate, qint64 chunkStartSample, double startThreshold, double continueThreshold);
    void maybeEmitInterimSegment(int totalDurationMs);
    void handleFinalGraceTimeout();
    bool naturalFinalReady(int totalDurationMs) const;
    int naturalFinalSilenceThresholdMs(int baseSilenceMs) const;
    double voiceRatioForDuration(int totalDurationMs) const;
    bool isInterimSpeechUsable(int totalDurationMs, QString *reason = nullptr) const;
    bool isFinalSpeechUsable(EmissionReason reason, int totalDurationMs, QString *reasonDetail = nullptr) const;
    bool isSpeechLikeForStt(const AudioFrontendAnalysis &analysis,
                            int durationMs,
                            int voiceMs,
                            bool finalizationWindow,
                            QString *reason = nullptr) const;
    void emitSegment(EmissionReason reason);
    void recordCompletedSegmentStats(int durationMs, int voiceMs);
    void recomputeAdaptiveThresholds();
    void configureOnsetHistoryBuffer(int sampleRate);
    int onsetBackfillSamples(int sampleRate, qint64 chunkStartSample, double startThreshold) const;
    QVector<float> trimQuietBackfill(const QVector<float> &samples,
                                     int sampleRate,
                                     double quietThreshold) const;
    void resetOnsetCandidate();
    void updateOnsetCandidate(qint64 chunkStartSample,
                              int chunkDurationMs,
                              double detectionLevel,
                              double onsetThreshold);
    OnsetConfidence onsetConfidence(double startThreshold) const;
    void resetDiagnosticState();
    void maybeLogIdleDiagnostics(const AudioChunk &chunk,
                                 double detectionLevel,
                                 double startThreshold,
                                 double continueThreshold,
                                 qint64 nowMs);
    void publishAudioActivity(double rms, double continueThreshold, bool inputPresent);
    void updateAdaptiveNoiseFloor(double detectionLevel, const AudioFrontendAnalysis &analysis);
    double adaptiveVoiceStartThreshold() const;
    double adaptiveVoiceContinueThreshold() const;
    void resetAdaptiveNoiseFloor();
    void recordAudioFlow(const AudioChunk &chunk, qint64 nowMs);
    double calculateRms(const QVector<float> &samples) const;
    double calculatePeakAbs(const QVector<float> &samples) const;
    double calculateDetectionLevel(const QVector<float> &samples, double rms) const;
    bool processRollingAudioChunk(const AudioChunk &chunk);
    void configureContinuousRingBuffer(int sampleRate);
    void maybeEmitRollingWindow(qint64 chunkStartSample,
                                qint64 chunkEndSample,
                                qint64 nowMs,
                                double detectionLevel,
                                double continueThreshold);
    void maybeEmitFinalizationWindow(qint64 chunkEndSample,
                                     qint64 nowMs,
                                     double detectionLevel,
                                     double continueThreshold);
    bool emitRollingWindow(qint64 windowStartSample,
                           qint64 windowEndSample,
                           bool finalizationWindow,
                           const QString &reason,
                           qint64 originalWindowStartSample = -1,
                           int contextBackfillMs = 0);
    int estimateVoiceMs(const QVector<float> &samples, int sampleRate, double continueThreshold) const;
    qint64 sampleIndexToWallClockMs(qint64 sampleIndex) const;
    void appendActiveSamples(const QVector<float> &samples, bool countsAsSpeech);
    QVector<float> trimmedActiveSamples(bool preserveTrailingSilence) const;

    AppSettings m_settings;
    AudioRingBuffer m_preRollBuffer;
    AudioRingBuffer m_onsetHistoryBuffer;
    AudioRingBuffer m_continuousRingBuffer;
    QTimer *m_finalGraceTimer = nullptr;
    QVector<float> m_activeSamples;
    QString m_currentDeviceName;
    QString m_activeLogicalSegmentId;
    int m_currentSampleRate = 0;
    int m_silenceMs = 0;
    int m_voiceMs = 0;
    int m_trailingSilenceSamples = 0;
    int m_segmentRevision = 0;
    int m_lastInterimVoiceMs = 0;
    int m_lastInterimTotalMs = 0;
    int m_interimCount = 0;
    qint64 m_segmentOpenedAtMs = 0;
    qint64 m_totalInputSamples = 0;
    qint64 m_captureBaseWallClockMs = 0;
    qint64 m_lastRollingDispatchEndSample = 0;
    qint64 m_lastRollingDispatchStartSample = 0;
    qint64 m_lastRollingDispatchedSequenceId = 0;
    qint64 m_rollingSpeechStartSample = -1;
    qint64 m_currentRollingWindowStartSample = -1;
    qint64 m_lastVoicedSampleIndex = -1;
    qint64 m_lastVoicedAtMs = 0;
    qint64 m_windowSequence = 0;
    qint64 m_rollingWindowsDispatched = 0;
    qint64 m_rollingWindowsSkippedDuplicate = 0;
    qint64 m_rollingWindowsSkippedStale = 0;
    qint64 m_rollingFinalizationWindows = 0;
    int m_voiceMsSinceLastRollingDispatch = 0;
    qint64 m_candidateOnsetSample = -1;
    int m_candidateOnsetMs = 0;
    int m_candidateOnsetFrames = 0;
    std::deque<RecentSegmentStats> m_recentSegments;
    TempoBand m_tempoBand = TempoBand::Unknown;
    double m_adaptiveTrailingSilenceMultiplier = 1.0;
    double m_adaptiveInterimMinimumMultiplier = 1.0;
    double m_adaptiveInterimGrowthMultiplier = 1.0;
    InputDiagnosticState m_lastDiagnosticState = InputDiagnosticState::Unknown;
    qint64 m_firstChunkAtMs = 0;
    qint64 m_lastChunkAtMs = 0;
    qint64 m_idleBelowThresholdSinceMs = 0;
    qint64 m_lastIdleDiagnosticAtMs = 0;
    qint64 m_lastEmptyChunkDiagnosticAtMs = 0;
    qint64 m_lastAudioInDiagnosticAtMs = 0;
    qint64 m_audioFlowLastReportMs = 0;
    qint64 m_audioFlowFramesReceived = 0;
    qint64 m_audioFlowSilentFrames = 0;
    qint64 m_lastAudioSourceSwitchAtMs = 0;
    qint64 m_audioSourceSwitchCount = 0;
    double m_audioFlowAbsoluteSum = 0.0;
    double m_audioFlowPeakAmplitude = 0.0;
    QString m_audioFlowSourceId;
    QString m_audioFlowSourceType;
    QString m_audioFlowDeviceName;
    qint64 m_lastApproachDiagnosticAtMs = 0;
    qint64 m_lastGeneralModeGateDiagnosticAtMs = 0;
    bool m_hasOpenedSegmentSinceReset = false;
    bool m_hasApproachedThresholdSinceReset = false;
    bool m_subThresholdStarvationReported = false;
    bool m_extendedOnsetBackfillEnabled = false;
    bool m_generalModeFrontendDiagnosticsEnabled = false;
    double m_peakIdleRms = 0.0;
    double m_candidateOnsetPeakLevel = 0.0;
    bool m_active = false;
    bool m_rollingSpeechActive = false;
    bool m_rollingFinalizationEmitted = false;
    qint64 m_currentRollingChainWindowsDispatched = 0;
    qint64 m_lastContinuousSpeechFailureAtMs = 0;
    double m_peakRms = 0.0;
    double m_visualLevel = 0.0;
    double m_visualPeak = 0.0;
    std::deque<double> m_recentNoiseLevels;
    double m_adaptiveNoiseFloor = 0.0015;
};
