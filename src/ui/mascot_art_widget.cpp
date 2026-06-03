#include "ui/mascot_art_widget.h"

#include "core/logging.h"
#include "ui/lightweight_character_animation.h"

#include <QtMath>
#include <array>
#include <QFontMetrics>
#include <QFileInfo>
#include <QImageReader>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QResource>
#include <QShowEvent>
#include <QVariantAnimation>

namespace
{

constexpr qreal kTau = 6.2831853071795864769;
constexpr int kSmoothNormalFrameIntervalMs = 20;
constexpr int kSmoothReducedFrameIntervalMs = 33;
constexpr int kEntranceDurationMs = 220;
constexpr int kPackTransitionDurationMs = 260;
constexpr qreal kEntranceStartOpacity = 0.0;
constexpr qreal kEntranceStartScale = 1.03;
constexpr qreal kEntranceStartYOffset = 5.0;
const QString kChameleonAssetLogCategory = QStringLiteral("ChameleonAssets");
const QString kChameleonTraceCategory = QStringLiteral("ChameleonTrace");

qreal pulseWave(const qreal phase, const qreal offset = 0.0)
{
    return 0.5 + (0.5 * qSin((phase + offset) * kTau));
}

QColor withAlpha(QColor color, const int alpha)
{
    color.setAlpha(qBound(0, alpha, 255));
    return color;
}

QColor mixColors(const QColor &from, const QColor &to, const qreal mix)
{
    const qreal boundedMix = qBound(0.0, mix, 1.0);
    return QColor::fromRgbF(from.redF() + ((to.redF() - from.redF()) * boundedMix),
                            from.greenF() + ((to.greenF() - from.greenF()) * boundedMix),
                            from.blueF() + ((to.blueF() - from.blueF()) * boundedMix),
                            from.alphaF() + ((to.alphaF() - from.alphaF()) * boundedMix));
}

QString signatureMedallionText(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
    {
        return QStringLiteral("LG");
    }

    QString result;
    const QStringList pieces = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &piece : pieces)
    {
        for (const QChar character : piece)
        {
            if (character.isLetterOrNumber())
            {
                result.append(character.toUpper());
                break;
            }
        }
        if (result.size() >= 2)
        {
            break;
        }
    }

    if (!result.isEmpty())
    {
        return result.left(2);
    }

    for (const QChar character : trimmed)
    {
        if (character.isLetterOrNumber())
        {
            result.append(character.toUpper());
        }
        if (result.size() >= 2)
        {
            break;
        }
    }

    return result.isEmpty() ? QStringLiteral("LG") : result;
}

QRectF brandPlaqueRect(const QRectF &bounds)
{
    return QRectF(bounds.left() + (bounds.width() * 0.18),
                  bounds.bottom() - (bounds.height() * 0.17),
                  bounds.width() * 0.64,
                  bounds.height() * 0.12);
}

bool isInvalidResourcePath(const QString &path)
{
    return path.startsWith(QLatin1Char(':')) && !path.startsWith(QStringLiteral(":/"));
}

QPixmap loadArtworkPixmap(const QString &rawPath, const QString &packId)
{
    const QString path = rawPath.trimmed();
    logDebug(kChameleonTraceCategory,
             QStringLiteral("load_artwork begin packId='%1' rawPath='%2' trimmedPath='%3'")
                 .arg(packId, rawPath, path));
    if (path.isEmpty())
    {
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' has an empty artwork path.").arg(packId));
        return {};
    }

    if (isInvalidResourcePath(path))
    {
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' has an invalid resource path: %2").arg(packId, path));
        return {};
    }

    if (path.startsWith(QStringLiteral(":/")))
    {
        const QResource resource(path);
        logDebug(kChameleonTraceCategory,
                 QStringLiteral("load_artwork resource_check packId='%1' path='%2' resourceValid=%3")
                     .arg(packId, path, resource.isValid() ? QStringLiteral("true") : QStringLiteral("false")));
        if (!resource.isValid())
        {
            logWarning(kChameleonAssetLogCategory,
                       QStringLiteral("Pack '%1' references a missing qrc resource: %2").arg(packId, path));
            return {};
        }
    }
    else if (!QFileInfo::exists(path))
    {
        logDebug(kChameleonTraceCategory,
                 QStringLiteral("load_artwork file_check packId='%1' path='%2' fileExists=false")
                     .arg(packId, path));
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' references a missing artwork file: %2").arg(packId, path));
        return {};
    }

    QPixmap pixmap;
    if (!pixmap.load(path))
    {
        QImageReader reader(path);
        const QString errorDetail = reader.errorString().trimmed();
        const QString suffix = errorDetail.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(errorDetail);
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' failed to load artwork '%2'%3").arg(packId, path, suffix));
        return {};
    }

    logDebug(kChameleonTraceCategory,
             QStringLiteral("load_artwork result packId='%1' path='%2' pixmapNull=%3 size=%4x%5")
                 .arg(packId,
                      path,
                      pixmap.isNull() ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(pixmap.width()),
                      QString::number(pixmap.height())));
    if (pixmap.isNull())
    {
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' produced a null pixmap for '%2'.").arg(packId, path));
        return {};
    }

    return pixmap;
}

QPixmap resolveArtworkForPack(const ChameleonThemePack &pack)
{
    for (const QString &candidate : pack.artworkPaths)
    {
        const QPixmap artwork = loadArtworkPixmap(candidate, pack.packId);
        if (!artwork.isNull())
        {
            return artwork;
        }
    }

    if (!pack.fallbackArtworkPath.trimmed().isEmpty())
    {
        return loadArtworkPixmap(pack.fallbackArtworkPath, pack.packId);
    }

    return {};
}

