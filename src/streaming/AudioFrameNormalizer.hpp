#pragma once

#include <QVector>

#include "core/types.h"
#include "streaming/StreamingTypes.hpp"

class AudioFrameNormalizer final
{
public:
    explicit AudioFrameNormalizer(int targetSampleRate = 24000, int chunkMs = 100);

    void configure(int targetSampleRate, int chunkMs);
    void reset();

    // Adapter point for captured PCM-like float frames from the existing capture path.
    // The output is mono PCM16 and keeps the existing dominant-biased mono policy for
    // multi-channel chunks while clamping samples before integer conversion.
    QVector<StreamingAudioFrame> appendCapturedFrame(const AudioChunk &chunk);

private:
    static QVector<float> monoSamplesFor(const AudioChunk &chunk);
    QVector<float> resampleToTarget(const QVector<float> &samples, int inputSampleRate) const;
    static QByteArray pcm16Bytes(const QVector<float> &samples);
    static double dbForLinearLevel(double value);

    int m_targetSampleRate = 24000;
    int m_chunkMs = 100;
    int m_targetSamplesPerChunk = 2400;
    QVector<float> m_pendingSamples;
    quint64 m_pendingStartSequence = 0;
    quint64 m_pendingEndSequence = 0;
    qint64 m_pendingFirstAudioCaptureMs = 0;
};
