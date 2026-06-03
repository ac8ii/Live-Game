#pragma once

#include <deque>

#include <QJsonObject>
#include <QString>
#include <QVector>

#include "core/types.h"

struct AudioInputNormalizationStats
{
    int packetCount = 0;
    int frameCount = 0;
    double rawRms = 0.0;
    double rawPeak = 0.0;
    double rawDbfs = -120.0;
    double appliedGainDb = 0.0;
    double normalizedRms = 0.0;
    double normalizedPeak = 0.0;
    int clippingEvents = 0;
    bool applied = false;
    QString decision;
    QString reason;
};

class AudioInputNormalizer final
{
public:
    void reset();
    AudioInputNormalizationStats process(QVector<float> *samples, int sampleRate, int packetCount = 1);

private:
    struct HistoryFrame
    {
        int sampleCount = 0;
        double sumSquares = 0.0;
    };

    std::deque<HistoryFrame> m_history;
    int m_historySamples = 0;
    double m_historySumSquares = 0.0;
    double m_currentGain = 1.0;
};

class AudioFrontendAnalyzer final
{
public:
    static AudioFrontendAnalysis analyze(const QVector<float> &samples, int sampleRate);
    static QString noiseRiskLabel(NoiseRisk risk);
    static QJsonObject toJson(const AudioFrontendAnalysis &analysis);

private:
    AudioFrontendAnalyzer() = default;
};
