#pragma once

#include <QMargins>
#include <QPainter>
#include <QPixmap>
#include <QRect>

namespace livegame::ui
{

void drawNineSlice(QPainter &painter, const QRect &target, const QPixmap &source, const QMargins &margins);
void drawNineSliceFrame(QPainter &painter,
                        const QRect &target,
                        const QPixmap &source,
                        const QMargins &sourceMargins,
                        const QMargins &targetMargins);

} // namespace livegame::ui
