#include "ui/theme/NineSlicePainter.hpp"

#include <QDebug>
#include <QSet>

#include <array>

namespace livegame::ui
{

namespace
{

struct NineSliceGrid
{
    std::array<int, 4> sx;
    std::array<int, 4> sy;
    std::array<int, 4> tx;
    std::array<int, 4> ty;
};

bool makeGrid(const QRect &target,
              const QSize &sourceSize,
              const QMargins &sourceMargins,
              const QMargins &targetMargins,
              NineSliceGrid &grid)
{
    const int sourceWidth = sourceSize.width();
    const int sourceHeight = sourceSize.height();
    if (target.isEmpty() || sourceWidth <= 0 || sourceHeight <= 0)
    {
        return false;
    }

    const int sourceLeft = qBound(0, sourceMargins.left(), sourceWidth / 2);
    const int sourceTop = qBound(0, sourceMargins.top(), sourceHeight / 2);
    const int sourceRight = qBound(0, sourceMargins.right(), sourceWidth - sourceLeft);
    const int sourceBottom = qBound(0, sourceMargins.bottom(), sourceHeight - sourceTop);

    const int targetLeft = qBound(0, targetMargins.left(), target.width() / 2);
    const int targetTop = qBound(0, targetMargins.top(), target.height() / 2);
    const int targetRight = qBound(0, targetMargins.right(), target.width() - targetLeft);
    const int targetBottom = qBound(0, targetMargins.bottom(), target.height() - targetTop);

    grid.sx = {0, sourceLeft, sourceWidth - sourceRight, sourceWidth};
    grid.sy = {0, sourceTop, sourceHeight - sourceBottom, sourceHeight};
    grid.tx = {target.left(), target.left() + targetLeft, target.right() + 1 - targetRight, target.right() + 1};
    grid.ty = {target.top(), target.top() + targetTop, target.bottom() + 1 - targetBottom, target.bottom() + 1};
    return true;
}

void drawGrid(QPainter &painter,
              const QPixmap &source,
              const NineSliceGrid &grid,
              const bool drawCenter)
{
    for (int row = 0; row < 3; ++row)
    {
        for (int col = 0; col < 3; ++col)
        {
            if (!drawCenter && row == 1 && col == 1)
            {
                continue;
            }

            const QRect sourceRect(QPoint(grid.sx[col], grid.sy[row]),
                                   QPoint(grid.sx[col + 1] - 1, grid.sy[row + 1] - 1));
            const QRect targetRect(QPoint(grid.tx[col], grid.ty[row]),
                                   QPoint(grid.tx[col + 1] - 1, grid.ty[row + 1] - 1));
            if (!sourceRect.isEmpty() && !targetRect.isEmpty())
            {
                painter.drawPixmap(targetRect, source, sourceRect);
            }
        }
    }
}

} // namespace

void drawNineSlice(QPainter &painter, const QRect &target, const QPixmap &source, const QMargins &margins)
{
    if (target.isEmpty() || source.isNull())
    {
        return;
    }

    const QSizeF sourceSize = source.deviceIndependentSize();
    const int sourceWidth = qRound(sourceSize.width());
    const int sourceHeight = qRound(sourceSize.height());
    if (sourceWidth <= 0 || sourceHeight <= 0)
    {
        return;
    }

    const bool oldSmooth = painter.testRenderHint(QPainter::SmoothPixmapTransform);
    const bool needsSmooth = source.devicePixelRatio() != painter.device()->devicePixelRatioF();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, needsSmooth);

    NineSliceGrid grid;
    if (makeGrid(target, QSize(sourceWidth, sourceHeight), margins, margins, grid))
    {
        drawGrid(painter, source, grid, true);
    }

    painter.setRenderHint(QPainter::SmoothPixmapTransform, oldSmooth);
}

void drawNineSliceFrame(QPainter &painter,
                        const QRect &target,
                        const QPixmap &source,
                        const QMargins &sourceMargins,
                        const QMargins &targetMargins)
{
    if (target.isEmpty() || source.isNull())
    {
        return;
    }

    const QSizeF sourceSizeF = source.deviceIndependentSize();
    const QSize sourceSize(qRound(sourceSizeF.width()), qRound(sourceSizeF.height()));
    NineSliceGrid grid;
    if (!makeGrid(target, sourceSize, sourceMargins, targetMargins, grid))
    {
        return;
    }

    const bool oldSmooth = painter.testRenderHint(QPainter::SmoothPixmapTransform);
    const bool needsSmooth = source.devicePixelRatio() != painter.device()->devicePixelRatioF();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, needsSmooth);
    static QSet<QString> loggedFrameDraws;
    const QString logKey = QStringLiteral("%1x%2-%3x%4-sm%5,%6,%7,%8-tm%9,%10,%11,%12")
                               .arg(sourceSize.width())
                               .arg(sourceSize.height())
                               .arg(target.width())
                               .arg(target.height())
                               .arg(sourceMargins.left())
                               .arg(sourceMargins.top())
                               .arg(sourceMargins.right())
                               .arg(sourceMargins.bottom())
                               .arg(targetMargins.left())
                               .arg(targetMargins.top())
                               .arg(targetMargins.right())
                               .arg(targetMargins.bottom());
    if (!loggedFrameDraws.contains(logKey) && loggedFrameDraws.size() < 80)
    {
        loggedFrameDraws.insert(logKey);
        qInfo().noquote() << QStringLiteral("MEDIEVAL_NINESLICE_DRAW mode=frame target=%1x%2 source=%3x%4 source_margins=%5,%6,%7,%8 target_margins=%9,%10,%11,%12")
                                  .arg(target.width())
                                  .arg(target.height())
                                  .arg(sourceSize.width())
                                  .arg(sourceSize.height())
                                  .arg(sourceMargins.left())
                                  .arg(sourceMargins.top())
                                  .arg(sourceMargins.right())
                                  .arg(sourceMargins.bottom())
                                  .arg(targetMargins.left())
                                  .arg(targetMargins.top())
                                  .arg(targetMargins.right())
                                  .arg(targetMargins.bottom());
    }
    drawGrid(painter, source, grid, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, oldSmooth);
}

} // namespace livegame::ui
