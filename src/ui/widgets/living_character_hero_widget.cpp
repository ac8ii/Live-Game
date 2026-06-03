#include "ui/widgets/living_character_hero_widget.h"

#include <QColor>
#include <QFontMetrics>
#include <QHideEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QRadialGradient>
#include <QShowEvent>
#include <QSizePolicy>

#include <algorithm>
#include <cmath>

namespace
{

constexpr qreal kPi = 3.14159265358979323846;

qreal clamp01(const qreal value)
{
    return std::clamp(value, 0.0, 1.0);
}

qreal scoreFraction(const double score)
{
    if (score < 0.0)
    {
        return -1.0;
    }
    return clamp01(score / 100.0);
}

QColor validColor(const QString &value, const QColor &fallback)
{
    const QColor color(value);
    return color.isValid() ? color : fallback;
}

QColor mix(const QColor &a, const QColor &b, const qreal t)
{
    const qreal clamped = clamp01(t);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * clamped,
                            a.greenF() + (b.greenF() - a.greenF()) * clamped,
                            a.blueF() + (b.blueF() - a.blueF()) * clamped,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * clamped);
}

QColor stateAccent(const QString &stateId, const QColor &primary, const QColor &secondary)
{
    if (stateId == QStringLiteral("energy_issue"))
    {
        return mix(secondary, QColor(92, 210, 255), 0.55);
    }
    if (stateId == QStringLiteral("crit_issue"))
    {
        return mix(primary, QColor(255, 112, 116), 0.55);
    }
    if (stateId == QStringLiteral("low_team_synergy"))
    {
        return QColor(255, 194, 96);
    }
    if (stateId == QStringLiteral("unstable_build"))
    {
        return QColor(255, 151, 88);
    }
    if (stateId == QStringLiteral("healthy_build"))
    {
        return QColor(108, 224, 164);
    }
    return mix(primary, secondary, 0.45);
}

QString stateLabel(const QString &stateId)
{
    if (stateId == QStringLiteral("healthy_build"))
    {
        return QString::fromUtf8(u8"جاهزة");
    }
    if (stateId == QStringLiteral("unstable_build"))
    {
        return QString::fromUtf8(u8"غير مستقرة");
    }
    if (stateId == QStringLiteral("energy_issue"))
    {
        return QString::fromUtf8(u8"شحن الطاقة غير مستقر");
    }
    if (stateId == QStringLiteral("crit_issue"))
    {
        return QString::fromUtf8(u8"توازن الضربة الحرجة يحتاج تحسين");
    }
    if (stateId == QStringLiteral("low_team_synergy"))
    {
        return QString::fromUtf8(u8"توافق الفريق منخفض");
    }
    if (stateId == QStringLiteral("account_personalized"))
    {
        return QString::fromUtf8(u8"تحليل مخصص للحساب");
    }
    return QString::fromUtf8(u8"تحليل عام");
}

QString assetStateLabel(const QString &stateId)
{
    if (stateId == QStringLiteral("loaded"))
    {
        return QString::fromUtf8(u8"الصورة جاهزة");
    }
    if (stateId == QStringLiteral("placeholder"))
    {
        return QString::fromUtf8(u8"الصورة الرسمية غير متاحة بعد");
    }
    if (stateId == QStringLiteral("asset_pending"))
    {
        return QString::fromUtf8(u8"الصورة الرسمية غير متاحة بعد");
    }
    return QString::fromUtf8(u8"الصورة الرسمية غير متاحة بعد");
}

QString elided(const QFontMetrics &metrics, const QString &text, const int width)
{
    return metrics.elidedText(text, Qt::ElideRight, std::max(20, width));
}

void drawBadge(QPainter &painter, const QRectF &rect, const QString &text, const QColor &accent)
{
    QColor fill = accent;
    fill.setAlpha(34);
    QColor border = accent;
    border.setAlpha(120);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(fill);
    painter.drawRoundedRect(rect, 10, 10);
    painter.setPen(QColor(232, 238, 246));
    QFont font = painter.font();
    font.setPointSizeF(8.5);
    font.setBold(true);
    painter.setFont(font);
    painter.drawText(rect.adjusted(8, 0, -8, 0), Qt::AlignCenter, text);
}

} // namespace

