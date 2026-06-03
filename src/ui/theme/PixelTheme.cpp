#include "ui/theme/PixelTheme.hpp"

#include <QDebug>
#include <QGuiApplication>
#include <QScreen>

namespace livegame::ui
{

PixelTheme &PixelTheme::instance()
{
    static PixelTheme theme;
    return theme;
}

PixelTheme::PixelTheme()
{
    const auto add = [this](const QString &name, const QString &path) {
        m_paths.insert(name, QStringLiteral(":/ui/medieval/") + path);
    };

    add(QStringLiteral("icon.quest"), QStringLiteral("icons/quest.png"));
    add(QStringLiteral("icon.uiGuide"), QStringLiteral("icons/ui_guide.png"));
    add(QStringLiteral("icon.world"), QStringLiteral("icons/world.png"));
    add(QStringLiteral("icon.translation"), QStringLiteral("icons/translation.png"));
    add(QStringLiteral("icon.audio"), QStringLiteral("icons/audio.png"));
}

QColor PixelTheme::color(const ColorRole role) const
{
    switch (role)
    {
    case ColorRole::WindowBackground:
        return QColor(QStringLiteral("#081018"));
    case ColorRole::SidebarBackground:
        return QColor(QStringLiteral("#101923"));
    case ColorRole::MainPanel:
        return QColor(QStringLiteral("#111C27"));
    case ColorRole::PanelDeep:
        return QColor(QStringLiteral("#070B10"));
    case ColorRole::RaisedPanel:
        return QColor(QStringLiteral("#1A2632"));
    case ColorRole::BorderDark:
        return QColor(QStringLiteral("#1A100C"));
    case ColorRole::BorderIron:
        return QColor(QStringLiteral("#4E3828"));
    case ColorRole::BorderGold:
        return QColor(QStringLiteral("#B98234"));
    case ColorRole::GoldText:
        return QColor(QStringLiteral("#E0B65B"));
    case ColorRole::ParchmentBase:
        return QColor(QStringLiteral("#B88955"));
    case ColorRole::ParchmentSoft:
        return QColor(QStringLiteral("#C19D68"));
    case ColorRole::ParchmentShadow:
        return QColor(QStringLiteral("#7B5432"));
    case ColorRole::ParchmentText:
        return QColor(QStringLiteral("#24170E"));
    case ColorRole::AccentCrimson:
        return QColor(QStringLiteral("#6A211E"));
    case ColorRole::AccentGreen:
        return QColor(QStringLiteral("#6EC06A"));
    case ColorRole::TextPrimary:
        return QColor(QStringLiteral("#F3E7CF"));
    case ColorRole::TextMuted:
        return QColor(QStringLiteral("#B8AA8E"));
    case ColorRole::TextDim:
        return QColor(QStringLiteral("#7D745F"));
    case ColorRole::ButtonWood:
        return QColor(QStringLiteral("#5A3421"));
    case ColorRole::ButtonWoodLight:
        return QColor(QStringLiteral("#8A5730"));
    }
    return QColor(QStringLiteral("#F3E7CF"));
}

QFont PixelTheme::font(const FontRole role) const
{
    QFont resolved;
    switch (role)
    {
    case FontRole::Title:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI Semibold"), QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(17);
        resolved.setWeight(QFont::Black);
        break;
    case FontRole::Heading:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI Semibold"), QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(11);
        resolved.setWeight(QFont::Bold);
        break;
    case FontRole::Button:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI Semibold"), QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::DemiBold);
        break;
    case FontRole::Body:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI"), QStringLiteral("Tahoma")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::Medium);
        break;
    case FontRole::ArabicBody:
        resolved = QFont(QStringList{QStringLiteral("Segoe UI"), QStringLiteral("Tahoma"), QStringLiteral("Arial")});
        resolved.setPointSize(10);
        resolved.setWeight(QFont::Medium);
        break;
    }
    resolved.setStyleStrategy(QFont::PreferAntialias);
    return resolved;
}

QPixmap PixelTheme::pixmap(const QString &name) const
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
        qInfo().noquote() << QStringLiteral("PIXEL_ASSET_MISSING role=%1 path='%2'").arg(name, resourcePath);
    }
    else
    {
        const QSize size = loaded.deviceIndependentSize().toSize();
        qInfo().noquote() << QStringLiteral("PIXEL_ASSET_LOADED role=%1 path='%2' size=%3x%4 alpha=%5")
                                  .arg(name,
                                       resourcePath,
                                       QString::number(size.width()),
                                       QString::number(size.height()),
                                       loaded.hasAlphaChannel() ? QStringLiteral("true") : QStringLiteral("false"));
    }
    m_pixmapCache.insert(name, loaded);
    return loaded;
}

QString PixelTheme::path(const QString &name) const
{
    return m_paths.value(name);
}

int PixelTheme::scale(const int value) const
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    const qreal factor = screen != nullptr ? screen->devicePixelRatio() : 1.0;
    return qMax(1, qRound(value * factor));
}

} // namespace livegame::ui