QPainterPath buildHairCurtain(const QRectF &bounds, const qreal sway)
{
    const qreal centerX = bounds.center().x() + sway;

    QPainterPath path;
    path.moveTo(centerX, bounds.top() + (bounds.height() * 0.13));
    path.cubicTo(bounds.left() + (bounds.width() * 0.18),
                 bounds.top() + (bounds.height() * 0.10),
                 bounds.left() + (bounds.width() * 0.04),
                 bounds.top() + (bounds.height() * 0.42),
                 bounds.left() + (bounds.width() * 0.22),
                 bounds.bottom() - (bounds.height() * 0.11));
    path.cubicTo(bounds.left() + (bounds.width() * 0.40),
                 bounds.bottom() + 10.0,
                 bounds.right() - (bounds.width() * 0.10),
                 bounds.bottom() - (bounds.height() * 0.18),
                 centerX,
                 bounds.top() + (bounds.height() * 0.13));
    path.closeSubpath();
    return path;
}

QPainterPath buildHostSilhouette(const QRectF &bounds, const qreal sway, const qreal lift)
{
    const qreal centerX = bounds.center().x() + sway;
    const qreal crownY = bounds.top() + (bounds.height() * 0.19) + (lift * 0.14);
    const qreal shoulderY = bounds.top() + (bounds.height() * 0.33);
    const qreal midY = bounds.top() + (bounds.height() * 0.51);
    const qreal hemY = bounds.bottom() - 28.0;

    QPainterPath path;
    path.moveTo(centerX, crownY);
    path.cubicTo(centerX - 48.0,
                 crownY + 8.0,
                 centerX - 76.0,
                 shoulderY - 22.0,
                 centerX - 86.0,
                 shoulderY + 10.0);
    path.cubicTo(centerX - 138.0,
                 shoulderY + 26.0,
                 centerX - 150.0,
                 bounds.top() + (bounds.height() * 0.60),
                 centerX - 94.0,
                 hemY - 34.0);
    path.cubicTo(centerX - 72.0,
                 hemY - 10.0,
                 centerX - 34.0,
                 hemY + 4.0,
                 centerX,
                 hemY + 2.0);
    path.cubicTo(centerX + 34.0,
                 hemY + 4.0,
                 centerX + 72.0,
                 hemY - 10.0,
                 centerX + 94.0,
                 hemY - 34.0);
    path.cubicTo(centerX + 150.0,
                 bounds.top() + (bounds.height() * 0.60),
                 centerX + 138.0,
                 shoulderY + 26.0,
                 centerX + 86.0,
                 shoulderY + 10.0);
    path.cubicTo(centerX + 76.0,
                 shoulderY - 22.0,
                 centerX + 48.0,
                 crownY + 8.0,
                 centerX,
                 crownY);
    path.closeSubpath();

    QPainterPath waistCut;
    waistCut.moveTo(centerX - 76.0, midY);
    waistCut.cubicTo(centerX - 28.0,
                     midY - 24.0,
                     centerX + 28.0,
                     midY - 24.0,
                     centerX + 76.0,
                     midY);
    waistCut.cubicTo(centerX + 42.0,
                     midY + 34.0,
                     centerX - 42.0,
                     midY + 34.0,
                     centerX - 76.0,
                     midY);
    return path.united(waistCut);
}

QPainterPath buildRibbonTrail(const QRectF &bounds, const qreal sway, const bool left)
{
    const qreal startX = bounds.center().x() + sway + (left ? -54.0 : 54.0);
    const qreal direction = left ? -1.0 : 1.0;

    QPainterPath path;
    path.moveTo(startX, bounds.top() + (bounds.height() * 0.36));
    path.cubicTo(startX + (direction * bounds.width() * 0.14),
                 bounds.center().y() - 18.0,
                 startX + (direction * bounds.width() * 0.22),
                 bounds.bottom() - (bounds.height() * 0.30),
                 startX + (direction * bounds.width() * 0.12),
                 bounds.bottom() - 22.0);
    return path;
}

} // namespace

MascotArtWidget::MascotArtWidget(QWidget *parent)
    : QWidget(parent)
    , m_theme(ChameleonThemeRegistry::builtInDefaultPack())
    , m_previousTheme(m_theme)
{
    setMinimumHeight(520);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_motionAnimation = new LightweightCharacterAnimation(this);
    connect(m_motionAnimation, &LightweightCharacterAnimation::phaseChanged, this, [this](const qreal phase) {
        m_motionPhase = phase;
        if (updatesEnabled() && isVisible())
        {
            update();
        }
    });
    connect(m_motionAnimation, &LightweightCharacterAnimation::timingStressChanged, this, [this](const bool stressed) {
        if (m_runtimePerformanceConstrained == stressed)
        {
            return;
        }

        m_runtimePerformanceConstrained = stressed;
        updateAnimationState();
    });

    m_entranceAnimation = new QParallelAnimationGroup(this);

    auto *opacityAnimation = new QPropertyAnimation(this, "entranceOpacity", m_entranceAnimation);
    opacityAnimation->setDuration(kEntranceDurationMs);
    opacityAnimation->setStartValue(kEntranceStartOpacity);
    opacityAnimation->setEndValue(1.0);
    opacityAnimation->setEasingCurve(QEasingCurve::OutCubic);
    m_entranceAnimation->addAnimation(opacityAnimation);

    auto *scaleAnimation = new QPropertyAnimation(this, "entranceScale", m_entranceAnimation);
    scaleAnimation->setDuration(kEntranceDurationMs);
    scaleAnimation->setStartValue(kEntranceStartScale);
    scaleAnimation->setEndValue(1.0);
    scaleAnimation->setEasingCurve(QEasingCurve::OutCubic);
    m_entranceAnimation->addAnimation(scaleAnimation);

    auto *offsetAnimation = new QPropertyAnimation(this, "entranceYOffset", m_entranceAnimation);
    offsetAnimation->setDuration(kEntranceDurationMs);
    offsetAnimation->setStartValue(kEntranceStartYOffset);
    offsetAnimation->setEndValue(0.0);
    offsetAnimation->setEasingCurve(QEasingCurve::OutCubic);
    m_entranceAnimation->addAnimation(offsetAnimation);

    m_packTransitionAnimation = new QVariantAnimation(this);
    m_packTransitionAnimation->setDuration(kPackTransitionDurationMs);
    m_packTransitionAnimation->setStartValue(0.0);
    m_packTransitionAnimation->setEndValue(1.0);
    m_packTransitionAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_packTransitionAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_packTransitionProgress = value.toReal();
        update();
    });
    connect(m_packTransitionAnimation, &QVariantAnimation::finished, this, [this]() {
        m_previousTheme = m_theme;
        m_previousArtwork = QPixmap{};
        m_packTransitionProgress = 1.0;
        update();
    });

    applyThemePack(m_theme);
}

