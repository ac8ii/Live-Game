#pragma once

#include <QtGlobal>
#include <QVector>

class AudioRingBuffer
{
public:
    explicit AudioRingBuffer(int capacity = 0);

    void setCapacity(int capacity);
    void setCapacityMs(int sampleRate, int capacityMs);
    void clear();
    void append(const QVector<float> &samples);
    qint64 appendTimestamped(const QVector<float> &samples);
    QVector<float> readAll() const;
    bool readSampleRange(qint64 startSample, qint64 endSample, QVector<float> *output) const;
    int size() const;
    int capacity() const;
    qint64 oldestSampleIndex() const;
    qint64 newestSampleIndex() const;
    qint64 totalSamplesWritten() const;

private:
    int m_capacity = 0;
    int m_start = 0;
    int m_size = 0;
    qint64 m_totalSamplesWritten = 0;
    QVector<float> m_buffer;
};
