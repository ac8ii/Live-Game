#include "ui/overlay_theme.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRectF>
#include <QtMath>

namespace
{

QString normalizedThemeId(QString themeId)
{
    themeId = themeId.trimmed().toCaseFolded();
    return themeId.isEmpty() ? QStringLiteral("elegant") : themeId;
}

QString normalizedSizePresetId(QString sizePresetId)
{
    sizePresetId = sizePresetId.trimmed().toCaseFolded();
    if (sizePresetId == QStringLiteral("small")
        || sizePresetId == QStringLiteral("medium")
        || sizePresetId == QStringLiteral("large"))
    {
        return sizePresetId;
    }

    return QStringLiteral("large");
}

qreal sizeScaleForId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return 0.96;
    }
    if (normalized == QStringLiteral("medium"))
    {
        return 1.05;
    }
    return 1.17;
}

int fontSizeForId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return 28;
    }
    if (normalized == QStringLiteral("medium"))
    {
        return 35;
    }
    return 43;
}

int overlayWidthForId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return 1180;
    }
    if (normalized == QStringLiteral("medium"))
    {
        return 1320;
    }
    return 1480;
}

int minimumContentWidthForId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return 192;
    }
    if (normalized == QStringLiteral("medium"))
    {
        return 240;
    }
    return 296;
}

int minimumOverlayHeightForId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return 68;
    }
    if (normalized == QStringLiteral("medium"))
    {
        return 80;
    }
    return 93;
}

QColor withOpacity(QColor color, const qreal opacity)
{
    color.setAlphaF(qBound(0.0, color.alphaF() * opacity, 1.0));
    return color;
}

QColor mixColors(const QColor &left, const QColor &right, const qreal ratio)
{
    const qreal boundedRatio = qBound(0.0, ratio, 1.0);
    const qreal inverse = 1.0 - boundedRatio;
    return QColor::fromRgbF((left.redF() * inverse) + (right.redF() * boundedRatio),
                            (left.greenF() * inverse) + (right.greenF() * boundedRatio),
                            (left.blueF() * inverse) + (right.blueF() * boundedRatio),
                            (left.alphaF() * inverse) + (right.alphaF() * boundedRatio));
}

QPainterPath heartPath(const QPointF &center, const qreal size)
{
    const qreal radius = size * 0.24;
    QPainterPath path;
    path.moveTo(center.x(), center.y() + size * 0.28);
    path.cubicTo(center.x() - size * 0.52,
                 center.y() - size * 0.08,
                 center.x() - size * 0.50,
                 center.y() - size * 0.56,
                 center.x(),
                 center.y() - size * 0.22);
    path.cubicTo(center.x() + size * 0.50,
                 center.y() - size * 0.56,
                 center.x() + size * 0.52,
                 center.y() - size * 0.08,
                 center.x(),
                 center.y() + size * 0.28);
    Q_UNUSED(radius);
    return path;
}

QPainterPath starPath(const QPointF &center, const qreal radius)
{
    QPainterPath path;
    for (int pointIndex = 0; pointIndex < 8; ++pointIndex)
    {
        const qreal angleDegrees = -90.0 + (45.0 * pointIndex);
        const qreal angleRadians = qDegreesToRadians(angleDegrees);
        const qreal pointRadius = (pointIndex % 2 == 0) ? radius : radius * 0.42;
        const QPointF point(center.x() + qCos(angleRadians) * pointRadius,
                            center.y() + qSin(angleRadians) * pointRadius);
        if (pointIndex == 0)
        {
            path.moveTo(point);
        }
        else
        {
            path.lineTo(point);
        }
    }
    path.closeSubpath();
    return path;
}

