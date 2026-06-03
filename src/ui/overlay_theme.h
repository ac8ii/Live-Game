#pragma once

#include <QColor>
#include <QMargins>
#include <QString>
#include <QStringList>

#include "core/config_manager.h"

class QPainter;
class QRectF;

enum class OverlayOrnamentType
{
    None,
    Hearts,
    Stars,
    Planets,
    Clouds,
    Sakura,
    Neon,
    Elegant
};

enum class OverlayPanelStyleVariant
{
    Glass,
    Soft,
    Midnight,
    Cosmic,
    Mist,
    Neon,
    Refined
};

struct OverlayTheme
{
    QString id;
    QString name;
    QColor backgroundColor;
    QColor borderColor;
    QColor textColor;
    QColor ornamentColor;
    QColor accentColor;
    QColor innerOutlineColor;
    QColor textShadowColor;
    int borderWidth = 1;
    int cornerRadius = 18;
    int horizontalPadding = 18;
    int verticalPadding = 12;
    int fontWeight = 600;
    int ornamentDensity = 0;
    qreal opacity = 0.90;
    bool textShadowEnabled = false;
    bool showDecorations = false;
    bool innerOutlineEnabled = false;
    bool compactPadding = false;
    OverlayOrnamentType ornamentType = OverlayOrnamentType::None;
    OverlayPanelStyleVariant panelStyleVariant = OverlayPanelStyleVariant::Glass;
};

class OverlayThemeManager final
{
public:
    static QString defaultThemeId();
    static QStringList builtInThemeIds();
    static QString displayNameForId(const QString &themeId);
    static QString defaultSizePresetId();
    static QStringList builtInSizePresetIds();
    static QString displayNameForSizePresetId(const QString &sizePresetId);
    static OverlayTheme presetForId(const QString &themeId);
    static OverlayTheme resolve(const AppSettings &settings);
    static qreal resolvedSizeScale(const AppSettings &settings);
    static int resolvedOverlayFontSize(const AppSettings &settings);
    static int resolvedOverlayWidth(const AppSettings &settings);
    static int resolvedMinimumContentWidth(const AppSettings &settings);
    static int resolvedMinimumOverlayHeight(const AppSettings &settings);
    static QMargins chromeMarginsFor(const OverlayTheme &theme, int contentWidth, int lineCount);
    static void paintPanel(QPainter *painter,
                           const QRectF &rect,
                           const OverlayTheme &theme,
                           const QMargins &chromeMargins = QMargins());
};
