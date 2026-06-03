#include "audio/voice_focused_audio_preprocessor.h"

#include <cmath>

#include <QtMath>

namespace
{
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

QVector<float> removeDc(const QVector<float> &samples)
{
    if (samples.isEmpty())
    {
        return {};
    }

    double mean = 0.0;
    for (const float sample : samples)
    {
        mean += sample;
    }
    mean /= static_cast<double>(samples.size());

    QVector<float> output;
    output.reserve(samples.size());
    for (const float sample : samples)
    {
        output.append(static_cast<float>(qBound(-1.0, static_cast<double>(sample) - mean, 1.0)));
    }
    return output;
}

void applySoftLimiter(QVector<float> *samples, const double ceiling)
{
    if (samples == nullptr)
    {
        return;
    }
    for (float &sample : *samples)
    {
        const double value = sample;
        if (qAbs(value) <= ceiling)
        {
            continue;
        }
        const double sign = value < 0.0 ? -1.0 : 1.0;
        const double excess = qAbs(value) - ceiling;
        sample = static_cast<float>(sign * (ceiling + (excess / (1.0 + excess * 4.0))));
    }
}

} // namespace

QVector<float> VoiceFocusedAudioPreprocessor::process(const QVector<float> &samples,
                                                      const int sampleRate,
                                                      const AudioProcessingMode mode,
                                                      const AudioFrontendAnalysis &analysis)
{
    if (samples.isEmpty() || sampleRate <= 0 || mode == AudioProcessingMode::Raw)
    {
        return samples;
    }

    const bool light = mode == AudioProcessingMode::VoiceFocusedLight;
    QVector<float> output = removeDc(samples);
    output = highPass(output, sampleRate, light ? 80.0 : 105.0);

    const bool highNoise = analysis.highFrequencyNoiseRatio > 0.18 || analysis.noiseRisk == NoiseRisk::High;
    if (highNoise)
    {
        output = lowPass(output, sampleRate, light ? 8500.0 : 7900.0);
    }

    const QVector<float> voiceBand = lowPass(highPass(output, sampleRate, 300.0), sampleRate, 3400.0);
    const double emphasis = light ? 0.18 : 0.30;
    for (int i = 0; i < output.size() && i < voiceBand.size(); ++i)
    {
        output[i] = static_cast<float>(qBound(-1.0,
                                              static_cast<double>(output.at(i)) + emphasis * static_cast<double>(voiceBand.at(i)),
                                              1.0));
    }

    const double currentRms = rmsOf(output);
    const double targetRms = light ? 0.040 : 0.052;
    const double maxGain = light ? 1.85 : 2.45;
    const bool speechLikely = analysis.speechPresenceScore >= 0.35 || analysis.voicedFrameRatio >= 0.22;
    if (speechLikely && currentRms > 0.0005 && currentRms < targetRms)
    {
        const double gain = qBound(1.0, targetRms / currentRms, maxGain);
        for (float &sample : output)
        {
            sample = static_cast<float>(qBound(-1.0, static_cast<double>(sample) * gain, 1.0));
        }
    }

    const double localRms = qMax(0.002, rmsOf(output));
    const double transientCeiling = qMin(0.92, qMax(0.22, localRms * (light ? 8.5 : 6.5)));
    applySoftLimiter(&output, transientCeiling);

    return output;
}

