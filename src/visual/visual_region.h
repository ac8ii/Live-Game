#pragma once

#include <QByteArray>
#include <QImage>
#include <QMetaType>
#include <QRect>
#include <QString>

#include "core/types.h"
#include "visual/visual_frame.h"

struct VisualRegion
{
    QString id;
    VisualTextType type = VisualTextType::Unknown;
    QRect rect;
    double confidence = 0.0;
    int revision = 0;
    QString imageHash;
};
Q_DECLARE_METATYPE(VisualRegion)

struct VisualRegionCrop
{
    QString requestId;
    VisualFrame frame;
    VisualRegion region;
    QImage image;
    QByteArray pngBytes;
    QString cropHash;
};
Q_DECLARE_METATYPE(VisualRegionCrop)

QString visualTextTypeName(VisualTextType type);
VisualTextType visualTextTypeFromName(const QString &name);