QPainterPath cloudPath(const QPointF &anchor, const qreal size)
{
    QPainterPath path;
    path.moveTo(anchor.x() - size * 0.52, anchor.y() + size * 0.10);
    path.cubicTo(anchor.x() - size * 0.58,
                 anchor.y() - size * 0.02,
                 anchor.x() - size * 0.50,
                 anchor.y() - size * 0.18,
                 anchor.x() - size * 0.36,
                 anchor.y() - size * 0.16);
    path.cubicTo(anchor.x() - size * 0.34,
                 anchor.y() - size * 0.34,
                 anchor.x() - size * 0.16,
                 anchor.y() - size * 0.42,
                 anchor.x() - size * 0.02,
                 anchor.y() - size * 0.30);
    path.cubicTo(anchor.x() + size * 0.04,
                 anchor.y() - size * 0.48,
                 anchor.x() + size * 0.28,
                 anchor.y() - size * 0.42,
                 anchor.x() + size * 0.34,
                 anchor.y() - size * 0.24);
    path.cubicTo(anchor.x() + size * 0.52,
                 anchor.y() - size * 0.26,
                 anchor.x() + size * 0.62,
                 anchor.y() - size * 0.04,
                 anchor.x() + size * 0.50,
                 anchor.y() + size * 0.10);
    path.cubicTo(anchor.x() + size * 0.44,
                 anchor.y() + size * 0.20,
                 anchor.x() + size * 0.26,
                 anchor.y() + size * 0.20,
                 anchor.x() + size * 0.16,
                 anchor.y() + size * 0.14);
    path.cubicTo(anchor.x() + size * 0.06,
                 anchor.y() + size * 0.22,
                 anchor.x() - size * 0.16,
                 anchor.y() + size * 0.23,
                 anchor.x() - size * 0.28,
                 anchor.y() + size * 0.14);
    path.cubicTo(anchor.x() - size * 0.40,
                 anchor.y() + size * 0.20,
                 anchor.x() - size * 0.56,
                 anchor.y() + size * 0.18,
                 anchor.x() - size * 0.52,
                 anchor.y() + size * 0.10);
    path.closeSubpath();
    return path;
}

void drawCloud(QPainter *painter,
               const QPointF &anchor,
               const qreal size,
               const QColor &fillColor,
               const QColor &outlineColor)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QPainterPath path = cloudPath(anchor, size);

    painter->setPen(Qt::NoPen);
    painter->setBrush(fillColor);
    painter->drawPath(path);

    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(withOpacity(outlineColor, 0.82), qMax<qreal>(0.9, size * 0.042)));
    painter->drawPath(path);
    painter->restore();
}

QRectF textSafeRectFor(const QRectF &rect, const QMargins &chromeMargins)
{
    if (!rect.isValid())
    {
        return {};
    }

    if (chromeMargins.left() <= 0
        && chromeMargins.top() <= 0
        && chromeMargins.right() <= 0
        && chromeMargins.bottom() <= 0)
    {
        return {};
    }

    const QRectF safeRect = rect.adjusted(chromeMargins.left(),
                                          chromeMargins.top(),
                                          -chromeMargins.right(),
                                          -chromeMargins.bottom());
    if (safeRect.width() <= 1.0 || safeRect.height() <= 1.0)
    {
        return {};
    }

    if (safeRect.width() >= rect.width() - 0.5 || safeRect.height() >= rect.height() - 0.5)
    {
        return {};
    }

    return safeRect;
}

QPainterPath cloudEdgeClipPath(const QPainterPath &surfacePath, const QRectF &textSafeRect)
{
    if (!textSafeRect.isValid())
    {
        return surfacePath;
    }

    QPainterPath safePath;
    safePath.addRect(textSafeRect);

    const QPainterPath clipPath = surfacePath.subtracted(safePath);
    return clipPath.isEmpty() ? surfacePath : clipPath;
}

