#include "audio/audio_frontend_analyzer.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QJsonObject>
#include <QtMath>

namespace
{
constexpr int kFrameMs = 20;
constexpr double kEpsilon = 1.0e-9;
constexpr int kInputNormalizerWindowMs = 400;
constexpr double kInputNormalizerTargetRms = 0.063;
constexpr double kInputNormalizerMaxGain = 7.94;
constexpr double kInputNormalizerSilenceFloorRms = 0.0008;
constexpr double kInputNormalizerSilenceFloorPeak = 0.002;
constexpr double kInputNormalizerLimiterCeiling = 0.891;
constexpr double kInputNormalizerAttackMs = 80.0;
constexpr double kInputNormalizerReleaseMs = 500.0;

int samplesForMs(const int sampleRate, const int milliseconds)
{
    return qMax(1, (sampleRate * milliseconds) / 1000);
}

double rmsOf(const QVector<float> &samples)
{
    if (samples.isEmpty())
    {
        return 0.0;
    }

    double sum = 0.0;
    for (const float sample : samples)
    {
        sum += static_cast<double>(sample) * static_cast<double>(sample);
    }
    return qSqrt(sum / static_cast<double>(samples.size()));
}

double onePoleAlpha(const int sampleRate, const double cutoffHz)
{
    if (sampleRate <= 0 || cutoffHz <= 0.0)
    {
        return 1.0;
    }
    const double rc = 1.0 / (2.0 * M_PI * cutoffHz);
    const double dt = 1.0 / static_cast<double>(sampleRate);
    return dt / (rc + dt);
}

QVector<float> lowPass(const QVector<float> &input, const int sampleRate, const double cutoffHz)
{
    QVector<float> output;
    output.reserve(input.size());
    const double alpha = onePoleAlpha(sampleRate, cutoffHz);
    double y = 0.0;
    for (const float sample : input)
    {
        y += alpha * (static_cast<double>(sample) - y);
        output.append(static_cast<float>(y));
    }
    return output;
}

QVector<float> highPass(const QVector<float> &input, const int sampleRate, const double cutoffHz)
{
    if (input.isEmpty())
    {
        return {};
    }

    QVector<float> output;
    output.reserve(input.size());
    const double alpha = 1.0 - onePoleAlpha(sampleRate, cutoffHz);
    double y = 0.0;
    double previousInput = input.constFirst();
    for (const float sample : input)
    {
        y = alpha * (y + static_cast<double>(sample) - previousInput);
        previousInput = sample;
        output.append(static_cast<float>(y));
    }
    return output;
}

double boundedRatio(const double numerator, const double denominator)
{
    if (denominator <= kEpsilon)
    {
        return 0.0;
    }
    return qBound(0.0, numerator / denominator, 1.0);
}

double energyOf(const QVector<float> &samples)
{
    double sum = 0.0;
    for (const float sample : samples)
    {
        sum += static_cast<double>(sample) * static_cast<double>(sample);
    }
    return sum;
}

} // namespace

void AudioInputNormalizer::reset()
{
    m_history.clear();
    m_historySamples = 0;
    m_historySumSquares = 0.0;
    m_currentGain = 1.0;
}

