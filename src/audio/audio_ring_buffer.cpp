#include "audio/audio_ring_buffer.h"

#include <QtGlobal>

#include <algorithm>

AudioRingBuffer::AudioRingBuffer(const int capacity)
{
    setCapacity(capacity);
}

void AudioRingBuffer::setCapacity(const int capacity)
{
    m_capacity = qMax(0, capacity);
    m_buffer.fill(0.0f, m_capacity);
    m_start = 0;
    m_size = 0;
    m_totalSamplesWritten = 0;
}

void AudioRingBuffer::setCapacityMs(const int sampleRate, const int capacityMs)
{
    if (sampleRate <= 0 || capacityMs <= 0)
    {
        setCapacity(0);
        return;
    }

    setCapacity(qMax(1, static_cast<int>((static_cast<qint64>(sampleRate) * capacityMs) / 1000)));
}

void AudioRingBuffer::clear()
{
    m_start = 0;
    m_size = 0;
    m_totalSamplesWritten = 0;
    if (!m_buffer.isEmpty())
    {
        std::fill(m_buffer.begin(), m_buffer.end(), 0.0f);
    }
}

void AudioRingBuffer::append(const QVector<float> &samples)
{
    appendTimestamped(samples);
}

qint64 AudioRingBuffer::appendTimestamped(const QVector<float> &samples)
{
    if (m_capacity <= 0 || samples.isEmpty())
    {
        return m_totalSamplesWritten;
    }

    const qint64 firstSampleIndex = m_totalSamplesWritten;
    for (const float sample : samples)
    {
        const int endIndex = (m_start + m_size) % m_capacity;
        m_buffer[endIndex] = sample;
        if (m_size < m_capacity)
        {
            ++m_size;
        }
        else
        {
            m_start = (m_start + 1) % m_capacity;
        }
        ++m_totalSamplesWritten;
    }

    return firstSampleIndex;
}

QVector<float> AudioRingBuffer::readAll() const
{
    QVector<float> output;
    output.reserve(m_size);

    for (int index = 0; index < m_size; ++index)
    {
        output.append(m_buffer[(m_start + index) % m_capacity]);
    }

    return output;
}

bool AudioRingBuffer::readSampleRange(const qint64 startSample, const qint64 endSample, QVector<float> *output) const
{
    if (output == nullptr)
    {
        return false;
    }

    output->clear();
    if (m_capacity <= 0 || m_size <= 0 || endSample <= startSample)
    {
        return false;
    }

    const qint64 oldest = oldestSampleIndex();
    const qint64 newest = newestSampleIndex();
    if (startSample < oldest || endSample > newest)
    {
        return false;
    }

    const int requestedSamples = static_cast<int>(endSample - startSample);
    output->reserve(requestedSamples);
    const qint64 offsetFromOldest = startSample - oldest;
    for (int index = 0; index < requestedSamples; ++index)
    {
        const int ringIndex = static_cast<int>((m_start + offsetFromOldest + index) % m_capacity);
        output->append(m_buffer[ringIndex]);
    }

    return true;
}

int AudioRingBuffer::size() const
{
    return m_size;
}

int AudioRingBuffer::capacity() const
{
    return m_capacity;
}

qint64 AudioRingBuffer::oldestSampleIndex() const
{
    return m_totalSamplesWritten - m_size;
}

qint64 AudioRingBuffer::newestSampleIndex() const
{
    return m_totalSamplesWritten;
}

qint64 AudioRingBuffer::totalSamplesWritten() const
{
    return m_totalSamplesWritten;
}