void drawCloudBackdrop(QPainter *painter, const QRectF &rect, const OverlayTheme &theme, const QPainterPath &cloudClipPath)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setClipPath(cloudClipPath);

    const QColor mistBandColor = withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.58), 0.30);
    const QColor cloudFill = withOpacity(mixColors(theme.ornamentColor, QColor(255, 255, 255, 255), 0.56), 0.38);
    const QColor cloudOutline = withOpacity(mixColors(theme.borderColor, QColor(255, 255, 255, 255), 0.66), 0.20);

    QLinearGradient mist(rect.left(), rect.top(), rect.left(), rect.bottom());
    mist.setColorAt(0.0, mistBandColor);
    mist.setColorAt(0.38, withOpacity(mixColors(theme.accentColor, QColor(255, 255, 255, 255), 0.12), 0.12));
    mist.setColorAt(0.74, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.30), 0.16));
    mist.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter->fillRect(rect, mist);

    const qreal majorSize = qBound<qreal>(104.0, rect.width() * 0.255, 164.0);
    const qreal minorSize = qBound<qreal>(80.0, rect.width() * 0.194, 122.0);
    drawCloud(painter,
              QPointF(rect.left() + majorSize * 0.42, rect.top() + majorSize * 0.30),
              majorSize,
              cloudFill,
              cloudOutline);
    drawCloud(painter,
              QPointF(rect.right() - majorSize * 0.44, rect.top() + majorSize * 0.26),
              majorSize * 0.94,
              withOpacity(mixColors(cloudFill, QColor(255, 255, 255, 255), 0.18), 0.92),
              cloudOutline);
    drawCloud(painter,
              QPointF(rect.left() + minorSize * 0.46, rect.bottom() - minorSize * 0.24),
              minorSize,
              withOpacity(cloudFill, 0.72),
              withOpacity(cloudOutline, 0.78));
    drawCloud(painter,
              QPointF(rect.right() - minorSize * 0.40, rect.bottom() - minorSize * 0.18),
              minorSize * 0.88,
              withOpacity(cloudFill, 0.66),
              withOpacity(cloudOutline, 0.74));

    painter->restore();
}

void drawPlanet(QPainter *painter, const QPointF &center, const qreal radius, const QColor &fillColor, const QColor &ringColor)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fillColor);
    painter->drawEllipse(center, radius, radius);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(ringColor, qMax<qreal>(1.0, radius * 0.18)));
    painter->drawEllipse(QRectF(center.x() - radius * 1.45,
                                center.y() - radius * 0.55,
                                radius * 2.9,
                                radius * 1.1));
    painter->restore();
}

void drawSakura(QPainter *painter, const QPointF &center, const qreal radius, const QColor &color)
{
    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    for (int petalIndex = 0; petalIndex < 5; ++petalIndex)
    {
        painter->save();
        painter->translate(center);
        painter->rotate(petalIndex * 72.0);
        painter->drawEllipse(QRectF(-radius * 0.22, -radius * 0.92, radius * 0.44, radius * 0.92));
        painter->restore();
    }
    painter->setBrush(mixColors(color, QColor(255, 255, 255, 220), 0.24));
    painter->drawEllipse(center, radius * 0.18, radius * 0.18);
    painter->restore();
}

void drawElegantCorner(QPainter *painter, const QRectF &rect, const QColor &color, const qreal inset, const qreal length)
{
    painter->save();
    painter->setPen(QPen(color, 1.2));
    painter->drawLine(QPointF(rect.left() + inset, rect.top() + inset),
                      QPointF(rect.left() + inset + length, rect.top() + inset));
    painter->drawLine(QPointF(rect.left() + inset, rect.top() + inset),
                      QPointF(rect.left() + inset, rect.top() + inset + length));
    painter->drawLine(QPointF(rect.right() - inset, rect.top() + inset),
                      QPointF(rect.right() - inset - length, rect.top() + inset));
    painter->drawLine(QPointF(rect.right() - inset, rect.top() + inset),
                      QPointF(rect.right() - inset, rect.top() + inset + length));
    painter->drawLine(QPointF(rect.left() + inset, rect.bottom() - inset),
                      QPointF(rect.left() + inset + length, rect.bottom() - inset));
    painter->drawLine(QPointF(rect.left() + inset, rect.bottom() - inset),
                      QPointF(rect.left() + inset, rect.bottom() - inset - length));
    painter->drawLine(QPointF(rect.right() - inset, rect.bottom() - inset),
                      QPointF(rect.right() - inset - length, rect.bottom() - inset));
    painter->drawLine(QPointF(rect.right() - inset, rect.bottom() - inset),
                      QPointF(rect.right() - inset, rect.bottom() - inset - length));
    painter->restore();
}