void MascotArtWidget::applyThemePack(const ChameleonThemePack &pack)
{
    const QString previousPackId = m_theme.packId;
    const qint64 previousArtworkKey = m_artwork.cacheKey();
    const QString primaryArtworkPath = pack.artworkPaths.isEmpty() ? QString() : pack.artworkPaths.first();
    logDebug(kChameleonTraceCategory,
             QStringLiteral("mascot_apply begin incomingPack='%1' previousPack='%2' artwork0='%3'")
                 .arg(pack.packId, previousPackId, primaryArtworkPath));

    ChameleonThemePack resolvedTheme = pack;
    if (!resolvedTheme.isValid())
    {
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Received an invalid chameleon theme pack. Reverting to the built-in default pack."));
        resolvedTheme = ChameleonThemeRegistry::builtInDefaultPack();
    }

    QPixmap resolvedArtwork = resolveArtworkForPack(resolvedTheme);
    if (resolvedArtwork.isNull() && !resolvedTheme.isDefaultPack)
    {
        logWarning(kChameleonAssetLogCategory,
                   QStringLiteral("Pack '%1' has no usable artwork. Reverting to the built-in default pack.")
                       .arg(resolvedTheme.packId));
        resolvedTheme = ChameleonThemeRegistry::builtInDefaultPack();
        resolvedArtwork = resolveArtworkForPack(resolvedTheme);
    }

    const bool characterChanged = m_hasShownEntrance
        && (resolvedTheme.packId != previousPackId || resolvedArtwork.cacheKey() != previousArtworkKey);
    if (characterChanged)
    {
        m_previousTheme = m_theme;
        m_previousArtwork = m_artwork;
    }
    else
    {
        m_previousTheme = resolvedTheme;
        m_previousArtwork = QPixmap{};
        m_packTransitionProgress = 1.0;
    }

    m_theme = resolvedTheme;
    m_artwork = resolvedArtwork;
    invalidateArtworkCache();
    updateAnimationState();
    if (characterChanged)
    {
        startPackTransition();
    }
    update();
    logDebug(kChameleonTraceCategory,
             QStringLiteral("mascot_apply end resolvedPack='%1' artworkNull=%2 cacheKey=%3 updateTriggered=true")
                 .arg(m_theme.packId,
                      m_artwork.isNull() ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(m_artwork.cacheKey())));

    if (characterChanged)
    {
        m_entrancePending = true;
        if (isVisible())
        {
            startEntranceAnimation();
            m_entrancePending = false;
        }
    }
}

void MascotArtWidget::setArtwork(const QPixmap &pixmap)
{
    m_artwork = pixmap;
    invalidateArtworkCache();
    update();
}

void MascotArtWidget::setActive(const bool active)
{
    if (m_active == active)
    {
        return;
    }

    m_active = active;
    updateAnimationState();
    update();
}

void MascotArtWidget::setPerformanceConstrained(const bool constrained)
{
    if (m_externalPerformanceConstrained == constrained)
    {
        return;
    }

    m_externalPerformanceConstrained = constrained;
    updateAnimationState();
    update();
}

QSize MascotArtWidget::sizeHint() const
{
    return QSize(760, 720);
}

void MascotArtWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);

    if (!m_entrancePending)
    {
        return;
    }

    m_hasShownEntrance = true;
    startEntranceAnimation();
    m_entrancePending = false;
}

void MascotArtWidget::updateAnimationState()
{
    if (m_motionAnimation == nullptr)
    {
        return;
    }

    const bool performanceConstrained = isPerformanceConstrained();
    m_motionAnimation->setLoopDuration(m_theme.animation.loopDurationMs);
    m_motionAnimation->setFrameInterval(resolvedFrameIntervalMs(performanceConstrained));

    const bool preferStatic = performanceConstrained
        && m_theme.performance.allowStaticWhenConstrained
        && !m_active;
    m_motionAnimation->setEnabled(!preferStatic);
}

void MascotArtWidget::invalidateArtworkCache()
{
    logDebug(kChameleonTraceCategory,
             QStringLiteral("mascot_invalidate_cache packId='%1'").arg(m_theme.packId));
    m_cachedArtwork = QPixmap{};
    m_cachedArtworkSize = QSize{};
    m_cachedArtworkDevicePixelRatio = 0.0;
}