AudioInputNormalizationStats AudioInputNormalizer::process(QVector<float> *samples,
                                                            const int sampleRate,
                                                            const int packetCount)
{
    AudioInputNormalizationStats stats;
    stats.packetCount = qMax(0, packetCount);
    if (samples == nullptr || samples->isEmpty() || sampleRate <= 0)
    {
        stats.reason = QStringLiteral("empty_or_invalid");
        stats.decision = QStringLiteral("idle");
        return stats;
    }

    stats.frameCount = samples->size();
    double rawSumSquares = 0.0;
    for (const float sample : std::as_const(*samples))
    {
        const double value = sample;
        rawSumSquares += value * value;
        stats.rawPeak = qMax(stats.rawPeak, qAbs(value));
    }
    stats.rawRms = qSqrt(rawSumSquares / static_cast<double>(samples->size()));
    stats.rawDbfs = stats.rawRms > kEpsilon
        ? 20.0 * qLn(stats.rawRms) / qLn(10.0)
        : -120.0;

    const int sampleCount = static_cast<int>(samples->size());
    m_history.push_back(HistoryFrame{sampleCount, rawSumSquares});
    m_historySamples += sampleCount;
    m_historySumSquares += rawSumSquares;
    const int maxHistorySamples = qMax(1, samplesForMs(sampleRate, kInputNormalizerWindowMs));
    while (m_historySamples > maxHistorySamples && !m_history.empty())
    {
        const HistoryFrame old = m_history.front();
        m_history.pop_front();
        m_historySamples -= old.sampleCount;
        m_historySumSquares -= old.sumSquares;
    }
    m_historySamples = qMax(0, m_historySamples);
    m_historySumSquares = qMax(0.0, m_historySumSquares);

    const double rollingRms = m_historySamples > 0
        ? qSqrt(m_historySumSquares / static_cast<double>(m_historySamples))
        : stats.rawRms;
    const bool validInput = stats.rawRms >= kInputNormalizerSilenceFloorRms
        || stats.rawPeak >= kInputNormalizerSilenceFloorPeak;
    double targetGain = 1.0;
    if (validInput && rollingRms > kEpsilon && rollingRms < kInputNormalizerTargetRms)
    {
        targetGain = qBound(1.0, kInputNormalizerTargetRms / rollingRms, kInputNormalizerMaxGain);
        if (stats.rawPeak > kEpsilon && stats.rawPeak * targetGain > kInputNormalizerLimiterCeiling)
        {
            targetGain = qMax(1.0, kInputNormalizerLimiterCeiling / stats.rawPeak);
        }
    }

    const double chunkMs = qMax(1.0, (static_cast<double>(samples->size()) * 1000.0) / static_cast<double>(sampleRate));
    const double timeConstantMs = targetGain > m_currentGain ? kInputNormalizerAttackMs : kInputNormalizerReleaseMs;
    const double smoothing = 1.0 - qExp(-chunkMs / timeConstantMs);
    m_currentGain += (targetGain - m_currentGain) * qBound(0.0, smoothing, 1.0);
    m_currentGain = qBound(1.0, m_currentGain, kInputNormalizerMaxGain);

    if (!validInput)
    {
        stats.reason = QStringLiteral("below_silence_floor");
        stats.decision = QStringLiteral("not_amplified");
    }
    else if (m_currentGain > 1.01)
    {
        stats.applied = true;
        stats.reason = QStringLiteral("adaptive_gain");
        stats.decision = QStringLiteral("normalized");
    }
    else
    {
        stats.reason = QStringLiteral("level_already_usable");
        stats.decision = QStringLiteral("passed");
    }

    double normalizedSumSquares = 0.0;
    for (float &sample : *samples)
    {
        double value = static_cast<double>(sample) * m_currentGain;
        if (qAbs(value) > kInputNormalizerLimiterCeiling)
        {
            ++stats.clippingEvents;
            value = value < 0.0 ? -kInputNormalizerLimiterCeiling : kInputNormalizerLimiterCeiling;
        }
        sample = static_cast<float>(value);
        normalizedSumSquares += value * value;
        stats.normalizedPeak = qMax(stats.normalizedPeak, qAbs(value));
    }
    stats.normalizedRms = qSqrt(normalizedSumSquares / static_cast<double>(samples->size()));
    stats.appliedGainDb = 20.0 * qLn(qMax(m_currentGain, kEpsilon)) / qLn(10.0);
    if (stats.clippingEvents > 0)
    {
        stats.reason = QStringLiteral("%1_limited").arg(stats.reason);
    }

    return stats;
}