QList<OverlayTheme> builtInThemes()
{
    return {
        OverlayTheme{
            QStringLiteral("hearts"),
            QStringLiteral("Hearts"),
            QColor(245, 205, 220, 220),
            QColor(239, 128, 172, 236),
            QColor(99, 22, 56),
            QColor(236, 93, 145, 220),
            QColor(255, 255, 255, 210),
            QColor(255, 255, 255, 96),
            QColor(255, 255, 255, 96),
            2,
            24,
            24,
            16,
            600,
            2,
            0.94,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Hearts,
            OverlayPanelStyleVariant::Soft
        },
        OverlayTheme{
            QStringLiteral("stars"),
            QStringLiteral("Stars"),
            QColor(10, 16, 28, 228),
            QColor(230, 204, 118, 232),
            QColor(248, 248, 245),
            QColor(255, 242, 190, 220),
            QColor(88, 120, 214, 190),
            QColor(255, 255, 255, 42),
            QColor(0, 0, 0, 0),
            2,
            22,
            23,
            15,
            700,
            3,
            0.92,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Stars,
            OverlayPanelStyleVariant::Midnight
        },
        OverlayTheme{
            QStringLiteral("planets"),
            QStringLiteral("Planets"),
            QColor(33, 28, 72, 224),
            QColor(118, 164, 255, 220),
            QColor(239, 245, 255),
            QColor(140, 195, 255, 210),
            QColor(196, 147, 255, 196),
            QColor(255, 255, 255, 38),
            QColor(0, 0, 0, 0),
            2,
            24,
            24,
            15,
            600,
            2,
            0.92,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Planets,
            OverlayPanelStyleVariant::Cosmic
        },
        OverlayTheme{
            QStringLiteral("clouds"),
            QStringLiteral("Clouds"),
            QColor(201, 230, 255, 246),
            QColor(134, 167, 200, 238),
            QColor(45, 61, 83),
            QColor(250, 253, 255, 232),
            QColor(191, 227, 255, 240),
            QColor(255, 255, 255, 144),
            QColor(255, 255, 255, 80),
            2,
            26,
            25,
            16,
            600,
            3,
            0.99,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Clouds,
            OverlayPanelStyleVariant::Mist
        },
        OverlayTheme{
            QStringLiteral("sakura"),
            QStringLiteral("Sakura"),
            QColor(252, 241, 245, 228),
            QColor(224, 164, 186, 230),
            QColor(78, 36, 56),
            QColor(232, 155, 184, 220),
            QColor(255, 255, 255, 212),
            QColor(255, 255, 255, 84),
            QColor(255, 255, 255, 84),
            2,
            25,
            24,
            16,
            600,
            3,
            0.94,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Sakura,
            OverlayPanelStyleVariant::Soft
        },
        OverlayTheme{
            QStringLiteral("neon"),
            QStringLiteral("Neon"),
            QColor(12, 14, 22, 228),
            QColor(49, 225, 255, 228),
            QColor(242, 250, 255),
            QColor(251, 65, 185, 228),
            QColor(122, 92, 255, 224),
            QColor(49, 225, 255, 86),
            QColor(40, 245, 255, 94),
            2,
            20,
            22,
            14,
            700,
            3,
            0.90,
            false,
            true,
            true,
            false,
            OverlayOrnamentType::Neon,
            OverlayPanelStyleVariant::Neon
        },
        OverlayTheme{
            QStringLiteral("elegant"),
            QStringLiteral("Elegant"),
            QColor(9, 16, 26, 214),
            QColor(245, 240, 224, 44),
            QColor(255, 255, 255),
            QColor(227, 215, 173, 180),
            QColor(194, 162, 94, 120),
            QColor(255, 255, 255, 24),
            QColor(0, 0, 0, 0),
            1,
            18,
            20,
            12,
            600,
            1,
            0.90,
            false,
            false,
            false,
            false,
            OverlayOrnamentType::Elegant,
            OverlayPanelStyleVariant::Refined
        }
    };
}

