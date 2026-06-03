#pragma once

#include <QColor>
#include <QFont>
#include <QHash>
#include <QPixmap>
#include <QString>

namespace livegame::ui
{

class MedievalTheme final
{
public:
    enum class ColorRole
    {
        BackgroundDark,
        PanelDark,
        WindowBackground,
        PanelDeep,
        PanelRaised,
        PanelSoft,
        IronDark,
        IronEdge,
        OldGold,
        BorderIron,
        BorderGoldDim,
        GoldText,
        Parchment,
        ParchmentBase,
        ParchmentSoft,
        Gold,
        TextPrimary,
        TextMuted,
        TextDim,
        TextOnParchment,
        ParchmentText,
        ParchmentMutedText,
        AccentRed,
        AccentCrimson,
        AccentGreen,
        HoverGlow
    };

    enum class FontRole
    {
        TitleFont,
        ButtonFont,
        BodyFont,
        ArabicBodyFont
    };

    static MedievalTheme &instance();

    QPixmap pixmap(const QString &name) const;
    QColor color(ColorRole role) const;
    QFont font(FontRole role) const;
    int scale(int value) const;

    QString path(const QString &name) const;

private:
    MedievalTheme();

    QHash<QString, QString> m_paths;
    mutable QHash<QString, QPixmap> m_pixmapCache;
};

} // namespace livegame::ui