void MascotArtWidget::startEntranceAnimation()
{
    if (m_entranceAnimation == nullptr)
    {
        return;
    }

    m_entranceAnimation->stop();
    setEntranceOpacity(kEntranceStartOpacity);
    setEntranceScale(kEntranceStartScale);
    setEntranceYOffset(kEntranceStartYOffset);
    m_entranceAnimation->start();
}

void MascotArtWidget::startPackTransition()
{
    if (m_packTransitionAnimation == nullptr)
    {
        m_packTransitionProgress = 1.0;
        return;
    }

    m_packTransitionAnimation->stop();
    m_packTransitionProgress = 0.0;
    if (!isVisible())
    {
        m_previousTheme = m_theme;
        m_previousArtwork = QPixmap{};
        m_packTransitionProgress = 1.0;
        update();
        return;
    }

    m_packTransitionAnimation->start();
}

QPixmap MascotArtWidget::scaledArtworkFor(const QSize &targetSize) const
{
    if (m_artwork.isNull() || !targetSize.isValid())
    {
        return {};
    }

    const qreal devicePixelRatio = devicePixelRatioF();
    if (!m_cachedArtwork.isNull()
        && m_cachedArtworkSize == targetSize
        && qFuzzyCompare(m_cachedArtworkDevicePixelRatio, devicePixelRatio))
    {
        return m_cachedArtwork;
    }

    m_cachedArtwork = scaledPixmapFor(m_artwork, targetSize);
    m_cachedArtworkSize = targetSize;
    m_cachedArtworkDevicePixelRatio = devicePixelRatio;
    return m_cachedArtwork;
}

