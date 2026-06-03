#pragma once

#include <QColor>
#include <QFont>
#include <QHash>
#include <QPixmap>
#include <QString>

namespace livegame::ui
{

class PixelTheme final
{
public:
    enum class ColorRole
    {
        WindowBackground,
        SidebarBackground,
        MainPanel,
        PanelDeep,
        RaisedPanel,
        BorderDark,
        BorderIron,
        BorderGold,
        GoldText,
        ParchmentBase,
        ParchmentSoft,
        ParchmentShadow,
        ParchmentText,
        AccentCrimson,
        AccentGreen,
        TextPrimary,
        TextMuted,
        TextDim,
        ButtonWood,
        ButtonWoodLight
    };

    enum class FontRole
    {
        Title,
        Heading,
        Button,
        Body,
        ArabicBody
    };

    static PixelTheme &instance();

    QColor color(ColorRole role) const;
    QFont font(FontRole role) const;
    QPixmap pixmap(const QString &name) const;
    QString path(const QString &name) const;
    int scale(int value) const;

private:
    PixelTheme();

    QHash<QString, QString> m_paths;
    mutable QHash<QString, QPixmap> m_pixmapCache;
};

} // namespace livegame::ui