void drawOrnaments(QPainter *painter, const QRectF &rect, const OverlayTheme &theme, const QPainterPath &cloudClipPath)
{
    if (!theme.showDecorations || theme.ornamentDensity <= 0 || theme.ornamentType == OverlayOrnamentType::None)
    {
        return;
    }

    const int density = qBound(1, theme.ornamentDensity, 5);
    const qreal inset = qBound<qreal>(10.0, rect.width() * 0.035, 24.0);
    const qreal elementSize = qBound<qreal>(8.0, rect.height() * 0.12, 18.0);
    const QColor ornamentColor = withOpacity(theme.ornamentColor, 0.92);
    const QPointF topLeft(rect.left() + inset, rect.top() + inset);
    const QPointF topRight(rect.right() - inset, rect.top() + inset);
    const QPointF bottomLeft(rect.left() + inset, rect.bottom() - inset);
    const QPointF bottomRight(rect.right() - inset, rect.bottom() - inset);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    switch (theme.ornamentType)
    {
    case OverlayOrnamentType::Hearts:
        painter->setPen(Qt::NoPen);
        painter->setBrush(ornamentColor);
        painter->drawPath(heartPath(topLeft + QPointF(elementSize * 0.16, elementSize * 0.16), elementSize * 1.20));
        painter->drawPath(heartPath(topRight + QPointF(-elementSize * 0.16, elementSize * 0.11), elementSize * 1.08));
        if (density >= 2)
        {
            painter->drawPath(heartPath(bottomLeft + QPointF(elementSize * 0.10, -elementSize * 0.12), elementSize));
        }
        if (density >= 3)
        {
            painter->drawPath(heartPath(bottomRight + QPointF(-elementSize * 0.10, -elementSize * 0.10), elementSize * 0.92));
        }
        break;
    case OverlayOrnamentType::Stars:
        painter->setPen(Qt::NoPen);
        painter->setBrush(ornamentColor);
        painter->drawPath(starPath(topLeft, elementSize * 0.66));
        painter->drawPath(starPath(topRight, elementSize * 0.58));
        if (density >= 2)
        {
            painter->drawPath(starPath(bottomLeft, elementSize * 0.54));
        }
        if (density >= 3)
        {
            painter->drawPath(starPath(bottomRight, elementSize * 0.48));
        }
        break;
    case OverlayOrnamentType::Planets:
        drawPlanet(painter, topLeft + QPointF(elementSize * 0.10, elementSize * 0.08), elementSize * 0.38, ornamentColor, theme.accentColor);
        drawPlanet(painter, topRight + QPointF(-elementSize * 0.12, elementSize * 0.06), elementSize * 0.32, mixColors(ornamentColor, theme.accentColor, 0.40), theme.borderColor);
        if (density >= 2)
        {
            drawPlanet(painter, bottomRight + QPointF(-elementSize * 0.10, -elementSize * 0.08), elementSize * 0.30, ornamentColor, theme.accentColor);
        }
        break;
    case OverlayOrnamentType::Clouds:
    {
        if (!cloudClipPath.isEmpty())
        {
            painter->setClipPath(cloudClipPath);
        }
        const QColor cloudFill = mixColors(ornamentColor, QColor(255, 255, 255, 225), 0.22);
        const QColor cloudOutline = mixColors(theme.borderColor, QColor(255, 255, 255, 240), 0.46);
        drawCloud(painter,
                  topLeft + QPointF(elementSize * 0.12, elementSize * 0.16),
                  elementSize * 1.56,
                  cloudFill,
                  cloudOutline);
        drawCloud(painter,
                  topRight + QPointF(-elementSize * 0.18, elementSize * 0.12),
                  elementSize * 1.36,
                  mixColors(cloudFill, QColor(255, 255, 255, 230), 0.24),
                  cloudOutline);
        if (density >= 2)
        {
            drawCloud(painter,
                      bottomLeft + QPointF(elementSize * 0.12, -elementSize * 0.10),
                      elementSize * 1.22,
                      cloudFill,
                      cloudOutline);
        }
        if (density >= 3)
        {
            drawCloud(painter,
                      bottomRight + QPointF(-elementSize * 0.10, -elementSize * 0.08),
                      elementSize * 1.00,
                      mixColors(cloudFill, QColor(255, 255, 255, 220), 0.18),
                      cloudOutline);
        }
        break;
    }
    case OverlayOrnamentType::Sakura:
        drawSakura(painter, topLeft + QPointF(elementSize * 0.12, elementSize * 0.12), elementSize * 0.72, ornamentColor);
        drawSakura(painter, topRight + QPointF(-elementSize * 0.12, elementSize * 0.10), elementSize * 0.60, mixColors(ornamentColor, theme.accentColor, 0.18));
        if (density >= 2)
        {
            drawSakura(painter, bottomRight + QPointF(-elementSize * 0.10, -elementSize * 0.10), elementSize * 0.54, ornamentColor);
        }
        break;
    case OverlayOrnamentType::Neon:
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(withOpacity(theme.borderColor, 0.94), qMax(1, theme.borderWidth + 1)));
        painter->drawLine(QPointF(rect.left() + inset, rect.top() + inset),
                          QPointF(rect.left() + inset + elementSize * (density + 0.5), rect.top() + inset));
        painter->drawLine(QPointF(rect.left() + inset, rect.top() + inset),
                          QPointF(rect.left() + inset, rect.top() + inset + elementSize * 0.95));
        painter->setPen(QPen(withOpacity(theme.ornamentColor, 0.94), qMax(1, theme.borderWidth + 1)));
        painter->drawLine(QPointF(rect.right() - inset, rect.top() + inset),
                          QPointF(rect.right() - inset - elementSize * (density + 0.4), rect.top() + inset));
        painter->drawLine(QPointF(rect.right() - inset, rect.bottom() - inset),
                          QPointF(rect.right() - inset - elementSize * (density + 0.2), rect.bottom() - inset));
        painter->drawLine(QPointF(rect.right() - inset, rect.bottom() - inset),
                          QPointF(rect.right() - inset, rect.bottom() - inset - elementSize * 0.95));
        break;
    case OverlayOrnamentType::Elegant:
        drawElegantCorner(painter, rect, withOpacity(theme.ornamentColor, 0.80), inset * 0.72, elementSize * 0.56);
        break;
    case OverlayOrnamentType::None:
        break;
    }

    painter->restore();
}

} // namespace