QPixmap MascotArtWidget::scaledPixmapFor(const QPixmap &pixmap, const QSize &targetSize) const
{
    if (pixmap.isNull() || !targetSize.isValid())
    {
        return {};
    }

    const qreal devicePixelRatio = devicePixelRatioF();
    const QSize scaledPixelSize(qMax(1, qRound(targetSize.width() * devicePixelRatio)),
                                qMax(1, qRound(targetSize.height() * devicePixelRatio)));
    QPixmap scaled = pixmap.scaled(scaledPixelSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(devicePixelRatio);
    return scaled;
}

bool MascotArtWidget::isPerformanceConstrained() const
{
    return m_externalPerformanceConstrained;
}

int MascotArtWidget::resolvedFrameIntervalMs(const bool performanceConstrained) const
{
    const int normalInterval = qMin(m_theme.performance.frameIntervalMs, kSmoothNormalFrameIntervalMs);
    if (!performanceConstrained)
    {
        return normalInterval;
    }

    const int reducedInterval = qMin(m_theme.performance.reducedFrameIntervalMs, kSmoothReducedFrameIntervalMs);
    return qMax(normalInterval, reducedInterval);
}

qreal MascotArtWidget::entranceOpacity() const
{
    return m_entranceOpacity;
}

void MascotArtWidget::setEntranceOpacity(const qreal opacity)
{
    const qreal boundedOpacity = qBound<qreal>(0.0, opacity, 1.0);
    if (qFuzzyCompare(m_entranceOpacity, boundedOpacity))
    {
        return;
    }

    m_entranceOpacity = boundedOpacity;
    update();
}

qreal MascotArtWidget::entranceScale() const
{
    return m_entranceScale;
}

void MascotArtWidget::setEntranceScale(const qreal scale)
{
    if (qFuzzyCompare(m_entranceScale, scale))
    {
        return;
    }

    m_entranceScale = scale;
    update();
}

qreal MascotArtWidget::entranceYOffset() const
{
    return m_entranceYOffset;
}

void MascotArtWidget::setEntranceYOffset(const qreal offset)
{
    if (qFuzzyCompare(m_entranceYOffset, offset))
    {
        return;
    }

    m_entranceYOffset = offset;
    update();
}

void MascotArtWidget::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (event != nullptr && !event->rect().isEmpty())
    {
        painter.setClipRect(event->rect());
    }

    const QRectF bounds = rect().adjusted(6.0, 2.0, -6.0, -6.0);
    if (bounds.isEmpty())
    {
        return;
    }

    painter.save();
    painter.setOpacity(m_entranceOpacity);
    painter.translate(0.0, m_entranceYOffset);
    painter.translate(bounds.center());
    painter.scale(m_entranceScale, m_entranceScale);
    painter.translate(-bounds.center());

    const qreal animationPhase = m_motionPhase;
    const qreal motionScale = m_active ? 1.0 : 0.72;
    const qreal floatAngle = (animationPhase + 0.08) * kTau;
    const qreal breath = 0.5 + (0.5 * qSin(floatAngle));
    const qreal shimmer = pulseWave(animationPhase, 0.62);
    const qreal activeMix = m_active ? 1.0 : 0.0;
    const qreal transitionMix = qBound<qreal>(0.0, m_packTransitionProgress, 1.0);
    const qreal swayAmplitude = m_previousTheme.animation.swayAmplitude
        + ((m_theme.animation.swayAmplitude - m_previousTheme.animation.swayAmplitude) * transitionMix);
    const qreal liftAmplitude = m_previousTheme.animation.liftAmplitude
        + ((m_theme.animation.liftAmplitude - m_previousTheme.animation.liftAmplitude) * transitionMix);
    const qreal glowPulseAmplitude = m_previousTheme.animation.glowPulseAmplitude
        + ((m_theme.animation.glowPulseAmplitude - m_previousTheme.animation.glowPulseAmplitude) * transitionMix);
    const qreal orbitAmplitude = m_previousTheme.animation.moteOrbitAmplitude
        + ((m_theme.animation.moteOrbitAmplitude - m_previousTheme.animation.moteOrbitAmplitude) * transitionMix);
    const qreal sway = qSin(floatAngle) * 4.0 * swayAmplitude * motionScale;
    const qreal lift = -qCos(floatAngle) * 3.2 * liftAmplitude * motionScale;
    const qreal auraMix = 0.28 + (0.54 * activeMix) + (0.12 * breath * glowPulseAmplitude);
    const qreal centerX = bounds.center().x() + sway;

    const QColor primaryAccent = mixColors(m_previousTheme.accent.primary, m_theme.accent.primary, transitionMix);
    const QColor secondaryAccent = mixColors(m_previousTheme.accent.secondary, m_theme.accent.secondary, transitionMix);
    const QColor highlightAccent = mixColors(m_previousTheme.accent.highlight, m_theme.accent.highlight, transitionMix);
    const QColor rimAccent = mixColors(m_previousTheme.accent.rim, m_theme.accent.rim, transitionMix);
    const QColor plaqueStart = mixColors(m_previousTheme.accent.plaqueStart, m_theme.accent.plaqueStart, transitionMix);
    const QColor plaqueEnd = mixColors(m_previousTheme.accent.plaqueEnd, m_theme.accent.plaqueEnd, transitionMix);
    const QColor textPrimary = mixColors(m_previousTheme.accent.textPrimary, m_theme.accent.textPrimary, transitionMix);
    const QColor textSecondary = mixColors(m_previousTheme.accent.textSecondary, m_theme.accent.textSecondary, transitionMix);
    const QColor mistAccent = mixColors(m_previousTheme.accent.mist, m_theme.accent.mist, transitionMix);
    const QColor haloGlow = mixColors(m_previousTheme.glow.halo, m_theme.glow.halo, transitionMix);
    const QColor auraGlow = mixColors(m_previousTheme.glow.aura, m_theme.glow.aura, transitionMix);
    const QColor bloomGlow = mixColors(m_previousTheme.glow.bloom, m_theme.glow.bloom, transitionMix);
    const qreal defaultPackInfluence = qBound<qreal>(
        0.0,
        (m_previousTheme.isDefaultPack ? (1.0 - transitionMix) : 0.0) + (m_theme.isDefaultPack ? transitionMix : 0.0),
        1.0);
    const QColor nyraCore = mixColors(QColor(QStringLiteral("#00d8ff")), primaryAccent, 0.28);
    const QColor nyraBloom = mixColors(QColor(QStringLiteral("#7cf2ff")), highlightAccent, 0.24);

    const QRectF mandorlaRect(centerX - (bounds.width() * 0.29),
                              bounds.top() + (bounds.height() * 0.055) + (lift * 0.18),
                              bounds.width() * 0.58,
                              bounds.height() * 0.78);
    const QRectF sanctumRect(centerX - (bounds.width() * 0.36),
                             bounds.top() + (bounds.height() * 0.035) + (lift * 0.14),
                             bounds.width() * 0.72,
                             bounds.height() * 0.86);

    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Screen);
    QRadialGradient sanctumAura(sanctumRect.center(), sanctumRect.width() * 0.76);
    sanctumAura.setColorAt(0.0, withAlpha(haloGlow, static_cast<int>(38 + (34 * auraMix))));
    sanctumAura.setColorAt(0.42, withAlpha(primaryAccent, static_cast<int>(18 + (18 * auraMix))));
    sanctumAura.setColorAt(1.0, withAlpha(primaryAccent, 0));
    painter.fillRect(sanctumRect.adjusted(-42.0, -30.0, 42.0, 34.0), sanctumAura);
    painter.restore();

    QLinearGradient sanctumFill(sanctumRect.topLeft(), sanctumRect.bottomRight());
    sanctumFill.setColorAt(0.0, withAlpha(mixColors(plaqueStart.lighter(136), secondaryAccent, 0.16), 152));
    sanctumFill.setColorAt(0.42, withAlpha(mixColors(plaqueEnd, primaryAccent, 0.10), 116));
    sanctumFill.setColorAt(1.0, withAlpha(mixColors(plaqueStart.darker(156), plaqueEnd, 0.22), 154));
    painter.setPen(QPen(withAlpha(rimAccent, static_cast<int>(42 + (22 * auraMix))), 1.2));
    painter.setBrush(sanctumFill);
    painter.drawRoundedRect(sanctumRect, 34.0, 34.0);

    painter.setPen(QPen(withAlpha(highlightAccent, static_cast<int>(18 + (16 * auraMix))), 1.0));
    painter.drawRoundedRect(sanctumRect.adjusted(6.0, 6.0, -6.0, -6.0), 28.0, 28.0);

    if (defaultPackInfluence > 0.0)
    {
        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Screen);
        QRadialGradient dormantCore(centerX,
                                    bounds.bottom() - (bounds.height() * 0.14),
                                    bounds.width() * 0.22);
        dormantCore.setColorAt(0.0,
                               withAlpha(nyraBloom,
                                         static_cast<int>((34 + (34 * auraMix)) * defaultPackInfluence)));
        dormantCore.setColorAt(0.50,
                               withAlpha(nyraCore,
                                         static_cast<int>((12 + (16 * auraMix)) * defaultPackInfluence)));
        dormantCore.setColorAt(1.0, withAlpha(nyraCore, 0));
        painter.fillRect(bounds, dormantCore);
        painter.restore();

        painter.setPen(QPen(withAlpha(nyraBloom,
                                      static_cast<int>((14 + (16 * shimmer)) * defaultPackInfluence)),
                            1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(sanctumRect.adjusted(20.0, 42.0, -20.0, -18.0), 192 * 16, 126 * 16);
    }

    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Screen);

    QRadialGradient crownHalo(centerX,
                              bounds.top() + (bounds.height() * 0.20) + lift,
                              bounds.width() * 0.42);
    crownHalo.setColorAt(0.0, withAlpha(haloGlow, static_cast<int>(86 + (58 * auraMix))));
    crownHalo.setColorAt(0.24, withAlpha(highlightAccent, static_cast<int>(30 + (30 * auraMix))));
    crownHalo.setColorAt(1.0, withAlpha(highlightAccent, 0));
    painter.fillRect(bounds, crownHalo);

    QRadialGradient sanctuaryHalo(centerX,
                                  bounds.top() + (bounds.height() * 0.43),
                                  bounds.width() * 0.58);
    sanctuaryHalo.setColorAt(0.0, withAlpha(auraGlow, static_cast<int>(28 + (34 * auraMix))));
    sanctuaryHalo.setColorAt(0.40, withAlpha(primaryAccent, 20));
    sanctuaryHalo.setColorAt(1.0, withAlpha(primaryAccent, 0));
    painter.fillRect(bounds, sanctuaryHalo);

    QRadialGradient daisGlow(centerX,
                             bounds.bottom() - (bounds.height() * 0.05),
                             bounds.width() * 0.30);
    daisGlow.setColorAt(0.0, withAlpha(bloomGlow, static_cast<int>(22 + (26 * auraMix))));
    daisGlow.setColorAt(1.0, withAlpha(bloomGlow, 0));
    painter.fillRect(bounds, daisGlow);
    painter.restore();

    painter.setBrush(QColor(15, 23, 42, 34));
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QRectF(centerX - (bounds.width() * 0.20),
                               bounds.bottom() - (bounds.height() * 0.12),
                               bounds.width() * 0.40,
                               bounds.height() * 0.10));

    painter.save();
    painter.setPen(QPen(withAlpha(rimAccent, static_cast<int>(22 + (22 * auraMix))), 1.3));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(mandorlaRect);

    painter.setPen(QPen(withAlpha(secondaryAccent, static_cast<int>(16 + (18 * auraMix))), 1.0));
    painter.drawArc(mandorlaRect.adjusted(20.0, 26.0, -20.0, -36.0), 208 * 16, 114 * 16);
    painter.drawArc(mandorlaRect.adjusted(-14.0, 54.0, 14.0, -10.0), 16 * 16, 42 * 16);

    const QRectF orbitRect = mandorlaRect.adjusted(-42.0, -16.0, 42.0, 44.0);
    painter.setPen(QPen(withAlpha(highlightAccent, static_cast<int>(18 + (18 * activeMix) + (12 * shimmer))), 1.1));
    painter.drawArc(orbitRect, 204 * 16, 118 * 16);
    painter.restore();

    const QPointF crestOrb(centerX + (bounds.width() * 0.12) + (sway * 0.24),
                           bounds.top() + (bounds.height() * 0.18) - (lift * 0.20));
    painter.setPen(Qt::NoPen);
    painter.setBrush(withAlpha(highlightAccent, static_cast<int>(72 + (24 * auraMix))));
    painter.drawEllipse(crestOrb, bounds.width() * 0.034, bounds.width() * 0.034);
    painter.setBrush(withAlpha(primaryAccent, 18));
    painter.drawEllipse(crestOrb, bounds.width() * 0.060, bounds.width() * 0.060);

    const QRectF imageRect(centerX - (bounds.width() * 0.36),
                           bounds.top() + (bounds.height() * 0.015) + (lift * 0.18),
                           bounds.width() * 0.72,
                           bounds.height() * 0.96);
    const QRectF artworkFrameRect = imageRect.adjusted(8.0, 16.0, -8.0, -54.0);
    painter.setPen(QPen(withAlpha(rimAccent, static_cast<int>(38 + (22 * auraMix))), 1.0));
    painter.setBrush(withAlpha(mixColors(plaqueStart, primaryAccent, 0.12), 78));
    painter.drawRoundedRect(artworkFrameRect, 30.0, 30.0);

    painter.setPen(QPen(withAlpha(highlightAccent, static_cast<int>(18 + (14 * auraMix))), 1.0));
    painter.drawRoundedRect(artworkFrameRect.adjusted(6.0, 6.0, -6.0, -6.0), 24.0, 24.0);

    bool renderedArtwork = false;
    if (!m_artwork.isNull())
    {
        const QPixmap scaledArtwork = scaledArtworkFor(imageRect.size().toSize());
        if (!scaledArtwork.isNull())
        {
            const qreal artworkDevicePixelRatio = qMax<qreal>(1.0, scaledArtwork.devicePixelRatio());
            const QSize scaledSize(qRound(scaledArtwork.size().width() / artworkDevicePixelRatio),
                                   qRound(scaledArtwork.size().height() / artworkDevicePixelRatio));
            if (scaledSize.isValid())
            {
                const QRectF drawRect(imageRect.center().x() - (scaledSize.width() / 2.0),
                                      imageRect.center().y() - (scaledSize.height() / 2.0),
                                      scaledSize.width(),
                                      scaledSize.height());

                painter.save();
                QPainterPath artworkClip;
                artworkClip.addRoundedRect(drawRect.adjusted(4.0, 8.0, -4.0, -6.0), 22.0, 22.0);
                painter.setClipPath(artworkClip);

                if (!m_previousArtwork.isNull() && transitionMix < 1.0)
                {
                    const QPixmap previousScaled = scaledPixmapFor(m_previousArtwork, imageRect.size().toSize());
                    if (!previousScaled.isNull())
                    {
                        const qreal previousDevicePixelRatio = qMax<qreal>(1.0, previousScaled.devicePixelRatio());
                        const QSize previousSize(qRound(previousScaled.size().width() / previousDevicePixelRatio),
                                                 qRound(previousScaled.size().height() / previousDevicePixelRatio));
                        if (previousSize.isValid())
                        {
                            const QRectF previousRect(imageRect.center().x() - (previousSize.width() / 2.0) - ((1.0 - transitionMix) * 10.0),
                                                      imageRect.center().y() - (previousSize.height() / 2.0) + ((1.0 - transitionMix) * 6.0),
                                                      previousSize.width(),
                                                      previousSize.height());
                            painter.setOpacity((1.0 - transitionMix) * 0.82);
                            painter.drawPixmap(previousRect.topLeft(), previousScaled);
                        }
                    }
                }

                painter.setOpacity(0.72 + (0.28 * transitionMix));
                painter.drawPixmap(drawRect.topLeft(), scaledArtwork);

                QLinearGradient fade(drawRect.topLeft(), drawRect.bottomLeft());
                fade.setColorAt(0.0, QColor(8, 12, 22, 0));
                fade.setColorAt(0.68, QColor(8, 12, 22, 18));
                fade.setColorAt(1.0, QColor(8, 12, 22, 190));
                painter.fillRect(drawRect, fade);

                QRadialGradient shoulderBloom(drawRect.center().x(),
                                              drawRect.top() + (drawRect.height() * 0.34),
                                              drawRect.width() * 0.44);
                shoulderBloom.setColorAt(0.0, withAlpha(highlightAccent, static_cast<int>(24 + (24 * auraMix))));
                shoulderBloom.setColorAt(1.0, withAlpha(highlightAccent, 0));
                painter.fillRect(drawRect, shoulderBloom);
                painter.restore();
                renderedArtwork = true;
            }
        }
    }

    if (!renderedArtwork)
    {
        const QPainterPath hairCurtain = buildHairCurtain(bounds, sway);
        QLinearGradient hairGradient(bounds.center().x(),
                                     bounds.top() + (bounds.height() * 0.12),
                                     bounds.center().x(),
                                     bounds.bottom());
        hairGradient.setColorAt(0.0, withAlpha(secondaryAccent, static_cast<int>(28 + (12 * auraMix))));
        hairGradient.setColorAt(0.38, withAlpha(primaryAccent, static_cast<int>(18 + (12 * auraMix))));
        hairGradient.setColorAt(1.0, QColor(16, 24, 42, 0));
        painter.setPen(QPen(withAlpha(highlightAccent, static_cast<int>(34 + (14 * auraMix))), 1.1));
        painter.setBrush(hairGradient);
        painter.drawPath(hairCurtain);

        const QPainterPath silhouette = buildHostSilhouette(bounds, sway, lift);
        QLinearGradient bodyGradient(centerX,
                                     bounds.top() + (bounds.height() * 0.20),
                                     centerX,
                                     bounds.bottom());
        bodyGradient.setColorAt(0.0, withAlpha(primaryAccent, static_cast<int>(156 + (20 * auraMix))));
        bodyGradient.setColorAt(0.28, withAlpha(plaqueEnd, 182));
        bodyGradient.setColorAt(0.72, withAlpha(plaqueStart, 150));
        bodyGradient.setColorAt(1.0, QColor(10, 15, 28, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(bodyGradient);
        painter.drawPath(silhouette);

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(withAlpha(highlightAccent, static_cast<int>(34 + (20 * auraMix))), 1.4));
        painter.drawPath(silhouette);

        const QPointF headCenter(centerX, bounds.top() + (bounds.height() * 0.26) + (lift * 0.18));
        painter.setBrush(withAlpha(highlightAccent, static_cast<int>(84 + (18 * auraMix))));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(headCenter, 36.0, 40.0);
        painter.setBrush(withAlpha(QColor(255, 255, 255), static_cast<int>(22 + (10 * shimmer))));
        painter.drawEllipse(headCenter, 58.0, 62.0);

        if (defaultPackInfluence > 0.0)
        {
            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Screen);
            QRadialGradient crownFlame(headCenter, bounds.width() * 0.17);
            crownFlame.setColorAt(0.0,
                                  withAlpha(nyraBloom,
                                            static_cast<int>((26 + (20 * auraMix)) * defaultPackInfluence)));
            crownFlame.setColorAt(0.58,
                                  withAlpha(nyraCore,
                                            static_cast<int>((10 + (10 * auraMix)) * defaultPackInfluence)));
            crownFlame.setColorAt(1.0, withAlpha(nyraCore, 0));
            painter.fillRect(bounds, crownFlame);
            painter.restore();
        }

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(withAlpha(rimAccent, static_cast<int>(44 + (14 * auraMix))), 1.5));
        painter.drawPath(buildRibbonTrail(bounds, sway, true));
        painter.setPen(QPen(withAlpha(secondaryAccent, static_cast<int>(40 + (14 * auraMix))), 1.3));
        painter.drawPath(buildRibbonTrail(bounds, sway, false));
    }

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(withAlpha(rimAccent, static_cast<int>(22 + (18 * auraMix))), 1.1));
    painter.drawEllipse(QRectF(centerX - (bounds.width() * 0.17),
                               bounds.bottom() - (bounds.height() * 0.12),
                               bounds.width() * 0.34,
                               bounds.height() * 0.08));

    const std::array<QPointF, 5> motes = {
        QPointF(centerX - (bounds.width() * 0.20), bounds.top() + (bounds.height() * 0.16)),
        QPointF(centerX - (bounds.width() * 0.12), bounds.top() + (bounds.height() * 0.10)),
        QPointF(centerX + (bounds.width() * 0.18), bounds.top() + (bounds.height() * 0.14)),
        QPointF(centerX + (bounds.width() * 0.20), bounds.center().y() - 8.0),
        QPointF(centerX - (bounds.width() * 0.18), bounds.center().y() + 28.0)
    };
    for (std::size_t index = 0; index < motes.size(); ++index)
    {
        const qreal orbit = (animationPhase * kTau) + (static_cast<qreal>(index) * 0.72);
        const qreal moteOrbit = 6.0 * orbitAmplitude * motionScale;
        const QPointF shimmerPoint(motes[index].x() + (qSin(orbit) * moteOrbit),
                                   motes[index].y() + (qCos(orbit * 1.18) * moteOrbit));
        painter.setPen(Qt::NoPen);
        painter.setBrush(withAlpha(highlightAccent, static_cast<int>(86 + (26 * auraMix))));
        painter.drawEllipse(shimmerPoint, 1.7, 1.7);
        painter.setBrush(withAlpha(primaryAccent, static_cast<int>(16 + (12 * auraMix))));
        painter.drawEllipse(shimmerPoint, 6.2, 6.2);
    }

    QLinearGradient frontMist(bounds.left(), bounds.bottom() - (bounds.height() * 0.18), bounds.left(), bounds.bottom());
    frontMist.setColorAt(0.0, withAlpha(mistAccent, 0));
    frontMist.setColorAt(0.46, withAlpha(mistAccent, static_cast<int>(8 + (10 * activeMix))));
    frontMist.setColorAt(1.0, withAlpha(mistAccent, static_cast<int>(18 + (12 * activeMix))));
    painter.fillRect(bounds, frontMist);

    if (!m_theme.isDefaultPack)
    {
        const QRectF medallionRect(bounds.left() + 24.0, bounds.top() + 22.0, 58.0, 58.0);
        QRadialGradient medallionFill(medallionRect.center(), medallionRect.width() * 0.7);
        medallionFill.setColorAt(0.0, withAlpha(highlightAccent, 230));
        medallionFill.setColorAt(1.0, withAlpha(primaryAccent, 210));
        painter.setBrush(medallionFill);
        painter.setPen(QPen(withAlpha(rimAccent, 132), 1.0));
        painter.drawEllipse(medallionRect);

        QFont medallionFont(QStringLiteral("Segoe UI"));
        medallionFont.setPixelSize(16);
        medallionFont.setWeight(QFont::DemiBold);
        painter.setFont(medallionFont);
        painter.setPen(withAlpha(plaqueStart, 220));
        painter.drawText(medallionRect, Qt::AlignCenter, signatureMedallionText(m_theme.signatureCharacterName));
    }

    const QRectF plaque = brandPlaqueRect(bounds);
    const qreal plaqueRadius = qMin(plaque.height() * 0.46, 24.0);
    QLinearGradient plaqueFill(plaque.topLeft(), plaque.bottomRight());
    plaqueFill.setColorAt(0.0, withAlpha(plaqueStart, renderedArtwork ? 182 : 214));
    plaqueFill.setColorAt(1.0, withAlpha(plaqueEnd, renderedArtwork ? 166 : 192));
    painter.setPen(QPen(withAlpha(rimAccent, renderedArtwork ? 84 : 112), 1.0));
    painter.setBrush(plaqueFill);
    painter.drawRoundedRect(plaque, plaqueRadius, plaqueRadius);

    const QRectF sealRect(plaque.left() + 14.0, plaque.center().y() - 13.0, 26.0, 26.0);
    QRadialGradient sealFill(sealRect.center(), sealRect.width() * 0.7);
    sealFill.setColorAt(0.0, withAlpha(highlightAccent, 255));
    sealFill.setColorAt(1.0, withAlpha(primaryAccent, 204));
    painter.setPen(Qt::NoPen);
    painter.setBrush(sealFill);
    painter.drawEllipse(sealRect);
    painter.setBrush(withAlpha(plaqueEnd, 220));
    painter.drawEllipse(sealRect.adjusted(7.0, 7.0, -7.0, -7.0));

    QFont titleFont(QStringLiteral("Segoe UI"));
    titleFont.setPixelSize(15);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(withAlpha(textPrimary, 240));
    const QString plaqueTitle = QFontMetrics(titleFont).elidedText(m_theme.resolvedTitleText().toUpper(),
                                                                   Qt::ElideRight,
                                                                   qMax(10, qRound(plaque.width() - 68.0)));
    painter.drawText(QRectF(plaque.left() + 52.0,
                            plaque.top() + 10.0,
                            plaque.width() - 64.0,
                            18.0),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     plaqueTitle);

    QFont subtitleFont(QStringLiteral("Segoe UI"));
    subtitleFont.setPixelSize(10);
    subtitleFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    painter.setFont(subtitleFont);
    painter.setPen(withAlpha(textSecondary, renderedArtwork ? 176 : 214));
    const QString plaqueSubtitle = QFontMetrics(subtitleFont).elidedText(m_theme.resolvedSubtitleText().toUpper(),
                                                                         Qt::ElideRight,
                                                                         qMax(10, qRound(plaque.width() - 68.0)));
    painter.drawText(QRectF(plaque.left() + 52.0,
                            plaque.bottom() - 22.0,
                            plaque.width() - 64.0,
                            14.0),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     plaqueSubtitle);
    painter.restore();
}
