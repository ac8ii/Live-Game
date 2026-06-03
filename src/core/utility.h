#pragma once

#include <QByteArray>
#include <QRect>
#include <QString>
#include <QVector>

#include "core/types.h"

namespace Utility
{

QByteArray encodeWavFromMonoFloat(const QVector<float> &samples, int sampleRate);
QString normalizeComparableText(QString text);
QString normalizeDisplayText(QString text);
QString serviceStateLabel(ServiceState state);
QRect computeOverlayRect(const QRect &screenGeometry, int width, int height, const QString &position);

}
