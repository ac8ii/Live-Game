#pragma once

#include <QList>

#include "visual/visual_frame.h"
#include "visual/visual_region.h"

class VisualRegionDetector final
{
public:
    QList<VisualRegion> detectRegions(const VisualFrame &frame) const;

private:
    VisualRegion buildRegion(const VisualFrame &frame,
                             VisualTextType type,
                             const QRect &rect,
                             double confidence) const;
    double regionScore(const QImage &image, const QRect &rect) const;
};