QString OverlayThemeManager::defaultThemeId()
{
    return QStringLiteral("elegant");
}

QStringList OverlayThemeManager::builtInThemeIds()
{
    QStringList ids;
    const QList<OverlayTheme> themes = builtInThemes();
    ids.reserve(themes.size());
    for (const OverlayTheme &theme : themes)
    {
        ids.append(theme.id);
    }
    return ids;
}

QString OverlayThemeManager::displayNameForId(const QString &themeId)
{
    return presetForId(themeId).name;
}

QString OverlayThemeManager::defaultSizePresetId()
{
    return QStringLiteral("large");
}

QStringList OverlayThemeManager::builtInSizePresetIds()
{
    return {QStringLiteral("small"), QStringLiteral("medium"), QStringLiteral("large")};
}

QString OverlayThemeManager::displayNameForSizePresetId(const QString &sizePresetId)
{
    const QString normalized = normalizedSizePresetId(sizePresetId);
    if (normalized == QStringLiteral("small"))
    {
        return QStringLiteral("Small");
    }
    if (normalized == QStringLiteral("medium"))
    {
        return QStringLiteral("Medium");
    }
    return QStringLiteral("Large");
}

OverlayTheme OverlayThemeManager::presetForId(const QString &themeId)
{
    const QString targetId = normalizedThemeId(themeId);
    for (const OverlayTheme &theme : builtInThemes())
    {
        if (theme.id == targetId)
        {
            return theme;
        }
    }

    return builtInThemes().back();
}