AudioFrontendAnalysis AudioFrontendAnalyzer::analyze(const QVector<float> &samples, const int sampleRate)
{
    AudioFrontendAnalysis analysis;
    if (samples.isEmpty() || sampleRate <= 0)
    {
        return analysis;
    }

    analysis.rmsLevel = rmsOf(samples);
    for (const float sample : samples)
    {
        const double absSample = qAbs(static_cast<double>(sample));
        analysis.peakLevel = qMax(analysis.peakLevel, absSample);
        if (absSample >= 0.985)
        {
            analysis.clippingRatio += 1.0;
        }
    }
    analysis.clippingRatio /= static_cast<double>(samples.size());

    const QVector<float> low = lowPass(samples, sampleRate, 120.0);
    const QVector<float> high = highPass(samples, sampleRate, 7000.0);
    const QVector<float> voiceBand = lowPass(highPass(samples, sampleRate, 300.0), sampleRate, 3400.0);
    const double totalEnergy = qMax(kEpsilon, energyOf(samples));
    analysis.lowFrequencyNoiseRatio = boundedRatio(energyOf(low), totalEnergy);
    analysis.highFrequencyNoiseRatio = boundedRatio(energyOf(high), totalEnergy);
    analysis.speechBandEnergyRatio = boundedRatio(energyOf(voiceBand), totalEnergy);

    const int frameSamples = samplesForMs(sampleRate, kFrameMs);
    QVector<double> frameRmsValues;
    frameRmsValues.reserve((samples.size() + frameSamples - 1) / frameSamples);
    for (int offset = 0; offset < samples.size(); offset += frameSamples)
    {
        const int count = qMin(frameSamples, samples.size() - offset);
        double sum = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double sample = samples.at(offset + i);
            sum += sample * sample;
        }
        frameRmsValues.append(qSqrt(sum / static_cast<double>(count)));
    }

    QVector<double> sortedFrames = frameRmsValues;
    std::sort(sortedFrames.begin(), sortedFrames.end());
    if (!sortedFrames.isEmpty())
    {
        const int floorIndex = qBound(0, sortedFrames.size() / 4, sortedFrames.size() - 1);
        analysis.estimatedNoiseFloor = qMax(0.00001, sortedFrames.at(floorIndex));
    }

    const double silenceThreshold = qMax(0.0025, analysis.estimatedNoiseFloor * 1.35);
    const double voicedThreshold = qMax(0.006, analysis.estimatedNoiseFloor * 1.85);
    int silentFrames = 0;
    int voicedFrames = 0;
    for (const double frameRms : frameRmsValues)
    {
        if (frameRms <= silenceThreshold)
        {
            ++silentFrames;
        }
        if (frameRms >= voicedThreshold)
        {
            ++voicedFrames;
        }
    }
    const int frameCount = qMax(1, frameRmsValues.size());
    analysis.silenceRatio = qBound(0.0, static_cast<double>(silentFrames) / frameCount, 1.0);
    analysis.voicedFrameRatio = qBound(0.0, static_cast<double>(voicedFrames) / frameCount, 1.0);
    analysis.snrEstimateDb = 20.0 * qLn(qMax(analysis.rmsLevel, kEpsilon) / qMax(analysis.estimatedNoiseFloor, kEpsilon)) / qLn(10.0);

    const double snrScore = qBound(0.0, (analysis.snrEstimateDb + 2.0) / 20.0, 1.0);
    const double bandScore = qBound(0.0, analysis.speechBandEnergyRatio / 0.55, 1.0);
    const double voicedScore = qBound(0.0, analysis.voicedFrameRatio / 0.55, 1.0);
    analysis.speechPresenceScore = qBound(0.0, (snrScore * 0.36) + (bandScore * 0.38) + (voicedScore * 0.26), 1.0);

    const bool separatedNoiseFloor = analysis.estimatedNoiseFloor < (analysis.rmsLevel * 0.65);
    const bool hasNoiseFloorFrames = separatedNoiseFloor
        && (analysis.silenceRatio > 0.10 || analysis.voicedFrameRatio < 0.28);
    const bool measuredBackgroundFloor = separatedNoiseFloor && analysis.estimatedNoiseFloor > 0.0035;
    const bool broadbandOrRumble = analysis.lowFrequencyNoiseRatio > 0.48 || analysis.highFrequencyNoiseRatio > 0.34;
    if (analysis.clippingRatio > 0.025
        || (analysis.snrEstimateDb < 5.5 && hasNoiseFloorFrames && analysis.speechPresenceScore < 0.55)
        || (broadbandOrRumble && measuredBackgroundFloor && analysis.speechBandEnergyRatio < 0.34 && analysis.speechPresenceScore < 0.55))
    {
        analysis.noiseRisk = NoiseRisk::High;
    }
    else if ((analysis.snrEstimateDb < 11.5 && hasNoiseFloorFrames)
             || (analysis.speechBandEnergyRatio < 0.42 && measuredBackgroundFloor)
             || (analysis.lowFrequencyNoiseRatio > 0.32 && measuredBackgroundFloor)
             || (analysis.highFrequencyNoiseRatio > 0.24 && measuredBackgroundFloor))
    {
        analysis.noiseRisk = NoiseRisk::Medium;
    }
    else
    {
        analysis.noiseRisk = NoiseRisk::Low;
    }

    return analysis;
}

QString AudioFrontendAnalyzer::noiseRiskLabel(const NoiseRisk risk)
{
    switch (risk)
    {
    case NoiseRisk::Low:
        return QStringLiteral("low");
    case NoiseRisk::Medium:
        return QStringLiteral("medium");
    case NoiseRisk::High:
        return QStringLiteral("high");
    }
    return QStringLiteral("unknown");
}

QJsonObject AudioFrontendAnalyzer::toJson(const AudioFrontendAnalysis &analysis)
{
    return {
        {QStringLiteral("rms_level"), analysis.rmsLevel},
        {QStringLiteral("peak_level"), analysis.peakLevel},
        {QStringLiteral("estimated_noise_floor"), analysis.estimatedNoiseFloor},
        {QStringLiteral("speech_band_energy_ratio"), analysis.speechBandEnergyRatio},
        {QStringLiteral("low_frequency_noise_ratio"), analysis.lowFrequencyNoiseRatio},
        {QStringLiteral("high_frequency_noise_ratio"), analysis.highFrequencyNoiseRatio},
        {QStringLiteral("clipping_ratio"), analysis.clippingRatio},
        {QStringLiteral("silence_ratio"), analysis.silenceRatio},
        {QStringLiteral("voiced_frame_ratio"), analysis.voicedFrameRatio},
        {QStringLiteral("snr_estimate_db"), analysis.snrEstimateDb},
        {QStringLiteral("speech_presence_score"), analysis.speechPresenceScore},
        {QStringLiteral("noise_risk"), noiseRiskLabel(analysis.noiseRisk)}
    };
}
