#pragma once

#include <QColor>
#include <QFont>

namespace livegame::ui
{

struct LiveGameDesignTokens final
{
    static QColor canvas();
    static QColor canvasRaised();
    static QColor surface1();
    static QColor surface2();
    static QColor surface3();
    static QColor borderSubtle();
    static QColor borderStrong();
    static QColor textPrimary();
    static QColor textSecondary();
    static QColor textTertiary();
    static QColor brand();
    static QColor brandHover();
    static QColor success();
    static QColor warning();
    static QColor danger();

    static int radiusSmall();
    static int radiusMedium();
    static int radiusLarge();
    static int radiusExtraLarge();

    static int space(int step);

    static QFont uiFont(int pixelSize, int weight = QFont::Normal);
    static QFont monoFont(int pixelSize, int weight = QFont::Medium);
};

QColor withAlpha(QColor color, qreal alpha);
QColor mixColors(const QColor &from, const QColor &to, qreal amount);

} // namespace livegame::ui
