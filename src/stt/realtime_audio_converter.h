#pragma once

#include <QByteArray>
#include <QVector>

#include "core/types.h"

struct RealtimePcmChunk
{
    QByteArray pcm16;
    int sampleRate = 24000;
    int channels = 1;
    int durationMs = 0;
    quint64 sourceSequence = 0;
};
Q_DECLARE_METATYPE(RealtimePcmChunk)

class RealtimeAudioConverter final
{
public:
    explicit RealtimeAudioConverter(int targetSampleRate = 24000, int chunkMs = 40);

    void reset();
    QVector<RealtimePcmChunk> append(const AudioChunk &chunk);

    int targetSampleRate() const;
    int chunkMs() const;
    int targetSamplesPerChunk() const;

private:
    QVector<float> monoSamplesFor(const AudioChunk &chunk) const;
    QVector<float> resampleToTarget(const QVector<float> &samples, int inputSampleRate);
    QByteArray pcm16Bytes(const QVector<float> &samples) const;

    int m_targetSampleRate = 24000;
    int m_chunkMs = 40;
    int m_targetSamplesPerChunk = 960;
    QVector<float> m_pendingSamples;
};
