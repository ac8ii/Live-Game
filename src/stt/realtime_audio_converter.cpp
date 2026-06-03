#include "stt/realtime_audio_converter.h"

#include <QtGlobal>
#include <algorithm>
#include <cmath>

RealtimeAudioConverter::RealtimeAudioConverter(const int targetSampleRate, const int chunkMs)
    : m_targetSampleRate(qMax(8000, targetSampleRate))
    , m_chunkMs(qBound(20, chunkMs, 60))
{
    m_targetSamplesPerChunk = qMax(1, (m_targetSampleRate * m_chunkMs) / 1000);
}

void RealtimeAudioConverter::reset()
{
    m_pendingSamples.clear();
}

QVector<RealtimePcmChunk> RealtimeAudioConverter::append(const AudioChunk &chunk)
{
    QVector<RealtimePcmChunk> chunks;
    if (chunk.samples.isEmpty() || chunk.sampleRate <= 0)
    {
        return chunks;
    }

    const QVector<float> mono = monoSamplesFor(chunk);
    const QVector<float> resampled = resampleToTarget(mono, chunk.sampleRate);
    m_pendingSamples += resampled;

    while (m_pendingSamples.size() >= m_targetSamplesPerChunk)
    {
        QVector<float> frame;
        frame.reserve(m_targetSamplesPerChunk);
        for (int i = 0; i < m_targetSamplesPerChunk; ++i)
        {
            frame.append(m_pendingSamples.at(i));
        }
        m_pendingSamples.erase(m_pendingSamples.begin(), m_pendingSamples.begin() + m_targetSamplesPerChunk);

        RealtimePcmChunk pcmChunk;
        pcmChunk.pcm16 = pcm16Bytes(frame);
        pcmChunk.sampleRate = m_targetSampleRate;
        pcmChunk.channels = 1;
        pcmChunk.durationMs = m_chunkMs;
        pcmChunk.sourceSequence = chunk.sequence;
        chunks.append(pcmChunk);
    }

    return chunks;
}

int RealtimeAudioConverter::targetSampleRate() const
{
    return m_targetSampleRate;
}

int RealtimeAudioConverter::chunkMs() const
{
    return m_chunkMs;
}

int RealtimeAudioConverter::targetSamplesPerChunk() const
{
    return m_targetSamplesPerChunk;
}

QVector<float> RealtimeAudioConverter::monoSamplesFor(const AudioChunk &chunk) const
{
    const int channels = qMax(1, chunk.channels);
    if (channels == 1)
    {
        return chunk.samples;
    }

    const int frames = chunk.samples.size() / channels;
    QVector<float> mono;
    mono.reserve(frames);
    for (int frame = 0; frame < frames; ++frame)
    {
        double sum = 0.0;
        for (int channel = 0; channel < channels; ++channel)
        {
            sum += chunk.samples.at((frame * channels) + channel);
        }
        mono.append(static_cast<float>(sum / static_cast<double>(channels)));
    }
    return mono;
}

QVector<float> RealtimeAudioConverter::resampleToTarget(const QVector<float> &samples, const int inputSampleRate)
{
    if (samples.isEmpty())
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

QByteArray RealtimeAudioConverter::pcm16Bytes(const QVector<float> &samples) const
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
