#pragma once

#include <QPixmap>
#include <QWidget>

#include "ui/chameleon_theme_registry.h"

class LightweightCharacterAnimation;
class QParallelAnimationGroup;
class QShowEvent;
class QVariantAnimation;

class MascotArtWidget final : public QWidget
{
    Q_OBJECT
    Q_PROPERTY(qreal entranceOpacity READ entranceOpacity WRITE setEntranceOpacity)
    Q_PROPERTY(qreal entranceScale READ entranceScale WRITE setEntranceScale)
    Q_PROPERTY(qreal entranceYOffset READ entranceYOffset WRITE setEntranceYOffset)

public:
    explicit MascotArtWidget(QWidget *parent = nullptr);

    void applyThemePack(const ChameleonThemePack &pack);
    void setArtwork(const QPixmap &pixmap);
    void setActive(bool active);
    void setPerformanceConstrained(bool constrained);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void updateAnimationState();
    void invalidateArtworkCache();
    void startEntranceAnimation();
    void startPackTransition();
    QPixmap scaledArtworkFor(const QSize &targetSize) const;
    QPixmap scaledPixmapFor(const QPixmap &pixmap, const QSize &targetSize) const;
    bool isPerformanceConstrained() const;
    int resolvedFrameIntervalMs(bool performanceConstrained) const;
    qreal entranceOpacity() const;
    void setEntranceOpacity(qreal opacity);
    qreal entranceScale() const;
    void setEntranceScale(qreal scale);
    qreal entranceYOffset() const;
    void setEntranceYOffset(qreal offset);

    ChameleonThemePack m_theme;
    ChameleonThemePack m_previousTheme;
    QPixmap m_artwork;
    QPixmap m_previousArtwork;
    mutable QPixmap m_cachedArtwork;
    mutable QSize m_cachedArtworkSize;
    mutable qreal m_cachedArtworkDevicePixelRatio = 0.0;
    bool m_active = false;
    bool m_externalPerformanceConstrained = false;
    bool m_runtimePerformanceConstrained = false;
    bool m_hasShownEntrance = false;
    bool m_entrancePending = true;
    qreal m_motionPhase = 0.0;
    qreal m_packTransitionProgress = 1.0;
    qreal m_entranceOpacity = 1.0;
    qreal m_entranceScale = 1.0;
    qreal m_entranceYOffset = 0.0;
    LightweightCharacterAnimation *m_motionAnimation = nullptr;
    QParallelAnimationGroup *m_entranceAnimation = nullptr;
    QVariantAnimation *m_packTransitionAnimation = nullptr;
};
