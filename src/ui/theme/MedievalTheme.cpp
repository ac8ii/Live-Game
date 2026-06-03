#include "ui/theme/MedievalTheme.hpp"

#include <QApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QScreen>

namespace livegame::ui
{

MedievalTheme &MedievalTheme::instance()
{
    static MedievalTheme theme;
    return theme;
}

MedievalTheme::MedievalTheme()
{
    const auto add = [this](const QString &name, const QString &path) {
        m_paths.insert(name,
                       path.startsWith(QStringLiteral("ui/"))
                           ? QStringLiteral(":/") + path
                           : QStringLiteral(":/ui/medieval/") + path);
    };

    add(QStringLiteral("button.start.idle"), QStringLiteral("ui/fantasy/buttons/start_idle.png"));
    add(QStringLiteral("button.start.hover"), QStringLiteral("ui/fantasy/buttons/start_hover.png"));
    add(QStringLiteral("button.start.pressed"), QStringLiteral("ui/fantasy/buttons/start_pressed.png"));
    add(QStringLiteral("button.start.disabled"), QStringLiteral("ui/fantasy/buttons/start_disabled.png"));
    add(QStringLiteral("button.mode.idle"), QStringLiteral("ui/fantasy/buttons/secondary_idle.png"));
    add(QStringLiteral("button.mode.active"), QStringLiteral("ui/fantasy/buttons/secondary_checked.png"));
    add(QStringLiteral("button.mode.hover"), QStringLiteral("ui/fantasy/buttons/secondary_hover.png"));
    add(QStringLiteral("button.small.idle"), QStringLiteral("ui/fantasy/buttons/secondary_idle.png"));
    add(QStringLiteral("button.small.hover"), QStringLiteral("ui/fantasy/buttons/secondary_hover.png"));
    add(QStringLiteral("button.small.pressed"), QStringLiteral("ui/fantasy/buttons/secondary_pressed.png"));

    add(QStringLiteral("panel.sidebar"), QStringLiteral("ui/fantasy/frame/sidebar_frame.png"));
    add(QStringLiteral("panel.main"), QStringLiteral("ui/fantasy/frame/center_frame.png"));
    add(QStringLiteral("panel.parchment"), QStringLiteral("ui/fantasy/panels/parchment_context.png"));
    add(QStringLiteral("panel.translationLog"), QStringLiteral("ui/fantasy/frame/translation_log_frame.png"));
    add(QStringLiteral("panel.stone"), QStringLiteral("ui/fantasy/panels/inner_panel.png"));
    add(QStringLiteral("panel.dark"), QStringLiteral("ui/fantasy/frame/outer_shell_frame.png"));
    add(QStringLiteral("panel.activity"), QStringLiteral("ui/fantasy/panels/activity_panel.png"));

    add(QStringLiteral("decoration.bottomFooter"), QStringLiteral("ui/fantasy/accents/title_strip.png"));
    add(QStringLiteral("decoration.topBanner"), QStringLiteral("ui/fantasy/accents/crimson_banner.png"));
    add(QStringLiteral("decoration.footerCenterCloth"), QStringLiteral("ui/fantasy/accents/crimson_banner.png"));
    add(QStringLiteral("decoration.dividerGold"), QStringLiteral("ui/fantasy/accents/gold_rule.png"));
    add(QStringLiteral("decoration.dividerIron"), QStringLiteral("ui/fantasy/accents/iron_divider.png"));
}

QPixmap MedievalTheme::pixmap(const QString &name) const
{
    if (m_pixmapCache.contains(name))
    {
        return m_pixmapCache.value(name);
    }

    const QString resourcePath = path(name);
    QPixmap loaded;
    if (!resourcePath.isEmpty())
    {
        loaded.load(resourcePath);
    }
    if (loaded.isNull())
    {
        qWarning().noquote() << QStringLiteral("MEDIEVAL_ASSET_MISSING role=%1 path='%2'").arg(name, resourcePath);
    }
    else
    {
        const QSize size = loaded.deviceIndependentSize().toSize();
        qInfo().noquote() << QStringLiteral("MEDIEVAL_ASSET_LOADED role=%1 path='%2' size=%3x%4 alpha=%5")
                                  .arg(name,
                                       resourcePath,
                                       QString::number(size.width()),
                                       QString::number(size.height()),
                                       loaded.hasAlphaChannel() ? QStringLiteral("true") : QStringLiteral("false"));
    }
    m_pixmapCache.insert(name, loaded);
    return loaded;
}

QColor MedievalTheme::color(const ColorRole role) const
{
    switch (role)
    {
    case ColorRole::BackgroundDark:
    case ColorRole::WindowBackground:
        return QColor(QStringLiteral("#070605"));
    case ColorRole::PanelDark:
        return QColor(QStringLiteral("#15110D"));
    case ColorRole::PanelDeep:
        return QColor(QStringLiteral("#070504"));
    case ColorRole::PanelRaised:
        return QColor(QStringLiteral("#21170F"));
    case ColorRole::PanelSoft:
        return QColor(QStringLiteral("#2A1A11"));
    case ColorRole::IronDark:
        return QColor(QStringLiteral("#171615"));
    case ColorRole::IronEdge:
    case ColorRole::BorderIron:
        return QColor(QStringLiteral("#3C3933"));
    case ColorRole::OldGold:
    case ColorRole::BorderGoldDim:
        return QColor(QStringLiteral("#9E7840"));
    case ColorRole::GoldText:
        return QColor(QStringLiteral("#D2A75A"));
    case ColorRole::Parchment:
    case ColorRole::ParchmentSoft:
        return QColor(QStringLiteral("#D0B27A"));
    case ColorRole::ParchmentBase:
        return QColor(QStringLiteral("#B8945D"));
    case ColorRole::Gold:
        return QColor(QStringLiteral("#CFA258"));
    case ColorRole::TextPrimary:
        return QColor(QStringLiteral("#F3E5C3"));
    case ColorRole::TextMuted:
        return QColor(QStringLiteral("#C6B894"));
    case ColorRole::TextDim:
        return QColor(QStringLiteral("#7E7666"));
    case ColorRole::TextOnParchment:
    case ColorRole::ParchmentText:
        return QColor(QStringLiteral("#24180F"));
    case ColorRole::ParchmentMutedText:
        return QColor(QStringLiteral("#5E4A31"));
    case ColorRole::AccentRed:
    case ColorRole::AccentCrimson:
        return QColor(QStringLiteral("#8E2634"));
    case ColorRole::AccentGreen:
        return QColor(QStringLiteral("#3FA65A"));
    case ColorRole::HoverGlow:
        return QColor(QStringLiteral("#D5AE62"));
    }
    return QColor(QStringLiteral("#E8D7B0"));
}

QFont MedievalTheme::font(const FontRole role) const
{
    QFont resolved;
    switch (role)
    {
    case FontRole::TitleFont:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI Semibold"), QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(16);
        resolved.setWeight(QFont::Bold);
        break;
    case FontRole::ButtonFont:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI Semibold"), QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::DemiBold);
        break;
    case FontRole::BodyFont:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::Medium);
        break;
    case FontRole::ArabicBodyFont:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans Arabic"), QStringLiteral("Tahoma")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::Medium);
        break;
    }
    return resolved;
}

int MedievalTheme::scale(const int value) const
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    const qreal factor = screen != nullptr ? screen->devicePixelRatio() : 1.0;
    return qMax(1, qRound(value * factor));
}

QString MedievalTheme::path(const QString &name) const
{
    return m_paths.value(name);
}

} // namespace livegame::ui
