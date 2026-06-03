#pragma once

#include <QHash>
#include <QSet>

#include "visual/visual_region.h"

struct VisualChangeDecision
{
    bool stable = false;
    bool duplicate = false;
    QString reason;
    VisualRegion region;
};

class VisualChangeDetector final
{
public:
    VisualChangeDecision observe(const VisualRegion &region, qint64 observedAtMs);
    void markProcessedImageHash(const QString &imageHash);
    bool hasProcessedSourceTextHash(const QString &sourceTextHash) const;
    void markProcessedSourceTextHash(const QString &sourceTextHash);
    void reset();

    static constexpr qint64 StabilityWindowMs = 180;

private:
    struct RegionState
    {
        QString imageHash;
        qint64 firstObservedAtMs = 0;
        qint64 lastObservedAtMs = 0;
        int revision = 0;
    };

    QHash<QString, RegionState> m_regions;
    QSet<QString> m_processedImageHashes;
    QSet<QString> m_processedSourceTextHashes;
};