OverlayTheme OverlayThemeManager::resolve(const AppSettings &settings)
{
    OverlayTheme theme = presetForId(settings.overlayThemeId);
    const qreal sizeScale = resolvedSizeScale(settings);
    theme.cornerRadius = qBound(12, qRound(theme.cornerRadius * sizeScale), 34);
    theme.horizontalPadding = qBound(14, qRound(theme.horizontalPadding * sizeScale), 32);
    theme.verticalPadding = qBound(10, qRound(theme.verticalPadding * sizeScale), 24);
    theme.borderWidth = qBound(1, qRound(theme.borderWidth * qMax<qreal>(1.0, sizeScale * 0.92)), 6);

    return theme;
}

qreal OverlayThemeManager::resolvedSizeScale(const AppSettings &settings)
{
    return sizeScaleForId(settings.overlaySizePreset);
}

int OverlayThemeManager::resolvedOverlayFontSize(const AppSettings &settings)
{
    return fontSizeForId(settings.overlaySizePreset);
}

int OverlayThemeManager::resolvedOverlayWidth(const AppSettings &settings)
{
    return overlayWidthForId(settings.overlaySizePreset);
}

int OverlayThemeManager::resolvedMinimumContentWidth(const AppSettings &settings)
{
    return minimumContentWidthForId(settings.overlaySizePreset);
}

int OverlayThemeManager::resolvedMinimumOverlayHeight(const AppSettings &settings)
{
    return minimumOverlayHeightForId(settings.overlaySizePreset);
}

QMargins OverlayThemeManager::chromeMarginsFor(const OverlayTheme &theme, const int contentWidth, const int lineCount)
{
    int horizontal = theme.horizontalPadding;
    if (contentWidth >= 520)
    {
        horizontal += 2;
    }
    if (contentWidth >= 860)
    {
        horizontal += 2;
    }

    int vertical = theme.verticalPadding;
    if (lineCount >= 2)
    {
        vertical += 1;
    }
    if (lineCount >= 4)
    {
        vertical += 2;
    }

    if (theme.showDecorations && theme.ornamentDensity > 0)
    {
        horizontal += 2;
        vertical += 1;
    }

    return QMargins(horizontal, vertical, horizontal, vertical);
}

