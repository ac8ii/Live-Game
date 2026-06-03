#include "visual/visual_region_detector.h"

#include <QCryptographicHash>
#include <QPoint>

#include <cmath>

#include "core/logging.h"

namespace
{
const QString kCorCategory = QStringLiteral("COR");
constexpr double kMinimumRegionConfidence = 0.58;

QString hashForRegion(const QImage &image, const QRect &rect)
{
    if (image.isNull() || !rect.isValid())
    {
        return {};
    }
    const QRect bounded = rect.intersected(QRect(QPoint(0, 0), image.size()));
    if (!bounded.isValid())
    {
        return {};
    }
    const QImage sample = image.copy(bounded)
                              .convertToFormat(QImage::Format_Grayscale8)
                              .scaled(96, 36, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    return QString::fromLatin1(
        QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(sample.constBits()), sample.sizeInBytes()),
                                 QCryptographicHash::Sha256)
            .toHex());
}
}

QList<VisualRegion> VisualRegionDetector::detectRegions(const VisualFrame &frame) const
{
    QList<VisualRegion> regions;
    if (frame.image.isNull() || frame.image.width() < 320 || frame.image.height() < 180)
    {
        logInfo(kCorCategory, QStringLiteral("COR_NO_REGION_FOUND reason=invalid_frame"));
        return regions;
    }

    const int width = frame.image.width();
    const int height = frame.image.height();
    const QRect dialogueRect(qRound(width * 0.08),
                             qRound(height * 0.58),
                             qRound(width * 0.84),
                             qRound(height * 0.32));
    const QRect choiceRect(qRound(width * 0.18),
                           qRound(height * 0.34),
                           qRound(width * 0.64),
                           qRound(height * 0.46));

    const double dialogueScore = regionScore(frame.image, dialogueRect);
    logInfo(kCorCategory,
            QStringLiteral("COR_REGION_CANDIDATE type=dialogue confidence=%1 rect=%2,%3,%4,%5")
                .arg(QString::number(dialogueScore, 'f', 2),
                     QString::number(dialogueRect.x()),
                     QString::number(dialogueRect.y()),
                     QString::number(dialogueRect.width()),
                     QString::number(dialogueRect.height())));
    if (dialogueScore >= kMinimumRegionConfidence)
    {
        regions.append(buildRegion(frame, VisualTextType::Dialogue, dialogueRect, dialogueScore));
        logInfo(kCorCategory, QStringLiteral("COR_DIALOGUE_REGION_SELECTED confidence=%1").arg(dialogueScore, 0, 'f', 2));
    }
    else
    {
        logInfo(kCorCategory, QStringLiteral("COR_REGION_REJECTED type=dialogue confidence=%1").arg(dialogueScore, 0, 'f', 2));
    }

    const double choiceScore = regionScore(frame.image, choiceRect);
    logInfo(kCorCategory,
            QStringLiteral("COR_REGION_CANDIDATE type=choice confidence=%1 rect=%2,%3,%4,%5")
                .arg(QString::number(choiceScore, 'f', 2),
                     QString::number(choiceRect.x()),
                     QString::number(choiceRect.y()),
                     QString::number(choiceRect.width()),
                     QString::number(choiceRect.height())));
    if (choiceScore >= 0.68 && choiceScore > dialogueScore + 0.06)
    {
        regions.append(buildRegion(frame, VisualTextType::Choice, choiceRect, choiceScore));
        logInfo(kCorCategory, QStringLiteral("COR_CHOICE_REGION_SELECTED confidence=%1").arg(choiceScore, 0, 'f', 2));
    }
    else
    {
        logInfo(kCorCategory, QStringLiteral("COR_REGION_REJECTED type=choice confidence=%1").arg(choiceScore, 0, 'f', 2));
    }

    if (regions.isEmpty())
    {
        logInfo(kCorCategory, QStringLiteral("COR_NO_REGION_FOUND"));
    }
    return regions;
}

VisualRegion VisualRegionDetector::buildRegion(const VisualFrame &frame,
                                               const VisualTextType type,
                                               const QRect &rect,
                                               const double confidence) const
{
    VisualRegion region;
    region.type = type;
    region.rect = rect.intersected(QRect(QPoint(0, 0), frame.image.size()));
    region.confidence = confidence;
    region.id = QStringLiteral("%1_%2_%3_%4")
                    .arg(frame.gameId.trimmed().isEmpty() ? QStringLiteral("game") : frame.gameId,
                         visualTextTypeName(type),
                         QString::number(region.rect.y()),
                         QString::number(region.rect.height()));
    region.revision = 0;
    region.imageHash = hashForRegion(frame.image, region.rect);
    return region;
}

double VisualRegionDetector::regionScore(const QImage &image, const QRect &rect) const
{
    const QRect bounded = rect.intersected(QRect(QPoint(0, 0), image.size()));
    if (!bounded.isValid())
    {
        return 0.0;
    }

    const QImage sample = image.copy(bounded)
                              .convertToFormat(QImage::Format_Grayscale8)
                              .scaled(96, 54, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    int dark = 0;
    int bright = 0;
    qint64 sum = 0;
    qint64 sumSquares = 0;
    const int count = sample.width() * sample.height();
    for (int y = 0; y < sample.height(); ++y)
    {
        const uchar *line = sample.constScanLine(y);
        for (int x = 0; x < sample.width(); ++x)
        {
            const int value = line[x];
            if (value < 58) ++dark;
            if (value > 178) ++bright;
            sum += value;
            sumSquares += value * value;
        }
    }
    if (count <= 0)
    {
        return 0.0;
    }
    const double mean = static_cast<double>(sum) / static_cast<double>(count);
    const double variance = (static_cast<double>(sumSquares) / static_cast<double>(count)) - (mean * mean);
    const double contrast = std::sqrt(qMax(0.0, variance));
    const double darkRatio = static_cast<double>(dark) / static_cast<double>(count);
    const double brightRatio = static_cast<double>(bright) / static_cast<double>(count);
    const double contrastScore = qBound(0.0, contrast / 48.0, 1.0);
    const double panelScore = qBound(0.0, darkRatio * 2.2, 1.0);
    const double textScore = qBound(0.0, brightRatio * 5.5, 1.0);
    const double meanScore = mean < 170.0 ? 0.16 : 0.0;
    return qBound(0.0, (contrastScore * 0.38) + (panelScore * 0.34) + (textScore * 0.12) + meanScore, 1.0);
}