LivingCharacterHeroWidget::LivingCharacterHeroWidget(QWidget *parent)
    : QWidget(parent)
{
    setMinimumHeight(286);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    m_timer.setInterval(96);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        onAnimationTick();
    });
}

void LivingCharacterHeroWidget::setModel(const LivingCharacterHeroModel &model)
{
    m_model = model;
    update();
}

LivingCharacterHeroModel LivingCharacterHeroWidget::model() const
{
    return m_model;
}

void LivingCharacterHeroWidget::setLowMotionMode(const bool enabled)
{
    if (m_lowMotionMode == enabled)
    {
        return;
    }
    m_lowMotionMode = enabled;
    if (m_lowMotionMode)
    {
        stopAnimation();
    }
    else
    {
        startAnimationIfNeeded();
    }
    update();
}

bool LivingCharacterHeroWidget::lowMotionMode() const
{
    return m_lowMotionMode;
}

bool LivingCharacterHeroWidget::animationActiveForTest() const
{
    return m_timer.isActive();
}

void LivingCharacterHeroWidget::advanceForTest(const qint64 elapsedMs)
{
    m_phase += static_cast<qreal>(std::max<qint64>(0, elapsedMs)) / 1000.0;
    update();
}

void LivingCharacterHeroWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform, true);

    const QRectF bounds = rect();
    const QRectF scene = bounds.adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor primary = validColor(m_model.asset.themeColorPrimary, QColor(38, 52, 82));
    const QColor secondary = validColor(m_model.asset.themeColorSecondary, QColor(83, 121, 154));
    const QColor accent = stateAccent(m_model.visualStateId, primary, secondary);
    const bool personalized = m_model.previewTypeId == QStringLiteral("account_personalized");
    const qreal motion = m_lowMotionMode ? 0.0 : m_phase;
    const qreal breath = 0.5 + 0.5 * std::sin(motion * 0.78);
    const qreal intensity = (personalized ? 1.0 : 0.76) * (0.88 + 0.12 * breath);

    QLinearGradient bg(scene.topLeft() + QPointF(std::sin(motion * 0.22) * 18.0, 0.0),
                       scene.bottomRight() + QPointF(std::cos(motion * 0.18) * 22.0, 0.0));
    bg.setColorAt(0.0, primary.darker(185));
    bg.setColorAt(0.48, mix(primary, secondary, 0.46).darker(142));
    bg.setColorAt(1.0, secondary.darker(176));
    painter.fillRect(scene, bg);

    QRadialGradient glow(scene.center() + QPointF(width() * 0.12, -height() * 0.05), width() * (0.62 + 0.04 * breath));
    QColor glowColor = accent;
    glowColor.setAlphaF(0.18 * intensity);
    glow.setColorAt(0.0, glowColor);
    glowColor.setAlpha(0);
    glow.setColorAt(1.0, glowColor);
    painter.fillRect(scene, glow);

    painter.save();
    painter.setClipRect(scene);
    for (int i = 0; i < 8; ++i)
    {
        const qreal seed = static_cast<qreal>(i + 1);
        const qreal x = scene.left() + std::fmod(seed * 97.0 + std::sin(motion * 0.17 + seed) * 10.0, scene.width());
        const qreal y = scene.top() + std::fmod(seed * 43.0 + std::cos(motion * 0.13 + seed) * 8.0, scene.height());
        QColor point = mix(primary.lighter(150), secondary.lighter(145), std::fmod(seed * 0.21, 1.0));
        point.setAlpha(38);
        painter.setPen(Qt::NoPen);
        painter.setBrush(point);
        painter.drawEllipse(QPointF(x, y), 1.4 + (i % 3), 1.4 + (i % 3));
    }
    painter.restore();

    const QRectF artRect(scene.left() + scene.width() * 0.05,
                         scene.top() + 18.0,
                         scene.width() * 0.42,
                         scene.height() - 36.0);
    const QPointF artCenter = artRect.center();

    painter.save();
    QColor ringColor = accent;
    ringColor.setAlphaF(0.22 * intensity);
    painter.setPen(QPen(ringColor, 2.0));
    painter.setBrush(Qt::NoBrush);
    const qreal ringPulse = 6.0 * breath;
    painter.drawEllipse(artCenter, artRect.width() * 0.36 + ringPulse, artRect.height() * 0.36 + ringPulse);
    ringColor.setAlphaF(0.34 * intensity);
    painter.setPen(QPen(ringColor, 1.3));
    painter.drawArc(artRect.adjusted(18, 18, -18, -18), static_cast<int>((motion * 22.0) * 16), 238 * 16);
    painter.restore();

    bool drewLocalAsset = false;
    if (m_model.asset.hasRenderableLocalAsset && !m_model.asset.localPath.trimmed().isEmpty())
    {
        if (m_loadedPixmapPath != m_model.asset.localPath)
        {
            m_loadedPixmapPath = m_model.asset.localPath;
            m_loadedPixmap = QPixmap(m_model.asset.localPath);
        }
        if (!m_loadedPixmap.isNull())
        {
            const QPixmap scaled = m_loadedPixmap.scaled(artRect.size().toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const QPointF topLeft(artRect.center().x() - scaled.width() / 2.0, artRect.bottom() - scaled.height());
            painter.drawPixmap(topLeft, scaled);
            drewLocalAsset = true;
        }
    }

    if (!drewLocalAsset)
    {
        QPainterPath body;
        body.addRoundedRect(QRectF(artCenter.x() - artRect.width() * 0.22,
                                   artCenter.y() - artRect.height() * 0.03,
                                   artRect.width() * 0.44,
                                   artRect.height() * 0.48),
                            36,
                            36);
        body.addEllipse(QRectF(artCenter.x() - artRect.width() * 0.13,
                               artCenter.y() - artRect.height() * 0.29,
                               artRect.width() * 0.26,
                               artRect.width() * 0.26));
        QColor silhouette = mix(primary.lighter(128), secondary.lighter(132), 0.42);
        silhouette.setAlpha(118);
        painter.setPen(Qt::NoPen);
        painter.setBrush(silhouette);
        painter.drawPath(body);

        QColor inner = QColor(240, 247, 255);
        inner.setAlpha(170);
        QFont initialsFont = painter.font();
        initialsFont.setPointSizeF(std::max<qreal>(22.0, artRect.height() * 0.12));
        initialsFont.setBold(true);
        painter.setFont(initialsFont);
        painter.setPen(inner);
        painter.drawText(QRectF(artCenter.x() - artRect.width() * 0.28,
                                artCenter.y() - artRect.height() * 0.16,
                                artRect.width() * 0.56,
                                artRect.height() * 0.34),
                         Qt::AlignCenter,
                         m_model.asset.initials);

        QFont pendingFont = painter.font();
        pendingFont.setPointSizeF(8.8);
        pendingFont.setBold(false);
        painter.setFont(pendingFont);
        QColor pending = QColor(230, 238, 246);
        pending.setAlpha(142);
        painter.setPen(pending);
        painter.drawText(QRectF(artRect.left() + 16,
                                artRect.bottom() - 34,
                                artRect.width() - 32,
                                22),
                         Qt::AlignCenter,
                         QString::fromUtf8(u8"الصورة الرسمية غير متاحة بعد"));
    }

    QColor focus = accent;
    focus.setAlphaF((m_model.visualStateId == QStringLiteral("unstable_build") ? 0.42 : 0.26) * intensity);
    painter.setPen(QPen(focus, m_model.visualStateId == QStringLiteral("crit_issue") ? 3.0 : 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(scene.adjusted(1.5, 1.5, -1.5, -1.5), 18, 18);

    const QRectF textRect(scene.left() + scene.width() * 0.49,
                          scene.top() + 22.0,
                          scene.width() * 0.47,
                          scene.height() - 42.0);
    painter.setPen(QColor(238, 244, 250));
    QFont titleFont = painter.font();
    titleFont.setPointSizeF(22.0);
    titleFont.setBold(true);
    painter.setFont(titleFont);
    painter.drawText(QRectF(textRect.left(), textRect.top(), textRect.width(), 32),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     elided(QFontMetrics(titleFont), m_model.characterName.trimmed().isEmpty() ? QString::fromUtf8(u8"اختر شخصية") : m_model.characterName, static_cast<int>(textRect.width())));

    QFont subFont = painter.font();
    subFont.setPointSizeF(10.5);
    subFont.setBold(false);
    painter.setFont(subFont);
    painter.setPen(QColor(202, 216, 230));
    painter.drawText(QRectF(textRect.left(), textRect.top() + 35, textRect.width(), 24),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     elided(QFontMetrics(subFont), m_model.gameName.trimmed().isEmpty() ? QString::fromUtf8(u8"سجل شخصيات LiveGame") : m_model.gameName, static_cast<int>(textRect.width())));

    qreal badgeX = textRect.left();
    qreal badgeY = textRect.top() + 66;
    const int maxBadges = std::min(4, static_cast<int>(m_model.badges.size()));
    for (int i = 0; i < maxBadges; ++i)
    {
        QString badgeText = m_model.badges.at(i);
        badgeText.replace(QLatin1Char('_'), QLatin1Char(' '));
        const qreal badgeWidth = std::clamp<qreal>(QFontMetrics(subFont).horizontalAdvance(badgeText) + 22.0, 72.0, 146.0);
        if (badgeX + badgeWidth > textRect.right())
        {
            badgeX = textRect.left();
            badgeY += 30.0;
        }
        drawBadge(painter, QRectF(badgeX, badgeY, badgeWidth, 24.0), badgeText, accent);
        badgeX += badgeWidth + 8.0;
    }

    const QRectF hudRect(textRect.left(), textRect.top() + 112.0, textRect.width(), 92.0);
    const qreal health = scoreFraction(m_model.buildHealthScore);
    const qreal readiness = scoreFraction(m_model.combatReadinessScore);
    const qreal team = scoreFraction(m_model.teamCompatibilityScore);
    const QPointF ringCenter(hudRect.left() + 48.0, hudRect.center().y());
    const QRectF ringRect(ringCenter.x() - 34.0, ringCenter.y() - 34.0, 68.0, 68.0);

    painter.setPen(QPen(QColor(255, 255, 255, 38), 7.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(ringRect, 90 * 16, -360 * 16);
    if (health >= 0.0)
    {
        QColor healthColor = mix(QColor(255, 126, 96), QColor(112, 228, 164), health);
        painter.setPen(QPen(healthColor, 7.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(ringRect, 90 * 16, static_cast<int>(-360.0 * health * 16.0));
    }

    QFont metricFont = painter.font();
    metricFont.setPointSizeF(13.0);
    metricFont.setBold(true);
    painter.setFont(metricFont);
    painter.setPen(QColor(245, 249, 252));
    painter.drawText(ringRect, Qt::AlignCenter, health >= 0.0 ? QString::number(m_model.buildHealthScore, 'f', 0) : QStringLiteral("--"));

    QFont labelFont = painter.font();
    labelFont.setPointSizeF(9.0);
    labelFont.setBold(false);
    painter.setFont(labelFont);
    painter.setPen(QColor(198, 213, 226));
    painter.drawText(QRectF(ringRect.left() - 6, ringRect.bottom() + 2, ringRect.width() + 12, 18), Qt::AlignCenter, QString::fromUtf8(u8"البناء"));

    const QRectF arcRect(hudRect.left() + 104.0, hudRect.top() + 5.0, 132.0, 72.0);
    QColor readinessColor = accent;
    readinessColor.setAlpha(190);
    painter.setPen(QPen(QColor(255, 255, 255, 30), 4.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(arcRect, 210 * 16, -240 * 16);
    if (readiness >= 0.0)
    {
        painter.setPen(QPen(readinessColor, 4.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(arcRect, 210 * 16, static_cast<int>(-240.0 * readiness * 16.0));
    }
    painter.setPen(QColor(223, 234, 242));
    painter.drawText(QRectF(arcRect.left(), arcRect.center().y() - 8, arcRect.width(), 18),
                     Qt::AlignCenter,
                     readiness >= 0.0 ? QString::fromUtf8(u8"القتال %1").arg(QString::number(m_model.combatReadinessScore, 'f', 0)) : QString::fromUtf8(u8"القتال --"));

    const QRectF smallArc(textRect.right() - 88.0, hudRect.top() + 10.0, 72.0, 72.0);
    QColor teamColor = QColor(110, 205, 255);
    if (m_model.visualStateId == QStringLiteral("low_team_synergy"))
    {
        teamColor = QColor(255, 194, 96);
    }
    painter.setPen(QPen(QColor(255, 255, 255, 26), 3.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(smallArc, 210 * 16, -240 * 16);
    if (team >= 0.0)
    {
        painter.setPen(QPen(teamColor, 3.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(smallArc, 210 * 16, static_cast<int>(-240.0 * team * 16.0));
    }
    painter.setPen(QColor(223, 234, 242));
    painter.drawText(smallArc, Qt::AlignCenter, team >= 0.0 ? QString::number(m_model.teamCompatibilityScore, 'f', 0) : QStringLiteral("--"));

    const QRectF issueRect(textRect.left(), textRect.top() + 208.0, textRect.width(), 28.0);
    QColor issueFill = accent;
    issueFill.setAlpha(28);
    painter.setPen(QPen(accent, 1.2));
    painter.setBrush(issueFill);
    painter.drawRoundedRect(issueRect, 12, 12);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QColor(234, 240, 246));
    painter.drawText(issueRect.adjusted(12, 0, -12, 0),
                     Qt::AlignVCenter | Qt::AlignLeft,
                     elided(QFontMetrics(labelFont),
                            m_model.mainIssue.trimmed().isEmpty() ? stateLabel(m_model.visualStateId) : m_model.mainIssue,
                            static_cast<int>(issueRect.width() - 24)));

    const QRectF upgradeRect(textRect.left(), issueRect.bottom() + 8.0, textRect.width(), 24.0);
    painter.setPen(QColor(206, 220, 232));
    painter.drawText(upgradeRect,
                     Qt::AlignVCenter | Qt::AlignLeft,
                     elided(QFontMetrics(labelFont),
                            m_model.nextUpgrade.trimmed().isEmpty() ? QString::fromUtf8(u8"أفضل خطوة الآن: ابنِ هذه الشخصية") : m_model.nextUpgrade,
                            static_cast<int>(upgradeRect.width())));

    const QRectF footer(scene.left() + 16, scene.bottom() - 28, scene.width() - 32, 18);
    const QString previewLabel = personalized
        ? QString::fromUtf8(u8"تحليل مخصص للحساب")
        : QString::fromUtf8(u8"تحليل عام");
    painter.setPen(QColor(186, 201, 214));
    painter.drawText(footer,
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QString::fromUtf8(u8"%1 | %2 | %3 | الثقة %4")
                         .arg(previewLabel,
                              assetStateLabel(m_model.asset.assetStateId),
                              m_model.dataVersion.trimmed().isEmpty() ? QString::fromUtf8(u8"السجل قيد الربط") : m_model.dataVersion,
                              QString::number(m_model.confidence, 'f', 2)));
    painter.drawText(footer,
                     Qt::AlignRight | Qt::AlignVCenter,
                     elided(QFontMetrics(labelFont),
                            m_model.sourceLabel.trimmed().isEmpty() ? m_model.asset.assetSource : m_model.sourceLabel,
                            static_cast<int>(scene.width() * 0.34)));
}

void LivingCharacterHeroWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    startAnimationIfNeeded();
}

void LivingCharacterHeroWidget::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    stopAnimation();
}

void LivingCharacterHeroWidget::startAnimationIfNeeded()
{
    if (m_lowMotionMode || !isVisible())
    {
        return;
    }
    if (!m_clock.isValid())
    {
        m_clock.start();
    }
    if (!m_timer.isActive())
    {
        m_timer.start();
    }
}

void LivingCharacterHeroWidget::stopAnimation()
{
    if (m_timer.isActive())
    {
        m_timer.stop();
    }
}

void LivingCharacterHeroWidget::onAnimationTick()
{
    if (m_lowMotionMode || !isVisible())
    {
        stopAnimation();
        return;
    }

    if (!m_clock.isValid())
    {
        m_clock.start();
    }
    m_phase = static_cast<qreal>(m_clock.elapsed()) / 1000.0;
    update();
}