void OverlayThemeManager::paintPanel(QPainter *painter,
                                     const QRectF &rect,
                                     const OverlayTheme &theme,
                                     const QMargins &chromeMargins)
{
    if (painter == nullptr || !rect.isValid())
    {
        return;
    }

    const qreal radius = qBound<qreal>(12.0, static_cast<qreal>(theme.cornerRadius), 32.0);
    QPainterPath surfacePath;
    surfacePath.addRoundedRect(rect, radius, radius);
    const QPainterPath cloudsClipPath = cloudEdgeClipPath(surfacePath, textSafeRectFor(rect, chromeMargins));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient background(rect.left(), rect.top(), rect.left(), rect.bottom());
    switch (theme.panelStyleVariant)
    {
    case OverlayPanelStyleVariant::Soft:
        background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, QColor(255, 255, 255, 255), 0.12), theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.18), theme.opacity));
        break;
    case OverlayPanelStyleVariant::Midnight:
        background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, QColor(0, 0, 0, 255), 0.10), theme.opacity));
        background.setColorAt(0.55, withOpacity(theme.backgroundColor, theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.22), theme.opacity));
        break;
    case OverlayPanelStyleVariant::Cosmic:
        background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.16), theme.opacity));
        background.setColorAt(0.58, withOpacity(theme.backgroundColor, theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, QColor(6, 10, 24, 255), 0.20), theme.opacity));
        break;
    case OverlayPanelStyleVariant::Mist:
        if (theme.ornamentType == OverlayOrnamentType::Clouds)
        {
            background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, QColor(255, 255, 255, 255), 0.06), theme.opacity));
            background.setColorAt(0.52, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.10), theme.opacity));
            background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.42), theme.opacity));
        }
        else
        {
            background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, QColor(255, 255, 255, 255), 0.18), theme.opacity));
            background.setColorAt(0.54, withOpacity(theme.backgroundColor, theme.opacity));
            background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.24), theme.opacity));
        }
        break;
    case OverlayPanelStyleVariant::Neon:
        background.setColorAt(0.0, withOpacity(mixColors(theme.backgroundColor, QColor(8, 10, 14, 255), 0.06), theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.12), theme.opacity));
        break;
    case OverlayPanelStyleVariant::Refined:
        background.setColorAt(0.0, withOpacity(theme.backgroundColor, theme.opacity));
        background.setColorAt(0.52, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.08), theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, QColor(3, 7, 13, 255), 0.08), theme.opacity));
        break;
    case OverlayPanelStyleVariant::Glass:
        background.setColorAt(0.0, withOpacity(theme.backgroundColor, theme.opacity));
        background.setColorAt(1.0, withOpacity(mixColors(theme.backgroundColor, theme.accentColor, 0.14), theme.opacity));
        break;
    }

    painter->setPen(Qt::NoPen);
    painter->fillPath(surfacePath, background);

    if (theme.ornamentType == OverlayOrnamentType::Clouds)
    {
        drawCloudBackdrop(painter, rect, theme, cloudsClipPath);
    }

    const QRectF highlightRect(rect.left() + radius * 0.34,
                               rect.top() + 2.0,
                               rect.width() * 0.48,
                               qMin<qreal>(rect.height() * 0.28, 16.0));
    QLinearGradient highlight(highlightRect.topLeft(), highlightRect.topRight());
    highlight.setColorAt(0.0, withOpacity(mixColors(theme.accentColor, QColor(255, 255, 255, 255), 0.48), 0.24));
    highlight.setColorAt(0.58, withOpacity(QColor(255, 255, 255, 255), 0.08));
    highlight.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter->setBrush(highlight);
    painter->drawRoundedRect(highlightRect, highlightRect.height() * 0.5, highlightRect.height() * 0.5);

    if (theme.innerOutlineEnabled)
    {
        const QRectF innerRect = rect.adjusted(theme.borderWidth + 1.8,
                                               theme.borderWidth + 1.8,
                                               -(theme.borderWidth + 1.8),
                                               -(theme.borderWidth + 1.8));
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(withOpacity(theme.innerOutlineColor, 0.85), 1.0));
        painter->drawRoundedRect(innerRect, qMax<qreal>(6.0, radius - 3.0), qMax<qreal>(6.0, radius - 3.0));
    }

    drawOrnaments(painter, rect, theme, cloudsClipPath);

    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(withOpacity(theme.borderColor, 0.96), theme.borderWidth));
    painter->drawRoundedRect(rect, radius, radius);

    painter->restore();
}
