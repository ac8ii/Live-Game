#pragma once

#include <QDateTime>
#include <QImage>
#include <QMetaType>
#include <QRect>
#include <QString>

struct VisualFrame
{
    QString frameId;
    QString gameId;
    QString gameTitle;
    quintptr windowHandle = 0;
    QRect windowRect;
    QRect captureRect;
    QImage image;
    QString imageHash;
    QString visualFingerprint;
    QDateTime capturedAt;
};
Q_DECLARE_METATYPE(VisualFrame)

