#include "ui/theme/LiveGameDesignTokens.hpp"

#include <QtGlobal>

namespace livegame::ui
{

QColor LiveGameDesignTokens::canvas()
{
    return QColor(QStringLiteral("#0F1115"));
}

QColor LiveGameDesignTokens::canvasRaised()
{
    return QColor(QStringLiteral("#111722"));
}

QColor LiveGameDesignTokens::surface1()
{
    return QColor(QStringLiteral("#151922"));
}

QColor LiveGameDesignTokens::surface2()
{
    return QColor(QStringLiteral("#1B2230"));
}

QColor LiveGameDesignTokens::surface3()
{
    return QColor(QStringLiteral("#232C3C"));
}

QColor LiveGameDesignTokens::borderSubtle()
{
    return QColor(QStringLiteral("#2A3242"));
}

QColor LiveGameDesignTokens::borderStrong()
{
    return QColor(QStringLiteral("#5C6D8C"));
}

QColor LiveGameDesignTokens::textPrimary()
{
    return QColor(QStringLiteral("#F5F7FA"));
}

QColor LiveGameDesignTokens::textSecondary()
{
    return QColor(QStringLiteral("#B6C0CF"));
}

QColor LiveGameDesignTokens::textTertiary()
{
    return QColor(QStringLiteral("#7F8A9D"));
}

QColor LiveGameDesignTokens::brand()
{
    return QColor(QStringLiteral("#675CFF"));
}

QColor LiveGameDesignTokens::brandHover()
{
    return QColor(QStringLiteral("#5E55F3"));
}

QColor LiveGameDesignTokens::success()
{
    return QColor(QStringLiteral("#3FCB8E"));
}

QColor LiveGameDesignTokens::warning()
{
    return QColor(QStringLiteral("#E2B35A"));
}

QColor LiveGameDesignTokens::danger()
{
    return QColor(QStringLiteral("#E86C6C"));
}

int LiveGameDesignTokens::radiusSmall()
{
    return 8;
}

int LiveGameDesignTokens::radiusMedium()
{
    return 12;
}

int LiveGameDesignTokens::radiusLarge()
{
    return 16;
}

int LiveGameDesignTokens::radiusExtraLarge()
{
    return 20;
}

int LiveGameDesignTokens::space(const int step)
{
    return qMax(0, step) * 4;
}

QFont LiveGameDesignTokens::uiFont(const int pixelSize, const int weight)
{
    QFont font(QStringLiteral("Inter"));
    font.setFamilies({QStringLiteral("Inter"),
                      QStringLiteral("IBM Plex Sans Arabic"),
                      QStringLiteral("Noto Sans Arabic"),
                      QStringLiteral("Segoe UI"),
                      QStringLiteral("Tahoma")});
    font.setPixelSize(pixelSize);
    font.setWeight(static_cast<QFont::Weight>(weight));
    font.setLetterSpacing(QFont::PercentageSpacing, 100);
    return font;
}

QFont LiveGameDesignTokens::monoFont(const int pixelSize, const int weight)
{
    QFont font(QStringLiteral("IBM Plex Mono"));
    font.setFamilies({QStringLiteral("IBM Plex Mono"),
                      QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas")});
    font.setPixelSize(pixelSize);
    font.setWeight(static_cast<QFont::Weight>(weight));
    font.setLetterSpacing(QFont::PercentageSpacing, 100);
    return font;
}

QColor withAlpha(QColor color, const qreal alpha)
{
    color.setAlphaF(qBound(0.0, alpha, 1.0));
    return color;
}

QColor mixColors(const QColor &from, const QColor &to, const qreal amount)
{
    const qreal t = qBound(0.0, amount, 1.0);
    return QColor::fromRgbF(from.redF() + ((to.redF() - from.redF()) * t),
                            from.greenF() + ((to.greenF() - from.greenF()) * t),
                            from.blueF() + ((to.blueF() - from.blueF()) * t),
                            from.alphaF() + ((to.alphaF() - from.alphaF()) * t));
}

} // namespace livegame::ui
