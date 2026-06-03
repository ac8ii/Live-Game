#include "streaming/AudioFrameNormalizer.hpp"

#include <QDateTime>
#include <QtGlobal>
#include <algorithm>
#include <cmath>

#include "audio/audio_frontend_analyzer.h"

AudioFrameNormalizer::AudioFrameNormalizer(const int targetSampleRate, const int chunkMs)
{
    configure(targetSampleRate, chunkMs);
}

void AudioFrameNormalizer::configure(const int targetSampleRate, const int chunkMs)
{
    m_targetSampleRate = qMax(8000, targetSampleRate);
    m_chunkMs = qBound(40, chunkMs, 200);
    m_targetSamplesPerChunk = qMax(1, (m_targetSampleRate * m_chunkMs) / 1000);
    reset();
}

void AudioFrameNormalizer::reset()
{
    m_pendingSamples.clear();
    m_pendingStartSequence = 0;
    m_pendingEndSequence = 0;
    m_pendingFirstAudioCaptureMs = 0;
}

QVector<StreamingAudioFrame> AudioFrameNormalizer::appendCapturedFrame(const AudioChunk &chunk)
{
    QVector<StreamingAudioFrame> frames;
    if (chunk.samples.isEmpty() || chunk.sampleRate <= 0)
    {
        return frames;
    }

    const QVector<float> resampled = resampleToTarget(monoSamplesFor(chunk), chunk.sampleRate);
    if (resampled.isEmpty())
    {
        return frames;
    }

    if (m_pendingSamples.isEmpty())
    {
        m_pendingStartSequence = chunk.sequence;
        m_pendingFirstAudioCaptureMs = QDateTime::currentMSecsSinceEpoch();
    }
    m_pendingEndSequence = chunk.sequence;
    m_pendingSamples += resampled;

    while (m_pendingSamples.size() >= m_targetSamplesPerChunk)
    {
        QVector<float> samples;
        samples.reserve(m_targetSamplesPerChunk);
        for (int i = 0; i < m_targetSamplesPerChunk; ++i)
        {
            samples.append(m_pendingSamples.at(i));
        }
        m_pendingSamples.erase(m_pendingSamples.begin(), m_pendingSamples.begin() + m_targetSamplesPerChunk);

        const AudioFrontendAnalysis analysis = AudioFrontendAnalyzer::analyze(samples, m_targetSampleRate);
        StreamingAudioFrame frame;
        frame.pcm16 = pcm16Bytes(samples);
        frame.sampleRate = m_targetSampleRate;
        frame.channels = 1;
        frame.durationMs = m_chunkMs;
        frame.sourceSequence = m_pendingStartSequence;
        frame.sourceSequenceEnd = m_pendingEndSequence;
        frame.firstAudioCaptureMs = m_pendingFirstAudioCaptureMs;
        frame.peakDb = dbForLinearLevel(analysis.peakLevel);
        frame.rmsDb = dbForLinearLevel(analysis.rmsLevel);
        frames.append(frame);

        m_pendingStartSequence = m_pendingEndSequence;
        if (m_pendingSamples.isEmpty())
        {
            m_pendingFirstAudioCaptureMs = 0;
        }
        else if (m_pendingFirstAudioCaptureMs <= 0)
        {
            m_pendingFirstAudioCaptureMs = QDateTime::currentMSecsSinceEpoch();
        }
    }
    return frames;
}

QVector<float> AudioFrameNormalizer::monoSamplesFor(const AudioChunk &chunk)
{
    const int channels = qMax(1, chunk.channels);
    if (channels == 1)
    {
        return chunk.samples;
    }

    const int completeFrames = chunk.samples.size() / channels;
    QVector<float> mono;
    mono.reserve(completeFrames);
    for (int frame = 0; frame < completeFrames; ++frame)
    {
        float sum = 0.0f;
        float dominant = 0.0f;
        float dominantAbs = 0.0f;
        float secondaryAbs = 0.0f;
        for (int channel = 0; channel < channels; ++channel)
        {
            const float sample = chunk.samples.at((frame * channels) + channel);
            const float sampleAbs = static_cast<float>(std::fabs(sample));
            sum += sample;
            if (sampleAbs > dominantAbs)
            {
                secondaryAbs = dominantAbs;
                dominantAbs = sampleAbs;
                dominant = sample;
            }
            else if (sampleAbs > secondaryAbs)
            {
                secondaryAbs = sampleAbs;
            }
        }

        if (dominantAbs >= 0.002f && dominantAbs > secondaryAbs * 1.6f)
        {
            mono.append(dominant);
        }
        else
        {
            mono.append(sum / static_cast<float>(channels));
        }
    }
    return mono;
}

QVector<float> AudioFrameNormalizer::resampleToTarget(const QVector<float> &samples, const int inputSampleRate) const
{
    if (samples.isEmpty() || inputSampleRate <= 0)
    {
        return {};
    }
    if (inputSampleRate == m_targetSampleRate)
    {
        return samples;
    }

    const double ratio = static_cast<double>(m_targetSampleRate) / static_cast<double>(inputSampleRate);
    const int outputCount = qMax(1, static_cast<int>(std::floor(static_cast<double>(samples.size()) * ratio)));
    QVector<float> output;
    output.reserve(outputCount);
    for (int i = 0; i < outputCount; ++i)
    {
        const double sourceIndex = static_cast<double>(i) / ratio;
        const int left = qBound(0, static_cast<int>(std::floor(sourceIndex)), samples.size() - 1);
        const int right = qMin(left + 1, samples.size() - 1);
        const double t = sourceIndex - static_cast<double>(left);
        const double value = (static_cast<double>(samples.at(left)) * (1.0 - t))
            + (static_cast<double>(samples.at(right)) * t);
        output.append(static_cast<float>(value));
    }
    return output;
}

QByteArray AudioFrameNormalizer::pcm16Bytes(const QVector<float> &samples)
{
    QByteArray bytes;
    bytes.resize(samples.size() * 2);
    char *out = bytes.data();
    for (const float sample : samples)
    {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const qint16 value = static_cast<qint16>(std::lrint(clamped * 32767.0f));
        *out++ = static_cast<char>(value & 0xff);
        *out++ = static_cast<char>((value >> 8) & 0xff);
    }
    return bytes;
}

double AudioFrameNormalizer::dbForLinearLevel(const double value)
{
    constexpr double kMinimumLevel = 0.000001;
    return value <= 0.0 ? -120.0 : 20.0 * std::log10(qMax(kMinimumLevel, value));
}
