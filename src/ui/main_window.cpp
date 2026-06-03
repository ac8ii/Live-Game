#include "ui/main_window.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFont>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLayout>
#include <QLinearGradient>
#include <QHideEvent>
#include <QJsonObject>
#include <QMenu>
#include <QMoveEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSize>
#include <QSplitter>
#include <QStyle>
#include <QStackedWidget>
#include <QPlainTextEdit>
#include <QTimer>
#include <QUuid>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QWidget>

#include <utility>

#include "core/session_state.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"
#include "context/game_story_brief_service.h"
#include "context/quest_ocr_service.h"
#include "context/quest_help_service.h"
#include "context/quest_search_query_builder.h"
#include "auth/backend_auth_client.h"
#include "core/logging.h"
#include "ui/account_dialog.h"
#include "ui/character_lab_view.h"
#include "ui/chameleon_mode_controller.h"
#include "ui/game_story_brief_dialog.h"
#include "ui/game_packs_view.h"
#include "ui/login_dialog.h"
#include "ui/livegame_desktop_widgets.h"
#include "ui/mascot_art_widget.h"
#include "ui/modern_window_chrome.h"
#include "ui/nyra/nyra_controller.h"
#include "ui/nyra/nyra_presence_widget.h"
#include "ui/overlay_theme.h"
#include "ui/overlay_theme_preview_widget.h"
#include "ui/quest_assist_controller.h"
#include "ui/quest_assist_overlay_window.h"
#include "ui/quest_help_dialog.h"
#include "ui/subscription_dialog.h"
#include "ui/guide_view.h"
#include "ui/windows_window_chrome.h"
#include "ui/widgets/LiveGameButton.hpp"
#include "ui/widgets/LiveGameSurface.hpp"

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#endif

namespace
{

const QString kChameleonModeCategory = QStringLiteral("ChameleonMode");
constexpr int kWorkspaceInteractionSettleMs = 180;
constexpr int kFramelessResizeBorderDip = 8;
constexpr int kMaximizedSafeMarginDip = 6;
constexpr bool kUseCustomFramelessChrome = true;
#if defined(Q_OS_WIN)
constexpr int kQuestAssistHotkeyId = 0x5148;
#endif

bool localAuthBypassRequested()
{
    const QString bypassFlag = qEnvironmentVariable("LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS").trimmed();
    return bypassFlag == QStringLiteral("1")
        || bypassFlag.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0
        || bypassFlag.compare(QStringLiteral("yes"), Qt::CaseInsensitive) == 0
        || bypassFlag.compare(QStringLiteral("on"), Qt::CaseInsensitive) == 0;
}

bool liveGameAuthBypassEnabled()
{
    if (kLiveGameAuthBypassEnabled)
    {
        return true;
    }

    if (!localAuthBypassRequested())
    {
        return false;
    }

#if defined(NDEBUG)
    static bool releaseBlockedLogged = false;
    if (!releaseBlockedLogged)
    {
        releaseBlockedLogged = true;
        logWarning(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_RELEASE_BLOCKED"));
    }
    return false;
#else
    return true;
#endif
}

QString localDevBypassEmail()
{
    return QStringLiteral("developer@local.livegame");
}

QString localDevBypassToken()
{
#if defined(NDEBUG)
    return QString();
#else
    const QString token = qEnvironmentVariable("LIVEGAME_LOCAL_AUTH_BYPASS_TOKEN").trimmed();
    return token.isEmpty() ? QStringLiteral("debug-local-auth-bypass") : token;
#endif
}

QString historyIntegrityHash(const QString &text)
{
    return QString::fromLatin1(QCryptographicHash::hash(Utility::normalizeComparableText(text).toUtf8(),
                                                        QCryptographicHash::Sha1).toHex().left(12));
}

const ChameleonThemePack &fallbackChameleonPack()
{
    static const ChameleonThemePack pack = ChameleonThemeRegistry::builtInDefaultPack();
    return pack;
}

QColor withOpacity(QColor color, const qreal opacity)
{
    color.setAlphaF(qBound(0.0, opacity, 1.0));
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

QString effectiveMotifId(const ChameleonThemePack &pack)
{
    const QString motifFamily = pack.motifFamily.trimmed().toCaseFolded();
    if (!motifFamily.isEmpty())
    {
        return motifFamily;
    }
    const QString animationId = pack.animation.id.trimmed().toCaseFolded();
    if (!animationId.isEmpty())
    {
        return animationId;
    }
    if (pack.packId.contains(QStringLiteral("seven_deadly_sins"), Qt::CaseInsensitive))
    {
        return QStringLiteral("royal_aura");
    }
    return QStringLiteral("livegame_breathe");
}

struct ButtonPalette
{
    QColor border;
    QColor text;
    QColor focus;
    QColor disabledFill;
    QColor disabledBorder;
    QColor disabledText;
    QColor start;
    QColor mid;
    QColor end;
    QColor hoverBorder;
    QColor hoverStart;
    QColor hoverMid;
    QColor hoverEnd;
    QColor pressedBorder;
    QColor pressedStart;
    QColor pressedMid;
    QColor pressedEnd;
};

QString buildFilledButtonStyle(const ButtonPalette &palette,
                               const QString &selector = QStringLiteral("QPushButton"))
{
    QString style = QStringLiteral(
        "%1 {"
        "border-radius: 14px;"
        "padding: 10px 16px;"
        "font-weight: 760;"
        "color: %2;"
        "border: 1px solid %3;"
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
        "stop:0 %4,"
        "stop:0.52 %5,"
        "stop:1 %6);"
        "}"
        "%1:hover {"
        "border-color: %7;"
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
        "stop:0 %8,"
        "stop:0.52 %9,"
        "stop:1 %10);"
        "}"
        "%1:pressed {"
        "border-color: %11;"
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:1,"
        "stop:0 %12,"
        "stop:0.52 %13,"
        "stop:1 %14);"
        "}"
        "%1:focus {"
        "border-color: %15;"
        "}"
        "%1:disabled {"
        "color: %16;"
        "border-color: %17;"
        "background: %18;"
        "}");
    style = style.arg(selector);
    style = style.arg(palette.text.name(QColor::HexRgb));
    style = style.arg(palette.border.name(QColor::HexRgb));
    style = style.arg(palette.start.name(QColor::HexArgb));
    style = style.arg(palette.mid.name(QColor::HexArgb));
    style = style.arg(palette.end.name(QColor::HexArgb));
    style = style.arg(palette.hoverBorder.name(QColor::HexRgb));
    style = style.arg(palette.hoverStart.name(QColor::HexArgb));
    style = style.arg(palette.hoverMid.name(QColor::HexArgb));
    style = style.arg(palette.hoverEnd.name(QColor::HexArgb));
    style = style.arg(palette.pressedBorder.name(QColor::HexRgb));
    style = style.arg(palette.pressedStart.name(QColor::HexArgb));
    style = style.arg(palette.pressedMid.name(QColor::HexArgb));
    style = style.arg(palette.pressedEnd.name(QColor::HexArgb));
    style = style.arg(palette.focus.name(QColor::HexRgb));
    style = style.arg(palette.disabledText.name(QColor::HexRgb));
    style = style.arg(palette.disabledBorder.name(QColor::HexArgb));
    style = style.arg(palette.disabledFill.name(QColor::HexArgb));
    return style;
}

class ChameleonBackdropWidget final : public QWidget
{
public:
    explicit ChameleonBackdropWidget(QWidget *parent = nullptr)
        : QWidget(parent)
        , m_previousPack(fallbackChameleonPack())
        , m_pack(fallbackChameleonPack())
    {
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        m_transition = new QVariantAnimation(this);
        m_transition->setDuration(260);
        m_transition->setStartValue(0.0);
        m_transition->setEndValue(1.0);
        m_transition->setEasingCurve(QEasingCurve::InOutCubic);
        connect(m_transition, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_mix = value.toReal();
            m_staticLayer = QPixmap();
            update();
        });
        connect(m_transition, &QVariantAnimation::finished, this, [this]() {
            m_previousPack = m_pack;
            m_mix = 1.0;
            m_staticLayer = QPixmap();
            update();
        });
    }

    void setInteractionPerformanceMode(const bool enabled)
    {
        if (m_interactionPerformanceMode == enabled)
        {
            return;
        }

        m_interactionPerformanceMode = enabled;
    }

    void setThemePack(const ChameleonThemePack &pack)
    {
        if (!pack.isValid())
        {
            return;
        }

        if (!m_initialized)
        {
            m_initialized = true;
            m_previousPack = pack;
            m_pack = pack;
            m_mix = 1.0;
            m_staticLayer = QPixmap();
            update();
            return;
        }

        if (m_pack.packId == pack.packId)
        {
            m_previousPack = pack;
            m_pack = pack;
            m_mix = 1.0;
            m_staticLayer = QPixmap();
            update();
            return;
        }

        m_previousPack = m_pack;
        m_pack = pack;
        m_mix = 0.0;

        if (!isVisible())
        {
            m_previousPack = m_pack;
            m_mix = 1.0;
            m_staticLayer = QPixmap();
            update();
            return;
        }

        m_transition->stop();
        m_transition->start();
    }

    void setRuntimeStatus(const RuntimeStatusSnapshot &snapshot)
    {
        const QString oldGameId = m_runtimeStatus.activeGameId;
        const RuntimeContentType oldContentType = m_runtimeStatus.activeContentType;
        m_runtimeStatus = snapshot;
        if (oldGameId != snapshot.activeGameId || oldContentType != snapshot.activeContentType)
        {
            m_staticLayer = QPixmap();
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF bounds = rect();
        if (bounds.isEmpty())
        {
            return;
        }

        if (findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr)
        {
            QLinearGradient nativeFill(bounds.topLeft(), bounds.bottomRight());
            nativeFill.setColorAt(0.0, QColor(QStringLiteral("#0F1115")));
            nativeFill.setColorAt(0.58, QColor(QStringLiteral("#111722")));
            nativeFill.setColorAt(1.0, QColor(QStringLiteral("#0B0D12")));
            painter.fillRect(bounds, nativeFill);
            QLinearGradient cinemaWash(bounds.topLeft(), bounds.topRight());
            cinemaWash.setColorAt(0.0, QColor(103, 92, 255, 22));
            cinemaWash.setColorAt(0.44, QColor(63, 203, 142, 8));
            cinemaWash.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(bounds, cinemaWash);
            return;
        }

        const QColor primary = mixColors(m_previousPack.accent.primary, m_pack.accent.primary, m_mix);
        const QColor secondary = mixColors(m_previousPack.accent.secondary, m_pack.accent.secondary, m_mix);
        const QColor highlight = mixColors(m_previousPack.accent.highlight, m_pack.accent.highlight, m_mix);
        const QColor plaqueStart = mixColors(m_previousPack.accent.plaqueStart, m_pack.accent.plaqueStart, m_mix);
        const QColor plaqueEnd = mixColors(m_previousPack.accent.plaqueEnd, m_pack.accent.plaqueEnd, m_mix);
        const QColor aura = mixColors(m_previousPack.glow.aura, m_pack.glow.aura, m_mix);
        const qreal defaultPackInfluence = qBound<qreal>(
            0.0,
            (m_previousPack.isDefaultPack ? (1.0 - m_mix) : 0.0) + (m_pack.isDefaultPack ? m_mix : 0.0),
            1.0);
        const bool gameDetected = m_runtimeStatus.activeContentType == RuntimeContentType::Game
            && !m_runtimeStatus.activeGameId.trimmed().isEmpty()
            && !m_pack.isDefaultPack;

        const QSize cacheSize = size();
        const qreal dpr = devicePixelRatioF();
        if (m_staticLayer.isNull()
            || m_staticLayer.size() != (cacheSize * dpr)
            || !qFuzzyCompare(m_staticLayer.devicePixelRatio(), dpr)
            || m_staticLayerPackId != m_pack.packId
            || m_staticLayerPreviousPackId != m_previousPack.packId
            || !qFuzzyCompare(m_staticLayerMix, m_mix))
        {
            m_staticLayer = QPixmap(cacheSize * dpr);
            m_staticLayer.setDevicePixelRatio(dpr);
            m_staticLayer.fill(Qt::transparent);

            QPainter cachePainter(&m_staticLayer);
            cachePainter.setRenderHint(QPainter::Antialiasing, true);
            const QRectF cacheBounds(QPointF(0.0, 0.0), QSizeF(cacheSize));

            QLinearGradient base(cacheBounds.topLeft(), cacheBounds.bottomLeft());
            base.setColorAt(0.0,
                            mixColors(mixColors(plaqueStart, QColor(13, 18, 29), 0.56),
                                      QColor(QStringLiteral("#081019")),
                                      0.72 * defaultPackInfluence));
            base.setColorAt(0.58,
                            mixColors(mixColors(plaqueEnd, QColor(9, 13, 22), 0.50),
                                      QColor(QStringLiteral("#0a1220")),
                                      0.74 * defaultPackInfluence));
            base.setColorAt(1.0,
                            mixColors(mixColors(plaqueEnd.darker(135), QColor(6, 9, 15), 0.34),
                                      QColor(QStringLiteral("#05070a")),
                                      0.76 * defaultPackInfluence));
            cachePainter.fillRect(cacheBounds, base);

            QLinearGradient topWash(cacheBounds.topLeft(), cacheBounds.topRight());
            topWash.setColorAt(0.0, withOpacity(highlight, 0.040 + (0.022 * defaultPackInfluence)));
            topWash.setColorAt(0.45, withOpacity(secondary, 0.020 + (0.016 * defaultPackInfluence)));
            topWash.setColorAt(1.0, QColor(255, 255, 255, 0));
            cachePainter.fillRect(QRectF(cacheBounds.left(),
                                         cacheBounds.top(),
                                         cacheBounds.width(),
                                         cacheBounds.height() * 0.28),
                                  topWash);

            if (gameDetected)
            {
                const QPixmap artwork = resolvedArtwork();
                if (!artwork.isNull())
                {
                    const QRectF artTarget(cacheBounds.left() + (cacheBounds.width() * 0.30),
                                           cacheBounds.top(),
                                           cacheBounds.width() * 0.70,
                                           cacheBounds.height());
                    QPixmap scaledArtwork = artwork.scaled(artTarget.size().toSize(),
                                                           Qt::KeepAspectRatioByExpanding,
                                                           Qt::SmoothTransformation);
                    const QRectF drawRect(artTarget.left() - ((scaledArtwork.width() - artTarget.width()) * 0.52),
                                          artTarget.top() - ((scaledArtwork.height() - artTarget.height()) * 0.50),
                                          scaledArtwork.width(),
                                          scaledArtwork.height());
                    cachePainter.setOpacity(0.18);
                    cachePainter.drawPixmap(drawRect.topLeft(), scaledArtwork);
                    cachePainter.setOpacity(1.0);
                    QLinearGradient artVeil(artTarget.topLeft(), artTarget.topRight());
                    artVeil.setColorAt(0.0, QColor(5, 8, 14, 235));
                    artVeil.setColorAt(0.36, QColor(5, 8, 14, 184));
                    artVeil.setColorAt(1.0, QColor(5, 8, 14, 220));
                    cachePainter.fillRect(artTarget, artVeil);
                }
            }
            else
            {
                QRadialGradient idleCore(cacheBounds.center().x(),
                                         cacheBounds.bottom() - (cacheBounds.height() * 0.14),
                                         cacheBounds.width() * 0.36);
                idleCore.setColorAt(0.0, withOpacity(QColor(QStringLiteral("#68eaff")), 0.085));
                idleCore.setColorAt(0.48, withOpacity(QColor(QStringLiteral("#247c9b")), 0.024));
                idleCore.setColorAt(1.0, QColor(0, 216, 255, 0));
                cachePainter.fillRect(cacheBounds, idleCore);
            }

            QLinearGradient sideTone(cacheBounds.right(), cacheBounds.top(), cacheBounds.left(), cacheBounds.top());
            sideTone.setColorAt(0.0, withOpacity(primary, gameDetected ? 0.060 : 0.036));
            sideTone.setColorAt(0.24, withOpacity(secondary, gameDetected ? 0.026 : 0.016));
            sideTone.setColorAt(1.0, QColor(255, 255, 255, 0));
            cachePainter.fillRect(cacheBounds, sideTone);

            QLinearGradient vignette(cacheBounds.topLeft(), cacheBounds.bottomLeft());
            vignette.setColorAt(0.0, QColor(5, 8, 14, 72));
            vignette.setColorAt(0.38, QColor(5, 8, 14, 0));
            vignette.setColorAt(1.0, QColor(3, 5, 10, 132));
            cachePainter.fillRect(cacheBounds, vignette);

            m_staticLayerPackId = m_pack.packId;
            m_staticLayerPreviousPackId = m_previousPack.packId;
            m_staticLayerMix = m_mix;
        }

        painter.drawPixmap(QPoint(0, 0), m_staticLayer);

        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Screen);

        QRadialGradient leftChamber(bounds.left() + (bounds.width() * 0.16),
                                    bounds.top() + (bounds.height() * 0.42),
                                    bounds.width() * 0.58);
        leftChamber.setColorAt(0.0, withOpacity(aura, gameDetected ? 0.075 : 0.055));
        leftChamber.setColorAt(0.34, withOpacity(secondary, gameDetected ? 0.028 : 0.022));
        leftChamber.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(bounds, leftChamber);

        QRadialGradient stageFocus(bounds.left() + (bounds.width() * 0.68),
                                   bounds.top() + (bounds.height() * 0.44),
                                   bounds.width() * 0.52);
        stageFocus.setColorAt(0.0, withOpacity(highlight, gameDetected ? 0.046 : 0.034));
        stageFocus.setColorAt(0.30, withOpacity(primary, gameDetected ? 0.024 : 0.018));
        stageFocus.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(bounds, stageFocus);
        painter.restore();

        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Screen);
        QLinearGradient mistBand(bounds.left(),
                                 bounds.top() + (bounds.height() * 0.30),
                                 bounds.right(),
                                 bounds.bottom() - (bounds.height() * 0.18));
        mistBand.setColorAt(0.0, QColor(255, 255, 255, 0));
        mistBand.setColorAt(0.36, withOpacity(secondary, 0.012));
        mistBand.setColorAt(0.60, withOpacity(primary, 0.018));
        mistBand.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(bounds, mistBand);
        painter.restore();

        painter.save();
        painter.setPen(QPen(withOpacity(mixColors(highlight, primary, 0.22), 0.105), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(bounds.left() + 42.0, bounds.top() + 30.0),
                         QPointF(bounds.left() + qMin(bounds.width() * 0.24, 220.0), bounds.top() + 30.0));
        painter.drawArc(QRectF(bounds.left() - (bounds.width() * 0.11),
                               bounds.top() + (bounds.height() * 0.18),
                               bounds.width() * 0.40,
                               bounds.height() * 0.62),
                        282 * 16,
                        66 * 16);
        painter.setPen(QPen(withOpacity(mixColors(secondary, highlight, 0.28), 0.070), 1.0));
        painter.drawArc(QRectF(bounds.right() - (bounds.width() * 0.38),
                               bounds.top() + (bounds.height() * 0.08),
                               bounds.width() * 0.50,
                               bounds.height() * 0.76),
                        154 * 16,
                        74 * 16);
        painter.restore();
    }

private:
    QPixmap resolvedArtwork()
    {
        const QString cacheKey = m_pack.packId + QLatin1Char('|') + m_runtimeStatus.activeGameId.trimmed();
        if (m_artworkCacheKey == cacheKey)
        {
            return m_artwork;
        }

        m_artworkCacheKey = cacheKey;
        m_artwork = QPixmap();
        QStringList candidates = m_pack.artworkPaths;
        if (!m_pack.fallbackArtworkPath.trimmed().isEmpty())
        {
            candidates.append(m_pack.fallbackArtworkPath.trimmed());
        }
        for (const QString &candidate : std::as_const(candidates))
        {
            const QString path = candidate.trimmed();
            if (path.isEmpty())
            {
                continue;
            }
            QPixmap pixmap(path);
            if (!pixmap.isNull())
            {
                m_artwork = pixmap;
                break;
            }
        }
        return m_artwork;
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        m_staticLayer = QPixmap();
    }

    bool m_initialized = false;
    ChameleonThemePack m_previousPack;
    ChameleonThemePack m_pack;
    RuntimeStatusSnapshot m_runtimeStatus;
    qreal m_mix = 1.0;
    bool m_interactionPerformanceMode = false;
    QPixmap m_staticLayer;
    QPixmap m_artwork;
    QString m_artworkCacheKey;
    QString m_staticLayerPackId;
    QString m_staticLayerPreviousPackId;
    qreal m_staticLayerMix = -1.0;
    QVariantAnimation *m_transition = nullptr;
};

void logLargePixmapWidgetAudit(QWidget *root)
{
    if (root == nullptr)
    {
        return;
    }

    qInfo().noquote() << QStringLiteral("MEDIEVAL_UI_NO_GIANT_SCREENSHOT_LAYER=1");

    const QSize rootSize = root->size();
    const qint64 rootArea = qint64(rootSize.width()) * qint64(rootSize.height());
    if (rootArea <= 0)
    {
        return;
    }

    for (QWidget *widget : root->findChildren<QWidget *>())
    {
        if (widget == nullptr || !widget->isVisible())
        {
            continue;
        }
        const QSize widgetSize = widget->size();
        const qint64 widgetArea = qint64(widgetSize.width()) * qint64(widgetSize.height());
        if (widgetArea < (rootArea * 70 / 100))
        {
            continue;
        }

        auto *label = qobject_cast<QLabel *>(widget);
        const bool largePixmapLabel = label != nullptr && !label->pixmap(Qt::ReturnByValue).isNull();
        qInfo().noquote() << QStringLiteral("MEDIEVAL_UI_LARGE_WIDGET_AUDIT class=%1 objectName=%2 size=%3x%4 area_pct=%5 has_pixmap=%6 result=%7")
                                  .arg(QString::fromLatin1(widget->metaObject()->className()),
                                       widget->objectName().isEmpty() ? QStringLiteral("-") : widget->objectName(),
                                       QString::number(widgetSize.width()),
                                       QString::number(widgetSize.height()),
                                       QString::number((widgetArea * 100) / rootArea),
                                       largePixmapLabel ? QStringLiteral("true") : QStringLiteral("false"),
                                       largePixmapLabel ? QStringLiteral("FAIL") : QStringLiteral("PASS"));
    }
}

class ChameleonPanelFrame final : public QFrame
{
public:
    enum class Role
    {
        Context,
        Hero,
        History,
        Control,
        Identity,
        IconFrame
    };

    explicit ChameleonPanelFrame(const Role role, QWidget *parent = nullptr)
        : QFrame(parent)
        , m_role(role)
        , m_previousPack(fallbackChameleonPack())
        , m_pack(fallbackChameleonPack())
    {
        setFrameShape(QFrame::NoFrame);

        m_transition = new QVariantAnimation(this);
        m_transition->setDuration(240);
        m_transition->setStartValue(0.0);
        m_transition->setEndValue(1.0);
        m_transition->setEasingCurve(QEasingCurve::InOutCubic);
        connect(m_transition, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_mix = value.toReal();
            update();
        });
        connect(m_transition, &QVariantAnimation::finished, this, [this]() {
            m_previousPack = m_pack;
            m_mix = 1.0;
            update();
        });
    }

    void setThemePack(const ChameleonThemePack &pack)
    {
        if (!pack.isValid())
        {
            return;
        }

        if (!m_initialized)
        {
            m_initialized = true;
            m_previousPack = pack;
            m_pack = pack;
            m_mix = 1.0;
            update();
            return;
        }

        if (m_pack.packId == pack.packId)
        {
            m_previousPack = pack;
            m_pack = pack;
            m_mix = 1.0;
            update();
            return;
        }

        m_previousPack = m_pack;
        m_pack = pack;
        m_mix = 0.0;

        if (!isVisible())
        {
            m_previousPack = m_pack;
            m_mix = 1.0;
            update();
            return;
        }

        m_transition->stop();
        m_transition->start();
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF outer = rect().adjusted(1.5, 1.5, -1.5, -1.5);
        if (outer.isEmpty())
        {
            return;
        }

        const QColor primary = mixColors(m_previousPack.accent.primary, m_pack.accent.primary, m_mix);
        const QColor secondary = mixColors(m_previousPack.accent.secondary, m_pack.accent.secondary, m_mix);
        const QColor highlight = mixColors(m_previousPack.accent.highlight, m_pack.accent.highlight, m_mix);
        const QColor rim = mixColors(m_previousPack.accent.rim, m_pack.accent.rim, m_mix);
        const QColor plaqueStart = mixColors(m_previousPack.accent.plaqueStart, m_pack.accent.plaqueStart, m_mix);
        const QColor plaqueEnd = mixColors(m_previousPack.accent.plaqueEnd, m_pack.accent.plaqueEnd, m_mix);
        const qreal defaultPackInfluence = qBound<qreal>(
            0.0,
            (m_previousPack.isDefaultPack ? (1.0 - m_mix) : 0.0) + (m_pack.isDefaultPack ? m_mix : 0.0),
            1.0);

        const qreal radius = m_role == Role::IconFrame ? 18.0 : 22.0;
        QPainterPath panelPath;
        panelPath.addRoundedRect(outer, radius, radius);

        QColor startColor = mixColors(plaqueStart, QColor(18, 24, 37), 0.44);
        QColor midColor = mixColors(plaqueEnd, QColor(12, 16, 26), 0.42);
        QColor endColor = mixColors(plaqueEnd, QColor(9, 12, 20), 0.56);
        QColor borderColor = mixColors(rim, QColor(255, 255, 255), 0.12);
        QColor accentColor = mixColors(highlight, primary, 0.34);
        qreal accentWidth = outer.width() * 0.22;
        qreal topHighlightOpacity = 0.05;

        switch (m_role)
        {
        case Role::Context:
            startColor = mixColors(plaqueStart, QColor(20, 26, 38), 0.38);
            midColor = mixColors(plaqueEnd, QColor(14, 18, 28), 0.40);
            endColor = mixColors(plaqueEnd, QColor(10, 13, 22), 0.54);
            borderColor = mixColors(rim, QColor(255, 255, 255), 0.10);
            accentWidth = outer.width() * 0.16;
            topHighlightOpacity = 0.035;
            break;
        case Role::Hero:
            startColor = mixColors(plaqueStart, QColor(22, 18, 42), 0.46);
            midColor = mixColors(plaqueEnd, QColor(11, 18, 32), 0.42);
            endColor = mixColors(plaqueEnd, QColor(5, 8, 17), 0.60);
            borderColor = mixColors(highlight, QColor(255, 255, 255), 0.18);
            accentColor = mixColors(highlight, primary, 0.46);
            accentWidth = outer.width() * 0.34;
            topHighlightOpacity = 0.082;
            break;
        case Role::History:
            startColor = mixColors(plaqueStart, QColor(18, 23, 35), 0.36);
            midColor = mixColors(plaqueEnd, QColor(13, 17, 27), 0.42);
            endColor = mixColors(plaqueEnd, QColor(9, 12, 20), 0.58);
            borderColor = mixColors(rim, QColor(255, 255, 255), 0.10);
            accentWidth = outer.width() * 0.16;
            topHighlightOpacity = 0.04;
            break;
        case Role::Control:
            startColor = mixColors(plaqueStart, QColor(20, 22, 38), 0.34);
            midColor = mixColors(plaqueEnd, QColor(12, 17, 30), 0.38);
            endColor = mixColors(plaqueEnd, QColor(7, 10, 19), 0.56);
            borderColor = mixColors(rim, QColor(255, 255, 255), 0.13);
            accentWidth = outer.width() * 0.22;
            topHighlightOpacity = 0.052;
            break;
        case Role::Identity:
            startColor = mixColors(plaqueStart, QColor(22, 17, 42), 0.26);
            midColor = mixColors(plaqueEnd, QColor(12, 15, 30), 0.36);
            endColor = mixColors(plaqueEnd, QColor(6, 8, 18), 0.52);
            borderColor = mixColors(highlight, QColor(255, 255, 255), 0.14);
            accentColor = mixColors(highlight, secondary, 0.38);
            accentWidth = outer.width() * 0.30;
            topHighlightOpacity = 0.068;
            break;
        case Role::IconFrame:
            startColor = mixColors(plaqueStart, QColor(24, 32, 46), 0.48);
            midColor = mixColors(plaqueEnd, QColor(15, 19, 29), 0.44);
            endColor = mixColors(plaqueEnd, QColor(10, 13, 22), 0.54);
            borderColor = mixColors(highlight, QColor(255, 255, 255), 0.16);
            accentColor = mixColors(highlight, primary, 0.42);
            accentWidth = outer.width() * 0.46;
            topHighlightOpacity = 0.06;
            break;
        }

        if (defaultPackInfluence > 0.0)
        {
            startColor = mixColors(startColor, QColor(QStringLiteral("#0a1220")), 0.40 * defaultPackInfluence);
            midColor = mixColors(midColor, QColor(QStringLiteral("#081019")), 0.46 * defaultPackInfluence);
            endColor = mixColors(endColor, QColor(QStringLiteral("#05070a")), 0.54 * defaultPackInfluence);
            borderColor = mixColors(borderColor, QColor(QStringLiteral("#7cf2ff")), 0.24 * defaultPackInfluence);
            accentColor = mixColors(accentColor, QColor(QStringLiteral("#4be7ff")), 0.36 * defaultPackInfluence);
            topHighlightOpacity += 0.018 * defaultPackInfluence;
        }

        const QRectF shadowRect = outer.translated(0.0, 2.0);
        QPainterPath shadowPath;
        shadowPath.addRoundedRect(shadowRect, radius, radius);
        painter.fillPath(shadowPath, QColor(2, 4, 9, m_role == Role::Hero ? 72 : (m_role == Role::Identity ? 66 : 44)));

        QLinearGradient panelFill(outer.topLeft(), outer.bottomLeft());
        panelFill.setColorAt(0.0, withOpacity(startColor, 0.97));
        panelFill.setColorAt(0.48, withOpacity(midColor, 0.98));
        panelFill.setColorAt(1.0, withOpacity(endColor, 0.99));
        painter.fillPath(panelPath, panelFill);

        painter.save();
        painter.setClipPath(panelPath);

        QLinearGradient topSheen(outer.left(), outer.top(), outer.left(), outer.top() + (outer.height() * 0.34));
        topSheen.setColorAt(0.0, withOpacity(highlight, topHighlightOpacity));
        topSheen.setColorAt(0.30, withOpacity(secondary, topHighlightOpacity * 0.45));
        topSheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(outer, topSheen);

        const qreal accentBandHeight = m_role == Role::Context ? 2.5 : (m_role == Role::Hero ? 4.0 : 3.0);
        const QRectF accentBand(outer.left() + 18.0, outer.top() + 14.0, qMax(84.0, accentWidth), accentBandHeight);
        QLinearGradient accentFill(accentBand.topLeft(), accentBand.topRight());
        accentFill.setColorAt(0.0, withOpacity(accentColor, 0.90));
        accentFill.setColorAt(0.55, withOpacity(primary, 0.58));
        accentFill.setColorAt(1.0, withOpacity(secondary, 0.38));
        painter.setPen(Qt::NoPen);
        painter.setBrush(accentFill);
        painter.drawRoundedRect(accentBand, accentBandHeight * 0.5, accentBandHeight * 0.5);

        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Screen);
        if (m_role == Role::Identity)
        {
            QRadialGradient shrineGlow(outer.center().x(),
                                       outer.top() + (outer.height() * 0.40),
                                       qMax(outer.width() * 0.76, outer.height() * 0.42));
            shrineGlow.setColorAt(0.0, withOpacity(mixColors(secondary, primary, 0.18), 0.105));
            shrineGlow.setColorAt(0.46, withOpacity(primary, 0.032));
            shrineGlow.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(outer, shrineGlow);

            QLinearGradient railLight(outer.left(), outer.top(), outer.right(), outer.top());
            railLight.setColorAt(0.0, withOpacity(primary, 0.105));
            railLight.setColorAt(0.18, withOpacity(secondary, 0.038));
            railLight.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(outer, railLight);
        }
        else if (m_role == Role::Hero)
        {
            QRadialGradient stageLight(outer.center().x(),
                                       outer.center().y(),
                                       qMax(outer.width() * 0.50, outer.height() * 0.84));
            stageLight.setColorAt(0.0, withOpacity(highlight, 0.080));
            stageLight.setColorAt(0.22, withOpacity(primary, 0.044));
            stageLight.setColorAt(0.58, withOpacity(secondary, 0.020));
            stageLight.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(outer, stageLight);

            QLinearGradient stageHorizon(outer.left(), outer.center().y(), outer.right(), outer.center().y());
            stageHorizon.setColorAt(0.0, QColor(255, 255, 255, 0));
            stageHorizon.setColorAt(0.50, withOpacity(mixColors(primary, highlight, 0.30), 0.060));
            stageHorizon.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(QRectF(outer.left(), outer.center().y() - 42.0, outer.width(), 84.0), stageHorizon);
        }
        else if (m_role == Role::Control)
        {
            QLinearGradient commandGlow(outer.left(), outer.top(), outer.right(), outer.bottom());
            commandGlow.setColorAt(0.0, withOpacity(secondary, 0.034));
            commandGlow.setColorAt(0.56, withOpacity(primary, 0.022));
            commandGlow.setColorAt(1.0, QColor(255, 255, 255, 0));
            painter.fillRect(outer, commandGlow);
        }
        painter.restore();

        if (m_role == Role::Identity || m_role == Role::Hero)
        {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(withOpacity(mixColors(highlight, primary, 0.24), m_role == Role::Hero ? 0.115 : 0.095), 1.0));
            painter.drawArc(QRectF(outer.left() + 18.0,
                                   outer.top() + 24.0,
                                   outer.width() * (m_role == Role::Hero ? 0.42 : 0.72),
                                   outer.height() * (m_role == Role::Hero ? 0.42 : 0.64)),
                            m_role == Role::Hero ? 202 * 16 : 214 * 16,
                            m_role == Role::Hero ? 72 * 16 : 94 * 16);
            painter.setPen(QPen(withOpacity(mixColors(secondary, highlight, 0.22), m_role == Role::Hero ? 0.080 : 0.070), 1.0));
            painter.drawLine(QPointF(outer.right() - qMin(outer.width() * 0.22, 160.0), outer.bottom() - 18.0),
                             QPointF(outer.right() - 22.0, outer.bottom() - 18.0));
        }

        if (defaultPackInfluence > 0.0)
        {
            painter.save();
            painter.setCompositionMode(QPainter::CompositionMode_Screen);
            QRadialGradient dormantRim(outer.right() - (outer.width() * 0.12),
                                       outer.top() + (outer.height() * 0.10),
                                       outer.width() * 0.32);
            dormantRim.setColorAt(0.0, withOpacity(QColor(QStringLiteral("#7cf2ff")), 0.08 * defaultPackInfluence));
            dormantRim.setColorAt(0.52, withOpacity(QColor(QStringLiteral("#00d8ff")), 0.026 * defaultPackInfluence));
            dormantRim.setColorAt(1.0, QColor(0, 216, 255, 0));
            painter.fillRect(outer, dormantRim);
            painter.restore();
        }

        painter.restore();

        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(withOpacity(borderColor, m_role == Role::Hero ? 0.78 : 0.64), 1.0));
        painter.drawPath(panelPath);

        if (m_role == Role::Hero)
        {
            const QRectF innerRect = outer.adjusted(2.2, 2.2, -2.2, -2.2);
            QPainterPath innerPath;
            innerPath.addRoundedRect(innerRect, radius - 2.0, radius - 2.0);
            painter.setPen(QPen(withOpacity(highlight, 0.08), 1.0));
            painter.drawPath(innerPath);
        }
    }

private:
    Role m_role;
    bool m_initialized = false;
    ChameleonThemePack m_previousPack;
    ChameleonThemePack m_pack;
    qreal m_mix = 1.0;
    QVariantAnimation *m_transition = nullptr;
};

class LiveGameBrandWidget final : public QWidget
{
public:
    explicit LiveGameBrandWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumSize(270, 82);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF iconRect(2.0, 10.0, 58.0, 58.0);
        QRadialGradient halo(iconRect.center(), 42.0);
        halo.setColorAt(0.0, QColor(0, 231, 240, 92));
        halo.setColorAt(0.55, QColor(185, 76, 255, 48));
        halo.setColorAt(1.0, QColor(0, 0, 0, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(halo);
        painter.drawEllipse(iconRect.adjusted(-9.0, -9.0, 9.0, 9.0));

        QConicalGradient swirl(iconRect.center(), -32.0);
        swirl.setColorAt(0.00, QColor(QStringLiteral("#00e7f0")));
        swirl.setColorAt(0.34, QColor(QStringLiteral("#4a7dff")));
        swirl.setColorAt(0.68, QColor(QStringLiteral("#b94cff")));
        swirl.setColorAt(1.00, QColor(QStringLiteral("#00e7f0")));
        painter.setPen(QPen(QBrush(swirl), 7.0, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 3; ++i)
        {
            const QRectF arcRect = iconRect.adjusted(5.0 + i * 4.0, 5.0 + i * 4.0, -5.0 - i * 4.0, -5.0 - i * 4.0);
            painter.drawArc(arcRect, (30 + i * 114) * 16, 108 * 16);
        }
        painter.setPen(QPen(QColor(244, 247, 255, 210), 1.2));
        painter.drawEllipse(iconRect.adjusted(7.0, 7.0, -7.0, -7.0));

        QFont wordFont = font();
        wordFont.setPointSizeF(25.0);
        wordFont.setWeight(QFont::Black);
        painter.setFont(wordFont);
        painter.setPen(QColor(QStringLiteral("#f4f7ff")));
        painter.drawText(QRectF(78.0, 11.0, 88.0, 38.0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("LIVE"));
        painter.setPen(QColor(QStringLiteral("#8b4dff")));
        painter.drawText(QRectF(156.0, 11.0, 132.0, 38.0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("GAME"));

        QFont subFont = font();
        subFont.setPointSizeF(11.0);
        subFont.setWeight(QFont::DemiBold);
        painter.setFont(subFont);
        painter.setPen(QColor(QStringLiteral("#f4f7ff")));
        painter.drawText(QRectF(80.0, 50.0, width() - 86.0, 24.0),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("Real-time Game Translation"));
    }
};

class NeonWaveformWidget final : public QWidget
{
public:
    explicit NeonWaveformWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumSize(180, 34);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF area = rect().adjusted(8.0, 6.0, -8.0, -6.0);
        const qreal centerY = area.center().y();
        QLinearGradient gradient(area.left(), centerY, area.right(), centerY);
        gradient.setColorAt(0.0, QColor(0, 231, 240, 18));
        gradient.setColorAt(0.32, QColor(74, 125, 255, 160));
        gradient.setColorAt(0.62, QColor(185, 76, 255, 190));
        gradient.setColorAt(1.0, QColor(0, 231, 240, 20));
        painter.setPen(QPen(QBrush(gradient), 2.0, Qt::SolidLine, Qt::RoundCap));
        const int bars = 42;
        for (int i = 0; i < bars; ++i)
        {
            const qreal x = area.left() + (area.width() * i / qMax(1, bars - 1));
            const qreal phase = qSin(i * 0.70) * 0.5 + qSin(i * 1.73) * 0.5;
            const qreal h = 3.0 + qAbs(phase) * (area.height() * 0.72);
            painter.drawLine(QPointF(x, centerY - h * 0.5), QPointF(x, centerY + h * 0.5));
        }
    }
};

} // namespace

class LiveGameAudioMeterWidget final : public QWidget
{
public:
    explicit LiveGameAudioMeterWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("audioActivityMeter"));
        setMinimumSize(154, 52);
        setMaximumHeight(58);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        m_timer = new QTimer(this);
        m_timer->setInterval(33);
        connect(m_timer, &QTimer::timeout, this, [this]() {
            const qreal floor = m_active ? 0.12 + (qSin(m_phase) * 0.035) : 0.0;
            const qreal desired = qMax(floor, m_targetLevel);
            m_level += (desired - m_level) * 0.20;
            m_peak += (m_targetPeak - m_peak) * 0.16;
            m_phase += 0.22;
            if (!m_active && m_targetLevel <= 0.001 && m_level < 0.004 && m_peak < 0.004)
            {
                m_level = 0.0;
                m_peak = 0.0;
                m_timer->stop();
            }
            update();
        });
    }

    void setActivity(const AudioActivitySnapshot &activity, const bool active)
    {
        m_active = active || activity.captureActive || activity.aboveThreshold;
        m_targetLevel = qBound<qreal>(0.0, qMax(activity.level, activity.peak * 0.68), 1.0);
        m_targetPeak = qBound<qreal>(0.0, activity.peak, 1.0);
        if (m_active && m_targetLevel < 0.02)
        {
            m_targetLevel = 0.10;
        }
        if (!m_active)
        {
            m_targetLevel = 0.0;
            m_targetPeak = 0.0;
        }
        if (!m_timer->isActive())
        {
            m_timer->start();
        }
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event)

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF bounds = rect().adjusted(1.0, 1.0, -1.0, -1.0);

        if (property("nativeWarmActivity").toBool())
        {
            QPainterPath outline;
            outline.addRect(bounds);
            QLinearGradient well(bounds.topLeft(), bounds.bottomLeft());
            well.setColorAt(0.0, QColor(QStringLiteral("#111927")));
            well.setColorAt(1.0, QColor(QStringLiteral("#070B13")));
            painter.fillPath(outline, well);
            painter.setPen(QPen(QColor(38, 52, 74, 150), 1.0));
            painter.drawPath(outline);

            const QRectF meter = bounds.adjusted(14.0, 8.0, -14.0, -8.0);
            const int bars = 14;
            const qreal gap = 5.0;
            const qreal barWidth = (meter.width() - (gap * (bars - 1))) / bars;
            const qreal centerY = meter.center().y();
            for (int i = 0; i < bars; ++i)
            {
                const qreal x = meter.left() + i * (barWidth + gap);
                const qreal wave = 0.58 + (0.42 * qAbs(qSin(m_phase + (i * 0.58))));
                const qreal normalized = m_active ? qBound<qreal>(0.18, (m_level * wave) + (m_peak * 0.18), 1.0) : 0.18;
                const qreal height = qBound<qreal>(4.0, meter.height() * normalized, meter.height());
                const QRectF bar(x, centerY - height / 2.0, barWidth, height);
                painter.setPen(Qt::NoPen);
                painter.setBrush(m_active ? QColor(QStringLiteral("#D5AE62")) : QColor(QStringLiteral("#6F7A8C")));
                painter.drawRect(bar);
            }
            return;
        }

        QPainterPath outline;
        outline.addRoundedRect(bounds, 18.0, 18.0);
        QLinearGradient fill(bounds.topLeft(), bounds.bottomRight());
        fill.setColorAt(0.0, QColor(14, 24, 38, 230));
        fill.setColorAt(1.0, QColor(10, 15, 24, 224));
        painter.fillPath(outline, fill);
        painter.setPen(QPen(QColor(168, 132, 69, m_active ? 128 : 70), 1.0));
        painter.drawPath(outline);

        const QRectF meter = bounds.adjusted(15.0, 10.0, -15.0, -10.0);
        const int bars = 13;
        const qreal gap = 5.0;
        const qreal barWidth = (meter.width() - (gap * (bars - 1))) / bars;
        const qreal centerY = meter.center().y();
        for (int i = 0; i < bars; ++i)
        {
            const qreal x = meter.left() + i * (barWidth + gap);
            const qreal wave = 0.58 + (0.42 * qAbs(qSin(m_phase + (i * 0.62))));
            const qreal weight = 0.32 + (0.68 * (1.0 - qAbs((i - ((bars - 1) / 2.0)) / ((bars - 1) / 2.0))));
            const qreal normalized = qBound<qreal>(0.06, (m_level * wave * weight) + (m_peak * 0.14), 1.0);
            const qreal height = qBound<qreal>(5.0, meter.height() * normalized, meter.height());
            QRectF bar(x, centerY - height / 2.0, barWidth, height);
            QLinearGradient barFill(bar.topLeft(), bar.bottomLeft());
            barFill.setColorAt(0.0, m_active ? QColor(213, 174, 98) : QColor(90, 105, 138));
            barFill.setColorAt(1.0, m_active ? QColor(142, 38, 52) : QColor(58, 68, 96));
            painter.setPen(Qt::NoPen);
            painter.setBrush(barFill);
            painter.drawRoundedRect(bar, barWidth / 2.0, barWidth / 2.0);
        }
    }

private:
    QTimer *m_timer = nullptr;
    qreal m_level = 0.0;
    qreal m_peak = 0.0;
    qreal m_targetLevel = 0.0;
    qreal m_targetPeak = 0.0;
    qreal m_phase = 0.0;
    bool m_active = false;
};

namespace
{

class ListeningPillWidget final : public QFrame
{
public:
    explicit ListeningPillWidget(QLabel **labelOut, QWidget *parent = nullptr)
        : QFrame(parent)
    {
        setObjectName(QStringLiteral("listeningPill"));
        setMinimumSize(330, 42);
        setMaximumHeight(46);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(22, 7, 22, 7);
        layout->setSpacing(10);
        auto *waveIcon = new NeonWaveformWidget(this);
        waveIcon->setFixedSize(56, 24);
        layout->addWidget(waveIcon, 0, Qt::AlignVCenter);
        auto *label = new QLabel(QStringLiteral("Awaiting signal from game audio"), this);
        label->setObjectName(QStringLiteral("listeningPillText"));
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        layout->addWidget(label, 1);
        if (labelOut != nullptr)
        {
            *labelOut = label;
        }
    }
};

QFrame *makeCard(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

using SurfaceRole = livegame::ui::LiveGameSurface::Role;
using ButtonRole = livegame::ui::LiveGameButton::Role;

QString officialAssetPath(const QString &relativePath)
{
    return QStringLiteral(":/ui/official/%1").arg(relativePath);
}

QIcon officialIcon(const QString &relativePath)
{
    return QIcon(officialAssetPath(relativePath));
}

QLabel *makeAssetLabel(const QString &objectName,
                       const QString &relativePath,
                       const QSize &size,
                       QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(objectName);
    label->setFixedSize(size);
    label->setAlignment(Qt::AlignCenter);
    const QPixmap pixmap = officialIcon(relativePath).pixmap(size);
    label->setPixmap(pixmap);
    label->setScaledContents(false);
    return label;
}

void applyOfficialIcon(QPushButton *button, const QString &relativePath, const QSize &size = QSize(18, 18))
{
    if (button == nullptr)
    {
        return;
    }
    button->setIcon(officialIcon(relativePath));
    button->setIconSize(size);
}

QFrame *makeLiveGamePanel(const QString &objectName, const SurfaceRole role)
{
    auto *frame = new livegame::ui::LiveGameSurface(role);
    frame->setObjectName(objectName);
    return frame;
}

QPushButton *makeLiveGameButton(const QString &objectName,
                                const QString &text,
                                const ButtonRole role,
                                QWidget *parent)
{
    auto *button = new livegame::ui::LiveGameButton(text, role, parent);
    button->setObjectName(objectName);
    button->setCursor(Qt::PointingHandCursor);
    return button;
}

ChameleonPanelFrame *makeThemedPanel(const QString &objectName, const ChameleonPanelFrame::Role role)
{
    auto *frame = new ChameleonPanelFrame(role);
    frame->setObjectName(objectName);
    return frame;
}

QLabel *makeEyebrow(const QString &text)
{
    auto *label = new QLabel(text);
    label->setObjectName(QStringLiteral("sectionEyebrow"));
    return label;
}

QLabel *makePill(const QString &text = QString())
{
    auto *label = new QLabel(text);
    label->setProperty("pillRole", QStringLiteral("pill"));
    label->setProperty("pillTone", QStringLiteral("neutral"));
    label->setAlignment(Qt::AlignCenter);
    return label;
}

void repolish(QWidget *widget)
{
    if (widget == nullptr)
    {
        return;
    }

    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

void setStyleSheetIfChanged(QWidget *widget, const QString &styleSheet)
{
    if (widget == nullptr || widget->styleSheet() == styleSheet)
    {
        return;
    }

    widget->setStyleSheet(styleSheet);
}

QString safeUiLabelText(const QString &text, const qsizetype maximumLength = 6000)
{
    QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.size() <= maximumLength)
    {
        return normalized;
    }

    return normalized.left(qMax<qsizetype>(0, maximumLength)) + QStringLiteral("\n...");
}

const QRegularExpression kQuestFieldWhitespacePattern(QStringLiteral("[\\t\\f\\v ]+"));
const QRegularExpression kQuestFieldLatinPattern(QStringLiteral("[A-Za-z]"));
const QRegularExpression kQuestFieldArabicPattern(QStringLiteral("[\\p{Script=Arabic}]"));
constexpr qint64 kQuestAssistNoResultCooldownMs = 10'000;

struct QuestHelpDisplayContent
{
    QString title;
    QString description;
    QString objective;
    QString explanation;
    QString youtubeSearchQuery;

    bool hasRenderableBody() const
    {
        return !objective.isEmpty() || !description.isEmpty() || !explanation.isEmpty();
    }
};

QString normalizeQuestMultilineField(QString text, const qsizetype maximumLength = 6000)
{
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    QStringList cleanedLines;
    const QStringList rawLines = text.split(QLatin1Char('\n'));
    cleanedLines.reserve(rawLines.size());
    for (QString line : rawLines)
    {
        line.replace(kQuestFieldWhitespacePattern, QStringLiteral(" "));
        line = line.trimmed();
        if (!line.isEmpty())
        {
            cleanedLines.append(line);
        }
    }

    QString normalized = cleanedLines.join(QLatin1Char('\n'));
    if (normalized.size() <= maximumLength)
    {
        return normalized;
    }

    return normalized.left(qMax<qsizetype>(0, maximumLength)) + QStringLiteral("\n...");
}

QString normalizeQuestTitleField(const QString &text, const qsizetype maximumLength = 240)
{
    QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.size() <= maximumLength)
    {
        return normalized;
    }

    return normalized.left(qMax<qsizetype>(0, maximumLength)) + QStringLiteral("...");
}

bool questFieldHasMixedScripts(const QString &text)
{
    const QString normalized = normalizeQuestMultilineField(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    return kQuestFieldLatinPattern.match(normalized).hasMatch()
        && kQuestFieldArabicPattern.match(normalized).hasMatch();
}

int questResultModeRank(const QuestHelpResultMode mode)
{
    switch (mode)
    {
    case QuestHelpResultMode::FullStructuredSuccess:
        return 4;
    case QuestHelpResultMode::PartialStructuredSuccess:
        return 3;
    case QuestHelpResultMode::GroundedFallbackSuccess:
        return 2;
    case QuestHelpResultMode::HardFailure:
        return 1;
    case QuestHelpResultMode::None:
        break;
    }

    return 0;
}

int questResultQualityTierRank(const QuestHelpQualityTier tier)
{
    switch (tier)
    {
    case QuestHelpQualityTier::TierA:
        return 3;
    case QuestHelpQualityTier::TierB:
        return 2;
    case QuestHelpQualityTier::TierC:
        return 1;
    case QuestHelpQualityTier::None:
        break;
    }

    return 0;
}

QString questResultIdentityTitle(const QuestHelpResult &result)
{
    const QString questTitle = Utility::normalizeDisplayText(result.questTitle);
    if (!questTitle.isEmpty())
    {
        return questTitle;
    }

    return Utility::normalizeDisplayText(result.selectedQuestTitle);
}

QString questResultIdentityObjective(const QuestHelpResult &result)
{
    const QString objective = Utility::normalizeDisplayText(result.objectiveText);
    if (!objective.isEmpty())
    {
        return objective;
    }

    return Utility::normalizeDisplayText(result.selectedObjective);
}

QString questResultIdentityLocation(const QuestHelpResult &result)
{
    const QString location = Utility::normalizeDisplayText(result.locationText);
    if (!location.isEmpty())
    {
        return location;
    }

    return Utility::normalizeDisplayText(result.selectedLocation);
}

QString questResultIdentityDescription(const QuestHelpResult &result)
{
    const QString description = Utility::normalizeDisplayText(result.descriptionText);
    if (!description.isEmpty())
    {
        return description;
    }

    return Utility::normalizeDisplayText(result.selectedDescription);
}

bool questResultsSameStage(const QuestHelpResult &left, const QuestHelpResult &right)
{
    const QString leftSignature = left.questSignature.trimmed();
    const QString rightSignature = right.questSignature.trimmed();
    if (!leftSignature.isEmpty() && leftSignature == rightSignature)
    {
        return true;
    }

    return questStageIdentityMatchesOrSimilar(buildQuestStageIdentity(left.gameId,
                                                                      questResultIdentityTitle(left),
                                                                      questResultIdentityObjective(left),
                                                                      questResultIdentityLocation(left),
                                                                      questResultIdentityDescription(left)),
                                              buildQuestStageIdentity(right.gameId,
                                                                      questResultIdentityTitle(right),
                                                                      questResultIdentityObjective(right),
                                                                      questResultIdentityLocation(right),
                                                                      questResultIdentityDescription(right)));
}

bool questResultsSameFamily(const QuestHelpResult &left, const QuestHelpResult &right)
{
    const QString leftStableSignature = left.questStableSignature.trimmed();
    const QString rightStableSignature = right.questStableSignature.trimmed();
    if (!leftStableSignature.isEmpty() && leftStableSignature == rightStableSignature)
    {
        return true;
    }

    return questStableMatchesOrSimilar(left.gameId,
                                       questResultIdentityTitle(left),
                                       questResultIdentityObjective(left),
                                       questResultIdentityLocation(left),
                                       questResultIdentityDescription(left),
                                       right.gameId,
                                       questResultIdentityTitle(right),
                                       questResultIdentityObjective(right),
                                       questResultIdentityLocation(right),
                                       questResultIdentityDescription(right));
}

QuestHelpDisplayContent buildQuestHelpDisplayContent(const QuestHelpResult &result)
{
    QuestHelpDisplayContent content;

    const QString translatedTitle = normalizeQuestTitleField(result.questTitleArabic);
    const QString originalTitle = normalizeQuestTitleField(result.questTitle);
    const QString selectedTitle = normalizeQuestTitleField(result.selectedQuestTitle);
    content.title = !translatedTitle.isEmpty() ? translatedTitle
                    : !originalTitle.isEmpty() ? originalTitle
                                               : selectedTitle;

    content.objective = normalizeQuestMultilineField(result.currentObjectiveArabic);
    if (content.objective.isEmpty())
    {
        content.objective = normalizeQuestMultilineField(result.objectiveText);
    }
    if (content.objective.isEmpty())
    {
        content.objective = normalizeQuestMultilineField(result.selectedObjective);
    }

    content.description = normalizeQuestMultilineField(result.descriptionArabic);
    if (content.description.isEmpty())
    {
        content.description = normalizeQuestMultilineField(result.descriptionText);
    }
    if (content.description.isEmpty())
    {
        content.description = normalizeQuestMultilineField(result.selectedDescription);
    }

    content.explanation = normalizeQuestMultilineField(result.shortExplanationArabic);
    if (content.explanation.isEmpty())
    {
        content.explanation = normalizeQuestMultilineField(result.briefContextArabic);
    }

    if (questSemanticFieldsLookEquivalent(content.description, content.objective))
    {
        content.description.clear();
    }
    if (questSemanticFieldsLookEquivalent(content.explanation, content.objective)
        || questSemanticFieldsLookEquivalent(content.explanation, content.description)
        || questSemanticFieldsLookEquivalent(content.explanation, content.title))
    {
        content.explanation.clear();
    }
    if (questFieldHasMixedScripts(content.explanation)
        && (!content.objective.isEmpty() || !content.description.isEmpty()))
    {
        content.explanation.clear();
    }

    QuestSearchQueryInput queryInput;
    queryInput.gameId = result.gameId;
    queryInput.gameTitle = result.gameTitle;
    queryInput.questTitle = originalTitle;
    queryInput.fallbackQuestTitle = selectedTitle;
    queryInput.ocrObjectiveTitle = translatedTitle;
    queryInput.searchPhraseEnglish = originalTitle;
    content.youtubeSearchQuery = QuestSearchQueryBuilder::buildYouTubeSearchQuery(queryInput);

    return content;
}

int questStructuredFieldCount(const QuestHelpDisplayContent &content)
{
    int count = 0;
    if (!content.title.isEmpty())
    {
        ++count;
    }
    if (!content.objective.isEmpty())
    {
        ++count;
    }
    if (!content.description.isEmpty())
    {
        ++count;
    }
    if (!content.explanation.isEmpty())
    {
        ++count;
    }
    return count;
}

int questResultStrengthScore(const QuestHelpResult &result)
{
    if (!result.success)
    {
        return -1000;
    }

    const QuestHelpDisplayContent content = buildQuestHelpDisplayContent(result);
    int score = questResultModeRank(result.resultMode) * 100;
    score += questResultQualityTierRank(result.qualityTier) * 25;
    score += content.title.isEmpty() ? 0 : 20;
    score += content.objective.isEmpty() ? 0 : 28;
    score += content.description.isEmpty() ? 0 : 30;
    score += content.explanation.isEmpty() ? 0 : 18;
    score += content.youtubeSearchQuery.isEmpty() ? 0 : 6;

    if (result.usedGroundedFallback)
    {
        score -= 8;
    }
    if (questFieldHasMixedScripts(content.title))
    {
        score -= 8;
    }
    if (questFieldHasMixedScripts(content.objective))
    {
        score -= 16;
    }
    if (questFieldHasMixedScripts(content.description))
    {
        score -= 18;
    }
    if (questFieldHasMixedScripts(content.explanation))
    {
        score -= 16;
    }
    if (questSemanticFieldsLookEquivalent(content.objective, content.description))
    {
        score -= 28;
    }
    if (questSemanticFieldsLookEquivalent(content.description, content.explanation))
    {
        score -= 24;
    }
    if (questSemanticFieldsLookEquivalent(content.objective, content.explanation))
    {
        score -= 18;
    }

    return score;
}

bool questResultDropsStructuredFields(const QuestHelpResult &current, const QuestHelpResult &incoming)
{
    const QuestHelpDisplayContent currentContent = buildQuestHelpDisplayContent(current);
    const QuestHelpDisplayContent incomingContent = buildQuestHelpDisplayContent(incoming);
    return questStructuredFieldCount(incomingContent) < questStructuredFieldCount(currentContent)
        || (!currentContent.title.isEmpty() && incomingContent.title.isEmpty())
        || (!currentContent.objective.isEmpty() && incomingContent.objective.isEmpty())
        || (!currentContent.description.isEmpty() && incomingContent.description.isEmpty());
}

bool shouldAcceptQuestResultReplacement(const QuestHelpResult &current,
                                        const QuestHelpResult &incoming,
                                        QString *reason = nullptr)
{
    if (!current.success)
    {
        return true;
    }

    const bool sameStage = questResultsSameStage(current, incoming);
    const bool sameFamily = sameStage || questResultsSameFamily(current, incoming);
    if (!sameFamily)
    {
        return true;
    }

    if (!incoming.success)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("failed_refresh_kept_previous");
        }
        return false;
    }

    const int currentScore = questResultStrengthScore(current);
    const int incomingScore = questResultStrengthScore(incoming);
    if (incomingScore > currentScore)
    {
        return true;
    }
    if (incomingScore < currentScore)
    {
        if (reason != nullptr)
        {
            *reason = sameStage ? QStringLiteral("lower_quality_same_stage")
                                : QStringLiteral("lower_quality_same_family");
        }
        return false;
    }

    if (questResultDropsStructuredFields(current, incoming))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("equal_quality_missing_structured_fields");
        }
        return false;
    }

    return true;
}

bool setLabelTextIfChanged(QLabel *label, const QString &text)
{
    const QString safeText = safeUiLabelText(text);
    if (label == nullptr || label->text() == safeText)
    {
        return false;
    }

    label->setText(safeText);
    return true;
}

bool setButtonTextIfChanged(QPushButton *button, const QString &text)
{
    if (button == nullptr || button->text() == text)
    {
        return false;
    }

    button->setText(text);
    return true;
}

bool setVisibilityIfChanged(QWidget *widget, const bool visible)
{
    if (widget == nullptr || (!widget->isHidden()) == visible)
    {
        return false;
    }

    widget->setVisible(visible);
    return true;
}

bool setEnabledIfChanged(QWidget *widget, const bool enabled)
{
    if (widget == nullptr || widget->isEnabled() == enabled)
    {
        return false;
    }

    widget->setEnabled(enabled);
    return true;
}

bool setLayoutDirectionIfChanged(QWidget *widget, const Qt::LayoutDirection direction)
{
    if (widget == nullptr || widget->layoutDirection() == direction)
    {
        return false;
    }

    widget->setLayoutDirection(direction);
    return true;
}

bool setAlignmentIfChanged(QLabel *label, const Qt::Alignment alignment)
{
    if (label == nullptr || label->alignment() == alignment)
    {
        return false;
    }

    label->setAlignment(alignment);
    return true;
}

bool setBoolPropertyIfChanged(QObject *object, const char *name, const bool value)
{
    if (object == nullptr)
    {
        return false;
    }

    const QVariant current = object->property(name);
    if (current.isValid() && current.toBool() == value)
    {
        return false;
    }

    object->setProperty(name, value);
    return true;
}

bool setStringPropertyIfChanged(QObject *object, const char *name, const QString &value)
{
    if (object == nullptr)
    {
        return false;
    }

    const QVariant current = object->property(name);
    if (current.isValid() && current.toString() == value)
    {
        return false;
    }

    object->setProperty(name, value);
    return true;
}

QString contentIconCacheKey(const RuntimeStatusSnapshot &snapshot, const int size)
{
    return QStringLiteral("%1|%2|%3|%4|%5")
        .arg(snapshot.activeGameId.trimmed(),
             snapshot.activeContentTitle.trimmed(),
             snapshot.activeContentAppName.trimmed(),
             snapshot.foregroundExecutablePath.trimmed(),
             QString::number(size));
}

QString rgbaCss(QColor color, const qreal alphaScale = 1.0)
{
    color.setAlphaF(qBound(0.0, color.alphaF() * alphaScale, 1.0));
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(QString::number(color.alphaF(), 'f', 3));
}

QString rgbCss(const QColor &color)
{
    return color.name(QColor::HexRgb);
}

void clearLayout(QLayout *layout)
{
    if (layout == nullptr)
    {
        return;
    }

    while (QLayoutItem *item = layout->takeAt(0))
    {
        if (QLayout *childLayout = item->layout())
        {
            clearLayout(childLayout);
            delete childLayout;
        }
        if (QWidget *widget = item->widget())
        {
            delete widget;
        }
        delete item;
    }
}

bool gameIdentityMatches(const QString &leftGameId,
                         const QString &leftGameTitle,
                         const QString &rightGameId,
                         const QString &rightGameTitle)
{
    const QString normalizedLeftId = Utility::normalizeComparableText(leftGameId);
    const QString normalizedRightId = Utility::normalizeComparableText(rightGameId);
    if (!normalizedLeftId.isEmpty() && !normalizedRightId.isEmpty())
    {
        return normalizedLeftId == normalizedRightId;
    }

    return Utility::normalizeComparableText(leftGameTitle)
        == Utility::normalizeComparableText(rightGameTitle);
}

QString embeddedQuestCacheKey(const QString &gameId,
                              const QString &questSignature,
                              const QString &questStableSignature)
{
    const QString normalizedGameId = Utility::normalizeComparableText(gameId);
    if (!questSignature.trimmed().isEmpty())
    {
        return QStringLiteral("quest:%1:%2").arg(normalizedGameId, questSignature.trimmed());
    }
    if (!questStableSignature.trimmed().isEmpty())
    {
        return QStringLiteral("stable:%1:%2").arg(normalizedGameId, questStableSignature.trimmed());
    }

    return normalizedGameId.isEmpty() ? QString() : QStringLiteral("game:%1").arg(normalizedGameId);
}

QString questAssistMissionHash(const QString &normalizedMissionText)
{
    const QString normalized = Utility::normalizeComparableText(normalizedMissionText);
    if (normalized.isEmpty())
    {
        return {};
    }

    return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString questAssistRawMissionText(const QuestHelpResult &result)
{
    QStringList fields;
    const QString title = Utility::normalizeDisplayText(result.questTitle.isEmpty()
                                                           ? result.selectedQuestTitle
                                                           : result.questTitle);
    const QString objective = Utility::normalizeDisplayText(result.objectiveText.isEmpty()
                                                               ? result.selectedObjective
                                                               : result.objectiveText);
    const QString description = Utility::normalizeDisplayText(result.descriptionText.isEmpty()
                                                                 ? result.selectedDescription
                                                                 : result.descriptionText);
    if (!title.isEmpty())
    {
        fields.append(title);
    }
    if (!objective.isEmpty() && !questSemanticFieldsLookEquivalent(objective, title))
    {
        fields.append(objective);
    }
    if (!description.isEmpty()
        && !questSemanticFieldsLookEquivalent(description, title)
        && !questSemanticFieldsLookEquivalent(description, objective))
    {
        fields.append(description);
    }
    return fields.join(QLatin1Char('\n'));
}

QString questAssistRawMissionText(const QuestOcrEvidence &evidence)
{
    QStringList fields;
    const QString title = Utility::normalizeDisplayText(evidence.questTitle.isEmpty()
                                                           ? evidence.rawQuestTitle
                                                           : evidence.questTitle);
    const QString objective = Utility::normalizeDisplayText(evidence.objective.isEmpty()
                                                               ? evidence.rawObjective
                                                               : evidence.objective);
    const QString description = Utility::normalizeDisplayText(evidence.description.isEmpty()
                                                                 ? evidence.rawDescription
                                                                 : evidence.description);
    if (!title.isEmpty())
    {
        fields.append(title);
    }
    if (!objective.isEmpty() && !questSemanticFieldsLookEquivalent(objective, title))
    {
        fields.append(objective);
    }
    if (!description.isEmpty()
        && !questSemanticFieldsLookEquivalent(description, title)
        && !questSemanticFieldsLookEquivalent(description, objective))
    {
        fields.append(description);
    }
    if (fields.isEmpty())
    {
        const QString visibleHint = Utility::normalizeDisplayText(evidence.visibleTextHint);
        if (!visibleHint.isEmpty())
        {
            fields.append(visibleHint);
        }
    }
    return fields.join(QLatin1Char('\n'));
}

QString questAssistTitleText(const QuestHelpResult &result)
{
    const QString originalTitle = normalizeQuestTitleField(result.questTitle);
    if (!originalTitle.isEmpty())
    {
        return originalTitle;
    }

    return normalizeQuestTitleField(result.selectedQuestTitle);
}

QString questAssistTranslatedMissionText(const QuestHelpResult &result)
{
    const QString translatedTitle = normalizeQuestTitleField(result.questTitleArabic);
    if (!translatedTitle.isEmpty())
    {
        return translatedTitle;
    }

    const QString translatedObjective = normalizeQuestMultilineField(result.currentObjectiveArabic);
    if (!translatedObjective.isEmpty())
    {
        return translatedObjective;
    }

    return normalizeQuestMultilineField(result.descriptionArabic);
}

QString questAssistObjectiveText(const QuestHelpResult &result)
{
    QString objective = normalizeQuestMultilineField(result.currentObjectiveArabic);
    if (objective.isEmpty())
    {
        objective = normalizeQuestMultilineField(result.objectiveText);
    }
    if (objective.isEmpty())
    {
        objective = normalizeQuestMultilineField(result.selectedObjective);
    }
    return objective;
}

QString normalizedLanguage(const QString &language, const QString &fallback)
{
    const QString trimmed = language.trimmed();
    if (!trimmed.isEmpty())
    {
        return trimmed;
    }
    const QString fallbackTrimmed = fallback.trimmed();
    return fallbackTrimmed.isEmpty() ? QStringLiteral("Arabic") : fallbackTrimmed;
}

QString overlayThemeLabel(const QString &themeId)
{
    const QString normalized = themeId.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("hearts"))
    {
        return QStringLiteral("Hearts");
    }
    if (normalized == QStringLiteral("stars"))
    {
        return QStringLiteral("Stars");
    }
    if (normalized == QStringLiteral("planets"))
    {
        return QStringLiteral("Planets");
    }
    if (normalized == QStringLiteral("clouds"))
    {
        return QStringLiteral("Clouds");
    }
    if (normalized == QStringLiteral("sakura"))
    {
        return QStringLiteral("Sakura");
    }
    if (normalized == QStringLiteral("neon"))
    {
        return QStringLiteral("Neon");
    }
    return QStringLiteral("Default");
}

QString overlaySizeLabel(const QString &sizePresetId)
{
    const QString normalized = sizePresetId.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("small"))
    {
        return QStringLiteral("Small");
    }
    if (normalized == QStringLiteral("medium"))
    {
        return QStringLiteral("Medium");
    }
    return QStringLiteral("Large");
}

bool isArabicTarget(const QString &targetLanguage)
{
    const QString normalized = targetLanguage.trimmed();
    return normalized.compare(QStringLiteral("Arabic"), Qt::CaseInsensitive) == 0;
}

bool hasPipelineError(const SessionState *sessionState)
{
    if (sessionState == nullptr)
    {
        return false;
    }

    return sessionState->audioState() == ServiceState::Error
        || sessionState->sttState() == ServiceState::Error
        || sessionState->translationState() == ServiceState::Error
        || sessionState->overlayState() == ServiceState::Error;
}

QString activeErrorDetail(const SessionState *sessionState, const QString &fallback)
{
    if (sessionState == nullptr)
    {
        return fallback.trimmed();
    }

    const QVector<QPair<ServiceState, QString>> candidates = {
        {sessionState->translationState(), sessionState->translationDetail()},
        {sessionState->sttState(), sessionState->sttDetail()},
        {sessionState->audioState(), sessionState->audioDetail()},
        {sessionState->overlayState(), sessionState->overlayDetail()}
    };
    for (const auto &candidate : candidates)
    {
        if (candidate.first == ServiceState::Error)
        {
            const QString detail = candidate.second.trimmed();
            if (!detail.isEmpty())
            {
                return detail;
            }
        }
    }

    return fallback.trimmed().isEmpty()
        ? QStringLiteral("A service needs attention before live translation can continue.")
        : fallback.trimmed();
}

bool hasKnownGameTitle(const RuntimeStatusSnapshot &snapshot)
{
    return !snapshot.activeGameId.trimmed().isEmpty()
        && !snapshot.activeGameDisplayName.trimmed().isEmpty()
        && snapshot.activeGameDisplayName.trimmed() != QStringLiteral("No active game");
}

RuntimeStatusSnapshot normalizedGamePresentationStatus(RuntimeStatusSnapshot snapshot)
{
    if (!hasKnownGameTitle(snapshot) || snapshot.activeContentType != RuntimeContentType::Game)
    {
        return snapshot;
    }

    const QString gameTitle = snapshot.activeGameDisplayName.trimmed();
    snapshot.activeContentTitle = gameTitle;
    snapshot.activeContentAppName = gameTitle;
    return snapshot;
}

bool hasRememberedGameTarget(const RuntimeStatusSnapshot &snapshot)
{
    return !snapshot.rememberedGameId.trimmed().isEmpty()
        && !snapshot.rememberedGameDisplayName.trimmed().isEmpty();
}

bool hasStoryBriefTarget(const RuntimeStatusSnapshot &snapshot)
{
    return hasKnownGameTitle(snapshot) || hasRememberedGameTarget(snapshot);
}

QString questHelpFailureSubtitle(const QString &reason)
{
    const QString normalizedReason = reason.trimmed();
    if (normalizedReason == QStringLiteral("service_unavailable")
        || normalizedReason == QStringLiteral("missing_api_key"))
    {
        return QStringLiteral("Quest Help needs the explanation service to be available.");
    }
    if (normalizedReason == QStringLiteral("ocr_service_unavailable"))
    {
        return QStringLiteral("Quest Help needs screen reading to be available.");
    }
    if (normalizedReason == QStringLiteral("app_game_not_latched")
        || normalizedReason == QStringLiteral("no_supported_game_latched"))
    {
        return QStringLiteral("Open the active game before requesting quest help.");
    }
    if (normalizedReason == QStringLiteral("no_recent_quest_snapshot")
        || normalizedReason == QStringLiteral("snapshot_stale_or_missing"))
    {
        return QStringLiteral("A fresh quest snapshot is not available yet.");
    }
    if (normalizedReason == QStringLiteral("unsupported_layout_requires_quest_screen")
        || normalizedReason == QStringLiteral("unsupported_layout_requires_quest_journal")
        || normalizedReason == QStringLiteral("quest_journal_layout_not_detected"))
    {
        return QStringLiteral("Open the quest screen so LiveGame can read the objective.");
    }
    if (normalizedReason == QStringLiteral("trusted_target_missing")
        || normalizedReason == QStringLiteral("live_target_unavailable"))
    {
        return QStringLiteral("Quest Help needs the active game target to be available.");
    }
    if (normalizedReason == QStringLiteral("capture_untrusted")
        || normalizedReason == QStringLiteral("trusted_capture_unavailable")
        || normalizedReason == QStringLiteral("untrusted_capture_source"))
    {
        return QStringLiteral("Live capture is not trusted for this target.");
    }
    if (normalizedReason == QStringLiteral("capture_failed"))
    {
        return QStringLiteral("LiveGame could not capture the quest screen right now.");
    }
    if (normalizedReason == QStringLiteral("quest_screen_not_visible"))
    {
        return QStringLiteral("Open the quest screen so LiveGame can read the current objective.");
    }
    if (normalizedReason == QStringLiteral("quest_evidence_too_weak"))
    {
        return QStringLiteral("Quest Help needs clearer quest evidence from the current screen.");
    }
    if (normalizedReason == QStringLiteral("vision_extraction_failed"))
    {
        return QStringLiteral("LiveGame could not extract a grounded quest from the current screen.");
    }
    if (normalizedReason == QStringLiteral("translation_failed"))
    {
        return QStringLiteral("Quest Help could not finish translating the grounded quest text.");
    }
    if (normalizedReason == QStringLiteral("grounding_failed"))
    {
        return QStringLiteral("Quest Help rejected the result because it was not grounded enough.");
    }
    if (normalizedReason == QStringLiteral("renderability_failed"))
    {
        return QStringLiteral("Quest Help could not build a safe result from the available quest fields.");
    }
    if (normalizedReason == QStringLiteral("request_timed_out"))
    {
        return QStringLiteral("Quest Help timed out while reading the screen.");
    }
    return QStringLiteral("Quest Help cannot read enough context yet.");
}

bool isLiveTranslationActive(const SessionState *sessionState,
                             const RuntimeStatusSnapshot &snapshot,
                             const QString &currentTranslation)
{
    const bool requested = sessionState != nullptr ? sessionState->pipelineRequested() : snapshot.pipelineRequested;
    return requested
        && ((sessionState != nullptr && sessionState->translationState() == ServiceState::Running)
            || !currentTranslation.trimmed().isEmpty());
}

QString contentTypeLabel(const RuntimeContentType type)
{
    switch (type)
    {
    case RuntimeContentType::Game:
        return QStringLiteral("Game");
    case RuntimeContentType::Music:
        return QStringLiteral("Music");
    case RuntimeContentType::Video:
        return QStringLiteral("Video");
    case RuntimeContentType::General:
        return QStringLiteral("General");
    }

    return QStringLiteral("General");
}

QString contentTypeTone(const RuntimeContentType type)
{
    switch (type)
    {
    case RuntimeContentType::Game:
        return QStringLiteral("game");
    case RuntimeContentType::Music:
        return QStringLiteral("music");
    case RuntimeContentType::Video:
        return QStringLiteral("video");
    case RuntimeContentType::General:
        return QStringLiteral("general");
    }

    return QStringLiteral("general");
}

QString serviceStateText(const ServiceState state, const QString &runningText = QStringLiteral("Running"))
{
    switch (state)
    {
    case ServiceState::Starting:
        return QStringLiteral("Starting");
    case ServiceState::Running:
        return runningText;
    case ServiceState::Error:
        return QStringLiteral("Attention");
    case ServiceState::Stopped:
        return QStringLiteral("Stopped");
    case ServiceState::Idle:
    default:
        return QStringLiteral("Idle");
    }
}

QString contentTitleText(const RuntimeStatusSnapshot &snapshot)
{
    const QString title = snapshot.activeContentTitle.trimmed();
    if (!title.isEmpty() && title != QStringLiteral("No active game"))
    {
        return title;
    }
    return QStringLiteral("No active game detected");
}

QString contentSubtitleText(const RuntimeStatusSnapshot &snapshot, const bool rememberedGameLatched)
{
    if (rememberedGameLatched && hasKnownGameTitle(snapshot))
    {
        return QStringLiteral("Using the remembered game identity while the foreground settles.");
    }

    if (hasKnownGameTitle(snapshot)
        && snapshot.activeContentType == RuntimeContentType::Game
        && snapshot.targetWindowHandle == 0)
    {
        return QStringLiteral("Game identity is known; waiting for a readable target window.");
    }

    const QString appName = snapshot.activeContentAppName.trimmed();
    if (hasKnownGameTitle(snapshot))
    {
        return snapshot.profileLoaded
            ? QStringLiteral("Game profile loaded. Theme and actions are ready.")
            : QStringLiteral("Game recognized. No supported profile is loaded for this title yet.");
    }
    const QString title = snapshot.activeContentTitle.trimmed();
    if (!appName.isEmpty()
        && !title.isEmpty()
        && Utility::normalizeComparableText(appName) != Utility::normalizeComparableText(title))
    {
        return QStringLiteral("Foreground app: %1").arg(appName);
    }
    if (!appName.isEmpty())
    {
        return QStringLiteral("Foreground app detected; game identity is still pending.");
    }
    return QStringLiteral("Start translation or bring a game forward to lock context.");
}

QString liveStateLabel(const SessionState *sessionState, const RuntimeStatusSnapshot &snapshot, const QString &currentTranslation)
{
    if (hasPipelineError(sessionState) || snapshot.sessionHealth == SessionHealth::AttentionRequired)
    {
        return QStringLiteral("Attention");
    }
    const bool requested = sessionState != nullptr && sessionState->pipelineRequested();
    const bool starting = requested
        && (snapshot.sessionHealth == SessionHealth::Starting
            || (sessionState != nullptr
                && (sessionState->audioState() == ServiceState::Starting
                    || sessionState->sttState() == ServiceState::Starting
                    || sessionState->translationState() == ServiceState::Starting)));
    const bool translating = requested
        && ((sessionState != nullptr && sessionState->translationState() == ServiceState::Running)
            || !currentTranslation.trimmed().isEmpty());
    const bool listening = requested
        || (sessionState != nullptr && (sessionState->audioActive() || sessionState->audioActivity().captureActive))
        || snapshot.audioCaptureActive;
    if (starting)
    {
        return QStringLiteral("Starting");
    }
    if (translating)
    {
        return QStringLiteral("Translating");
    }
    if (listening)
    {
        return QStringLiteral("Listening");
    }
    return QStringLiteral("Ready");
}

QString liveStateTone(const SessionState *sessionState, const RuntimeStatusSnapshot &snapshot, const QString &currentTranslation)
{
    if (hasPipelineError(sessionState) || snapshot.sessionHealth == SessionHealth::AttentionRequired)
    {
        return QStringLiteral("danger");
    }
    const bool requested = sessionState != nullptr && sessionState->pipelineRequested();
    const bool starting = requested
        && (snapshot.sessionHealth == SessionHealth::Starting
            || (sessionState != nullptr
                && (sessionState->audioState() == ServiceState::Starting
                    || sessionState->sttState() == ServiceState::Starting
                    || sessionState->translationState() == ServiceState::Starting)));
    const bool translating = requested
        && ((sessionState != nullptr && sessionState->translationState() == ServiceState::Running)
            || !currentTranslation.trimmed().isEmpty());
    const bool listening = requested
        || (sessionState != nullptr && (sessionState->audioActive() || sessionState->audioActivity().captureActive))
        || snapshot.audioCaptureActive;
    if (starting)
    {
        return QStringLiteral("warning");
    }
    if (translating)
    {
        return QStringLiteral("active");
    }
    if (listening)
    {
        return QStringLiteral("listening");
    }
    return QStringLiteral("neutral");
}

QString currentTranslationPlaceholder()
{
    return QStringLiteral("Ready when your game speaks.\nPress Start to begin live translation.");
}

QString currentSourcePlaceholder()
{
    return QStringLiteral("Source speech preview appears below the translated line.");
}

QString historyEmptyPlaceholder()
{
    return QStringLiteral("Recent subtitles will appear here once translated lines are finalized.");
}

void logCorrectionUiEvent(const QString &eventName,
                          const bool enabled,
                          const QString &reason,
                          const QString &feedEntryId,
                          const QString &subtitleUnitId,
                          const QString &logicalRequestId,
                          const QString &correctionId = QString(),
                          const bool success = false,
                          const int correctedLength = 0)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("feedEntryId"), feedEntryId.trimmed());
    fields.insert(QStringLiteral("subtitleUnitId"), subtitleUnitId.trimmed());
    fields.insert(QStringLiteral("logicalRequestId"), logicalRequestId.trimmed());
    fields.insert(QStringLiteral("correctionId"), correctionId.trimmed());
    fields.insert(QStringLiteral("success"), success);
    fields.insert(QStringLiteral("reason"), reason.trimmed());
    fields.insert(QStringLiteral("correctedLength"), correctedLength);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrection"),
            QStringLiteral("%1 enabled=%2 success=%3 reason=%4 feedEntryId=%5 subtitleUnitId=%6 logicalRequestId=%7 correctionId=%8 correctedLength=%9 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     success ? QStringLiteral("true") : QStringLiteral("false"),
                     reason,
                     feedEntryId,
                     subtitleUnitId,
                     logicalRequestId,
                     correctionId,
                     QString::number(correctedLength)));
}

QString controlTitleText(const SessionState *sessionState,
                         const RuntimeStatusSnapshot &snapshot,
                         const QString &currentTranslation)
{
    const bool requested = sessionState != nullptr && sessionState->pipelineRequested();
    const bool error = hasPipelineError(sessionState) || snapshot.sessionHealth == SessionHealth::AttentionRequired;
    const bool starting = requested
        && (snapshot.sessionHealth == SessionHealth::Starting
            || (sessionState != nullptr
                && (sessionState->audioState() == ServiceState::Starting
                    || sessionState->sttState() == ServiceState::Starting
                    || sessionState->translationState() == ServiceState::Starting)));
    const bool translating = requested
        && ((sessionState != nullptr && sessionState->translationState() == ServiceState::Running)
            || !currentTranslation.trimmed().isEmpty());
    if (error)
    {
        return QStringLiteral("Attention Required");
    }
    if (!requested)
    {
        return QStringLiteral("Live Translation");
    }
    if (starting)
    {
        return QStringLiteral("Preparing Capture");
    }
    if (translating)
    {
        return QStringLiteral("Translation Flow Active");
    }
    return QStringLiteral("Listening for Game Dialogue");
}

QString controlModeSummaryText(const AudioInputMode audioInputMode)
{
    if (audioInputMode == AudioInputMode::GeneralMode)
    {
        return QStringLiteral("Source: System Audio / WASAPI Loopback. Foreground context: heuristic.");
    }
    return QStringLiteral("Source: Game process audio when a session is confirmed. Mode: %1.")
        .arg(audioInputModeLabel(audioInputMode));
}

QString controlDetailText(const SessionState *sessionState,
                          const RuntimeStatusSnapshot &snapshot,
                          const QString &currentTranslation,
                          const QString &latestDiagnosticNote,
                          const AudioInputMode audioInputMode)
{
    const bool requested = sessionState != nullptr && sessionState->pipelineRequested();
    const bool error = hasPipelineError(sessionState) || snapshot.sessionHealth == SessionHealth::AttentionRequired;
    const bool starting = requested
        && (snapshot.sessionHealth == SessionHealth::Starting
            || (sessionState != nullptr
                && (sessionState->audioState() == ServiceState::Starting
                    || sessionState->sttState() == ServiceState::Starting
                    || sessionState->translationState() == ServiceState::Starting)));
    const bool translating = requested
        && ((sessionState != nullptr && sessionState->translationState() == ServiceState::Running)
            || !currentTranslation.trimmed().isEmpty());
    if (error)
    {
        return QStringLiteral("%1 %2").arg(activeErrorDetail(sessionState, latestDiagnosticNote),
                                           controlModeSummaryText(audioInputMode));
    }
    if (!requested)
    {
        return QStringLiteral("Choose a capture mode, then start live translation. %1")
            .arg(controlModeSummaryText(audioInputMode));
    }
    if (starting)
    {
        return QStringLiteral("Starting the capture and translation services. %1")
            .arg(controlModeSummaryText(audioInputMode));
    }
    if (snapshot.activeContentType == RuntimeContentType::Game)
    {
        const QString title = contentTitleText(snapshot);
        return snapshot.profileLoaded
            ? QStringLiteral("Reading %1 with the matching game profile. %2").arg(title, controlModeSummaryText(audioInputMode))
            : QStringLiteral("Reading %1 with generic game identity. %2").arg(title, controlModeSummaryText(audioInputMode));
    }
    if (snapshot.activeContentType == RuntimeContentType::Music)
    {
        return translating
            ? QStringLiteral("Translating audio in music context. %1").arg(controlModeSummaryText(audioInputMode))
            : QStringLiteral("Listening to music context. %1").arg(controlModeSummaryText(audioInputMode));
    }
    if (snapshot.activeContentType == RuntimeContentType::Video)
    {
        return translating
            ? QStringLiteral("Translating video dialogue. %1").arg(controlModeSummaryText(audioInputMode))
            : QStringLiteral("Listening to video context. %1").arg(controlModeSummaryText(audioInputMode));
    }
    return translating
        ? QStringLiteral("Translation is flowing through the subtitle stage. %1").arg(controlModeSummaryText(audioInputMode))
        : QStringLiteral("Listening for the next line. %1").arg(controlModeSummaryText(audioInputMode));
}

QString mascotCaptionText(const SessionState *sessionState,
                          const RuntimeStatusSnapshot &snapshot,
                          const QString &currentTranslation)
{
    const bool requested = sessionState != nullptr && sessionState->pipelineRequested();
    if (hasPipelineError(sessionState) || snapshot.sessionHealth == SessionHealth::AttentionRequired)
    {
        return QStringLiteral("Service attention is needed before the stage can continue.");
    }
    if (!requested)
    {
        return QStringLiteral("Game identity drives the atmosphere without crowding the subtitle stage.");
    }
    if (snapshot.activeContentType == RuntimeContentType::Game && hasKnownGameTitle(snapshot))
    {
        return QStringLiteral("Identity locked: %1").arg(contentTitleText(snapshot));
    }
    if (snapshot.activeContentType == RuntimeContentType::Music)
    {
        return QStringLiteral("LiveGame is tuned for audio context.");
    }
    if (snapshot.activeContentType == RuntimeContentType::Video)
    {
        return QStringLiteral("LiveGame is tuned for video dialogue.");
    }
    if (!currentTranslation.trimmed().isEmpty())
    {
        return QStringLiteral("Subtitle motion is active and restrained.");
    }
    return QStringLiteral("Waiting for the next readable line.");
}

QString identityTitleText(const RuntimeStatusSnapshot &snapshot, const ChameleonThemePack &pack)
{
    if (hasKnownGameTitle(snapshot))
    {
        return snapshot.activeGameDisplayName.trimmed();
    }
    if (hasRememberedGameTarget(snapshot))
    {
        return snapshot.rememberedGameDisplayName.trimmed();
    }
    if (!pack.isDefaultPack && !pack.canonicalGameTitle.trimmed().isEmpty())
    {
        return pack.canonicalGameTitle.trimmed();
    }
    return QStringLiteral("LiveGame Translation Desk");
}

QString identitySubtitleText(const RuntimeStatusSnapshot &snapshot, const ChameleonThemePack &pack)
{
    const bool rememberedGameLatched = !hasKnownGameTitle(snapshot) && hasRememberedGameTarget(snapshot);
    const QString signatureCharacter = pack.signatureCharacterName.trimmed();

    if (rememberedGameLatched)
    {
        return QStringLiteral("Holding the last game mood while foreground focus settles.");
    }
    if (hasKnownGameTitle(snapshot))
    {
        if (!signatureCharacter.isEmpty()
            && !pack.isDefaultPack
            && Utility::normalizeComparableText(signatureCharacter)
                != Utility::normalizeComparableText(snapshot.activeGameDisplayName))
        {
            return snapshot.profileLoaded
                ? QStringLiteral("%1 shapes the current identity pack.").arg(signatureCharacter)
                : QStringLiteral("Game recognized. This title is using the default identity pack.");
        }

        return snapshot.profileLoaded
            ? QStringLiteral("Theme, glow, and mascot state are tuned for this game.")
            : QStringLiteral("Game recognized. Default identity styling is active.");
    }
    if (!pack.isDefaultPack && !signatureCharacter.isEmpty())
    {
        return QStringLiteral("Identity pack anchored by %1.").arg(signatureCharacter);
    }

    return QStringLiteral("LiveGame is ready to interpret the active game context.");
}

QString identityBrandCaptionText(const RuntimeStatusSnapshot &snapshot, const ChameleonThemePack &pack)
{
    if (hasKnownGameTitle(snapshot))
    {
        const QString gameTitle = snapshot.activeGameDisplayName.trimmed();
        return !pack.isDefaultPack
            ? QStringLiteral("LiveGame is wearing %1 through %2.").arg(gameTitle, pack.resolvedTitleText())
            : QStringLiteral("LiveGame is following %1 with the default mood.").arg(gameTitle);
    }
    if (hasRememberedGameTarget(snapshot))
    {
        return QStringLiteral("Remembered game: %1").arg(snapshot.rememberedGameDisplayName.trimmed());
    }

    return QStringLiteral("LiveGame holds the core mood. Game identity becomes a second layer.");
}

bool isMeaningfulHistoryLine(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    const QString comparable = Utility::normalizeComparableText(normalized);
    return comparable.size() >= 8 || comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() >= 2;
}

bool isNaturalRepeatableSubtitleLine(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    static const QSet<QString> repeatable{
        QString::fromUtf8(u8"نعم"),
        QString::fromUtf8(u8"لا"),
        QString::fromUtf8(u8"حسنا"),
        QString::fromUtf8(u8"انتظر"),
        QString::fromUtf8(u8"هيا"),
        QString::fromUtf8(u8"ماذا"),
        QString::fromUtf8(u8"مفهوم"),
        QString::fromUtf8(u8"شكرا"),
        QString::fromUtf8(u8"لا باس"),
        QString::fromUtf8(u8"من انت"),
        QString::fromUtf8(u8"اين نحن")
    };
    return repeatable.contains(comparable);
}

bool areComparableLineVariants(const QString &left, const QString &right)
{
    if (left.isEmpty() || right.isEmpty())
    {
        return false;
    }
    if (left == right || left.startsWith(right) || right.startsWith(left))
    {
        return true;
    }
    const int minimumLength = qMin(left.size(), right.size());
    int sharedPrefixLength = 0;
    while (sharedPrefixLength < minimumLength && left.at(sharedPrefixLength) == right.at(sharedPrefixLength))
    {
        ++sharedPrefixLength;
    }
    if (minimumLength >= 12 && sharedPrefixLength >= (minimumLength * 0.68))
    {
        return true;
    }
    const QStringList leftWords = left.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList rightWords = right.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int sharedWords = 0;
    while (sharedWords < qMin(leftWords.size(), rightWords.size())
           && leftWords.at(sharedWords) == rightWords.at(sharedWords))
    {
        ++sharedWords;
    }
    return sharedWords >= 3;
}

QString firstMeaningfulGlyph(const QString &text)
{
    for (const QChar character : text.trimmed())
    {
        if (character.isLetterOrNumber())
        {
            return QString(character).toUpper();
        }
    }
    return QString();
}

QString fallbackMonogram(const RuntimeStatusSnapshot &snapshot)
{
    const QString titleGlyph = firstMeaningfulGlyph(snapshot.activeContentTitle);
    if (!titleGlyph.isEmpty())
    {
        return titleGlyph;
    }
    return contentTypeLabel(snapshot.activeContentType).left(1);
}

QStringList gameArtworkCandidates(const RuntimeStatusSnapshot &snapshot)
{
    if (snapshot.activeGameId.trimmed().isEmpty())
    {
        return {};
    }
    return {
        QStringLiteral(":/games/icons/%1.png").arg(snapshot.activeGameId),
        QStringLiteral(":/games/icons/%1.webp").arg(snapshot.activeGameId),
        QStringLiteral(":/games/logos/%1.png").arg(snapshot.activeGameId)
    };
}

QString questSignatureForEvidence(const QuestOcrEvidence &evidence)
{
    return questSemanticSignature(evidence);
}

QString stableQuestSignatureForEvidence(const QuestOcrEvidence &evidence)
{
    return questStableSignature(evidence);
}

} // namespace

MainWindow::MainWindow(SessionState *sessionState, QWidget *parent)
    : QMainWindow(parent)
    , m_sessionState(sessionState)
{
    setObjectName(QStringLiteral("LiveGameMainWindow"));
    setWindowTitle(QStringLiteral("LiveGame"));
    setWindowFlags(kUseCustomFramelessChrome
                       ? (Qt::Window | Qt::FramelessWindowHint | Qt::WindowSystemMenuHint)
                       : (Qt::Window
                          | Qt::WindowTitleHint
                          | Qt::WindowSystemMenuHint
                          | Qt::WindowMinimizeButtonHint
                          | Qt::WindowMaximizeButtonHint
                          | Qt::WindowCloseButtonHint));
    setLayoutDirection(Qt::LeftToRight);
    resize(1480, 940);
    setMinimumSize(1180, 720);
    m_persistentContentClearTimer = new QTimer(this);
    m_persistentContentClearTimer->setSingleShot(true);
    connect(m_persistentContentClearTimer, &QTimer::timeout, this, [this]() {
        if (!m_hasPersistentContentStatus || hasUsableContentState(m_lastRuntimeStatus))
        {
            return;
        }

        clearPersistentContentState();
        refreshUiState();
    });
    m_windowInteractionSettleTimer = new QTimer(this);
    m_windowInteractionSettleTimer->setSingleShot(true);
    connect(m_windowInteractionSettleTimer, &QTimer::timeout, this, [this]() {
        setWorkspaceInteractionPerformanceMode(false);
    });
    m_audioActivityUiTimer = new QTimer(this);
    m_audioActivityUiTimer->setSingleShot(true);
    m_audioActivityUiTimer->setInterval(33);
    connect(m_audioActivityUiTimer, &QTimer::timeout, this, &MainWindow::applyPendingAudioActivityUiUpdate);
    m_storyBriefService = new GameStoryBriefService(this);
    m_storyBriefDialog = nullptr;
    m_accountDialog = new AccountDialog(this);
    m_loginDialog = new LoginDialog(nullptr);
    connect(this, &QObject::destroyed, m_loginDialog, &QObject::deleteLater);
    m_subscriptionDialog = new SubscriptionDialog(this);
    m_authClient = new BackendAuthClient(this);
    m_questOcrService = new QuestOcrService(this);
    m_questHelpService = new QuestHelpService(this);
    m_nyraController = new NyraController(this);
    m_questHelpDialog = new QuestHelpDialog(m_questHelpService, this);
    m_questAssistController = new QuestAssistController(this);
    m_questAssistController->setServices(m_questOcrService, m_questHelpService);
    connect(m_questAssistController,
            &QuestAssistController::cardStateChanged,
            this,
            &MainWindow::questAssistCardStateForOverlayChanged);
    m_questHelpOcrTimeoutTimer = new QTimer(this);
    m_questHelpOcrTimeoutTimer->setSingleShot(true);
    m_questSnapshotRefreshTimer = new QTimer(this);
    m_questSnapshotRefreshTimer->setSingleShot(true);
    m_questHelpAutoRegenerateTimer = new QTimer(this);
    m_questHelpAutoRegenerateTimer->setSingleShot(true);
    connect(m_questSnapshotRefreshTimer, &QTimer::timeout, this, &MainWindow::requestBackgroundQuestSnapshot);
    connect(m_questHelpAutoRegenerateTimer,
            &QTimer::timeout,
            this,
            &MainWindow::requestAutoQuestHelpForPendingSignature);
    connect(m_questHelpOcrTimeoutTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingQuestHelpOcrRequestId.isEmpty() || m_questHelpDialog == nullptr)
        {
            return;
        }

        const QString requestId = m_pendingQuestHelpOcrRequestId;
        m_pendingQuestHelpOcrTimedOut = true;
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::OcrRejected,
                                QStringLiteral("ocr_rejected"),
                                QStringLiteral("request_timed_out"));
        QuestHelpTarget target;
        target.gameId = m_pendingQuestHelpGameId;
        target.gameTitle = m_pendingQuestHelpGameTitle;
        target.valid = !target.gameId.trimmed().isEmpty();
        m_questHelpDialog->showQuestReadFailure(target.gameId,
                                                m_pendingQuestHelpGameTitle,
                                                questHelpReadFailureText(target, QStringLiteral("request_timed_out")),
                                                QString(),
                                                QStringLiteral("request_timed_out"),
                                                requestId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ocr_timeout_fired component='MainWindow' requestId='%1' gameId='%2' dispatched=%3 dispatchedAtMs=%4 reason='request_timed_out'")
                       .arg(requestId,
                            m_pendingQuestHelpGameId,
                            m_pendingQuestHelpOcrDispatched ? QStringLiteral("true") : QStringLiteral("false"),
                            QString::number(m_pendingQuestHelpOcrDispatchedAtMs)));
    });
    if (m_questOcrService != nullptr)
    {
        connect(m_questOcrService,
                &QuestOcrService::freshEvidenceReady,
                this,
                &MainWindow::handleQuestOcrEvidenceReady);
        connect(m_questOcrService,
                &QuestOcrService::scanDispatched,
                this,
                [this](const QString &requestId,
                       const QuestOcrRequestPriority priority,
                       const qint64 enqueuedAtMs,
                       const qint64 dispatchedAtMs,
                       const qint64 queueWaitMs) {
                    logInfo(QStringLiteral("QuestHelp"),
                            QStringLiteral("ocr_dispatch_observed component='MainWindow' requestId='%1' priority='%2' enqueuedAtMs=%3 dispatchedAtMs=%4 queued_ms=%5 pendingRequestId='%6'")
                                .arg(requestId,
                                     priority == QuestOcrRequestPriority::UserInitiated ? QStringLiteral("user") : QStringLiteral("background"),
                                     QString::number(enqueuedAtMs),
                                     QString::number(dispatchedAtMs),
                                     QString::number(queueWaitMs),
                                     m_pendingQuestHelpOcrRequestId));
                    if (priority != QuestOcrRequestPriority::UserInitiated
                        || requestId.trimmed() != m_pendingQuestHelpOcrRequestId.trimmed())
                    {
                        return;
                    }
                    m_pendingQuestHelpOcrDispatched = true;
                    m_pendingQuestHelpOcrDispatchedAtMs = dispatchedAtMs;
                    m_pendingQuestHelpOcrTimedOut = false;
                    if (m_questHelpOcrTimeoutTimer != nullptr)
                    {
                        m_questHelpOcrTimeoutTimer->start(kQuestHelpOcrTimeoutMs);
                    }
                    transitionQuestHelpFlow(requestId,
                                            QuestHelpFlowState::WaitingForInitialCapture,
                                            QStringLiteral("ocr_dispatched"),
                                            QString(),
                                            QString(),
                                            QString());
                },
                Qt::QueuedConnection);
        connect(m_questOcrService,
                &QuestOcrService::scanDropped,
                this,
                [this](const QString &requestId,
                       const QuestOcrRequestPriority priority,
                       const QString &reason) {
                    logInfo(QStringLiteral("QuestHelp"),
                            QStringLiteral("ocr_drop_observed component='MainWindow' requestId='%1' priority='%2' reason='%3' pendingRequestId='%4' backgroundRequestId='%5'")
                                .arg(requestId,
                                     priority == QuestOcrRequestPriority::UserInitiated ? QStringLiteral("user") : QStringLiteral("background"),
                                     reason,
                                     m_pendingQuestHelpOcrRequestId,
                                     m_backgroundQuestSnapshotRequestId));
                    if (requestId == m_backgroundQuestSnapshotRequestId)
                    {
                        m_backgroundQuestSnapshotRequestId.clear();
                        m_backgroundQuestSnapshotContextLines.clear();
                    }
                    if (requestId == m_pendingQuestHelpOcrRequestId)
                    {
                        m_pendingQuestHelpOcrRequestId.clear();
                        m_pendingQuestHelpOcrDispatched = false;
                        m_pendingQuestHelpOcrTimedOut = false;
                    }
                },
                Qt::QueuedConnection);
    }
    if (m_questHelpService != nullptr)
    {
        connect(m_questHelpService,
                &QuestHelpService::questHelpReady,
                this,
                &MainWindow::handleEmbeddedQuestHelpReady);
    }
    if (m_storyBriefService != nullptr)
    {
        connect(m_storyBriefService,
                &GameStoryBriefService::briefReady,
                this,
                &MainWindow::handleStoryBriefReady);
    }
    if (m_questHelpDialog != nullptr)
    {
        connect(m_questHelpDialog, &QuestHelpDialog::visibilityChanged, this, [this](const bool visible) {
            if (!visible)
            {
                if (!m_pendingQuestHelpOcrRequestId.isEmpty())
                {
                    m_lastCancelledQuestHelpRequestId = m_pendingQuestHelpOcrRequestId;
                    transitionQuestHelpFlow(m_pendingQuestHelpOcrRequestId,
                                            QuestHelpFlowState::Cancelled,
                                            QStringLiteral("ui_drop"),
                                            QStringLiteral("dialog_hidden"));
                    logInfo(QStringLiteral("QuestHelp"),
                            QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='ocr' reason='dialog_hidden'")
                                .arg(m_pendingQuestHelpOcrRequestId, m_pendingQuestHelpGameId));
                }
                m_pendingQuestHelpOcrRequestId.clear();
                if (m_questHelpOcrTimeoutTimer != nullptr)
                {
                    m_questHelpOcrTimeoutTimer->stop();
                }
                if (m_questSnapshotRefreshTimer != nullptr)
                {
                    m_questSnapshotRefreshTimer->stop();
                }
                m_pendingAutoQuestGameId.clear();
                m_pendingAutoQuestSignature.clear();
            }
            scheduleQuestSnapshotRefresh(m_lastRuntimeStatus);
            refreshUiState();
        });
        connect(m_questHelpDialog, &QuestHelpDialog::retryRequested, this, &MainWindow::openQuestHelpDialog);
    }
    if (m_loginDialog != nullptr)
    {
        connect(m_loginDialog, &LoginDialog::loginSucceeded, this, &MainWindow::completeLogin);
        connect(m_loginDialog, &LoginDialog::dialogDismissed, this, &MainWindow::handleLoginDialogDismissed);
    }
    if (m_authClient != nullptr)
    {
        connect(m_authClient, &BackendAuthClient::sessionRestored, this, &MainWindow::handleSessionRestored);
        connect(m_authClient, &BackendAuthClient::logoutFinished, this, &MainWindow::handleLogoutFinished);
    }
    if (m_accountDialog != nullptr)
    {
        connect(m_accountDialog, &AccountDialog::manageSubscriptionRequested, this, [this]() {
            if (m_accountDialog != nullptr)
            {
                m_accountDialog->hide();
            }
            openSubscriptionDialog();
        });
        connect(m_accountDialog, &AccountDialog::signOutRequested, this, &MainWindow::handleSignOutRequested);
    }
    buildUi();
    initializeQuestAssistHotkey();
    m_chameleonModeController = new ChameleonModeController(this);
    QString chameleonRegistryError;
    if (!m_chameleonModeController->initialize(QStringLiteral(":/chameleon/theme_registry.json"), &chameleonRegistryError)
        && !chameleonRegistryError.trimmed().isEmpty())
    {
        logWarning(kChameleonModeCategory, chameleonRegistryError);
    }
    connect(m_chameleonModeController,
            &ChameleonModeController::activePackChanged,
            this,
            [this](const ChameleonThemePack &pack) { applyChameleonPack(pack); });
    applyChameleonPack(m_chameleonModeController->activePack());
    buildSettingsDialog();
    connectSessionState();
    QTimer::singleShot(0, this, &MainWindow::applyNativeWindowChrome);
}

MainWindow::~MainWindow()
{
    m_isDestroying = true;
    QObject::disconnect(&AppLogger::instance(),
                        &AppLogger::entryAdded,
                        this,
                        &MainWindow::appendLogEntry);
    if (m_questAssistController != nullptr)
    {
        m_questAssistController->beginShutdown();
    }
    unregisterQuestAssistGlobalHotkey();
}

void MainWindow::applySettings(const AppSettings &settings)
{
    m_appliedSettings = settings;
    syncAudioInputModeButtons();
    if (m_storyBriefService != nullptr)
    {
        const QString storyBriefApiKey = !settings.openAiRefineApiKey.trimmed().isEmpty()
            ? settings.openAiRefineApiKey.trimmed()
            : settings.openAiApiKey.trimmed();
        m_storyBriefService->setApiKey(storyBriefApiKey);
        m_storyBriefService->setModel(settings.translationModel);
    }
    if (m_questHelpService != nullptr)
    {
        const QString questHelpApiKey = !settings.openAiRefineApiKey.trimmed().isEmpty()
            ? settings.openAiRefineApiKey.trimmed()
            : settings.openAiApiKey.trimmed();
        m_questHelpService->setApiKey(questHelpApiKey);
        m_questHelpService->setModel(settings.translationModel);
    }
    if (m_gamePacksView != nullptr)
    {
        const QString packApiKey = !settings.openAiRefineApiKey.trimmed().isEmpty()
            ? settings.openAiRefineApiKey.trimmed()
            : settings.openAiApiKey.trimmed();
        m_gamePacksView->setApiKey(packApiKey);
        m_gamePacksView->setModel(settings.translationModel);
    }
    const QString resolvedThemeId = OverlayThemeManager::presetForId(settings.overlayThemeId).id;
    const QString normalizedSizePresetId = settings.overlaySizePreset.trimmed().toCaseFolded();
    const QString resolvedSizePresetId = OverlayThemeManager::builtInSizePresetIds().contains(normalizedSizePresetId)
        ? normalizedSizePresetId
        : OverlayThemeManager::defaultSizePresetId();
    if (m_overlayThemeCombo != nullptr)
    {
        const QSignalBlocker blocker(m_overlayThemeCombo);
        m_overlayThemeCombo->setCurrentIndex(qMax(0, m_overlayThemeCombo->findData(resolvedThemeId)));
    }
    if (m_overlaySizeCombo != nullptr)
    {
        const QSignalBlocker blocker(m_overlaySizeCombo);
        m_overlaySizeCombo->setCurrentIndex(qMax(0, m_overlaySizeCombo->findData(resolvedSizePresetId)));
    }
    if (m_visualTextCheckBox != nullptr)
    {
        const QSignalBlocker blocker(m_visualTextCheckBox);
        m_visualTextCheckBox->setChecked(settings.visualTextEnabled);
    }
    if (m_overlayWidgetsBetaCheckBox != nullptr)
    {
        const QSignalBlocker blocker(m_overlayWidgetsBetaCheckBox);
        m_overlayWidgetsBetaCheckBox->setChecked(settings.overlayWidgetsBetaEnabled);
    }
    if (m_overlayWidgetsBetaSubtitleCheckBox != nullptr)
    {
        const QSignalBlocker blocker(m_overlayWidgetsBetaSubtitleCheckBox);
        m_overlayWidgetsBetaSubtitleCheckBox->setChecked(settings.overlayWidgetsBetaSubtitleEnabled);
    }
    if (m_overlayWidgetsBetaFeedMiniCheckBox != nullptr)
    {
        const QSignalBlocker blocker(m_overlayWidgetsBetaFeedMiniCheckBox);
        m_overlayWidgetsBetaFeedMiniCheckBox->setChecked(settings.overlayWidgetsBetaFeedMiniEnabled);
    }
    if (m_overlayWidgetsBetaQuestAssistCheckBox != nullptr)
    {
        const QSignalBlocker blocker(m_overlayWidgetsBetaQuestAssistCheckBox);
        m_overlayWidgetsBetaQuestAssistCheckBox->setChecked(settings.overlayWidgetsBetaQuestAssistEnabled);
    }
    updateSettingsPreview();
    clearEmbeddedQuestCard();
    refreshUiState();
    if (backendTranslationFeedUiEnabled() && m_sessionState != nullptr)
    {
        handleTranslationFeedSnapshotChanged(m_sessionState->translationFeedSnapshot());
    }
    updateHistoryView();
}

AppSettings MainWindow::currentSettings() const
{
    AppSettings settings = m_appliedSettings;
    settings.overlayThemeId = currentOverlayThemeId();
    settings.overlaySizePreset = currentOverlaySizeId();
    settings.overlayFontSize = OverlayThemeManager::resolvedOverlayFontSize(settings);
    settings.overlayWidth = OverlayThemeManager::resolvedOverlayWidth(settings);
    if (m_visualTextCheckBox != nullptr)
    {
        settings.visualTextEnabled = m_visualTextCheckBox->isChecked();
    }
    if (m_overlayWidgetsBetaCheckBox != nullptr)
    {
        settings.overlayWidgetsBetaEnabled = m_overlayWidgetsBetaCheckBox->isChecked();
    }
    if (m_overlayWidgetsBetaSubtitleCheckBox != nullptr)
    {
        settings.overlayWidgetsBetaSubtitleEnabled = m_overlayWidgetsBetaSubtitleCheckBox->isChecked();
    }
    if (m_overlayWidgetsBetaFeedMiniCheckBox != nullptr)
    {
        settings.overlayWidgetsBetaFeedMiniEnabled = m_overlayWidgetsBetaFeedMiniCheckBox->isChecked();
    }
    if (m_overlayWidgetsBetaQuestAssistCheckBox != nullptr)
    {
        settings.overlayWidgetsBetaQuestAssistEnabled = m_overlayWidgetsBetaQuestAssistCheckBox->isChecked();
    }
    return settings;
}

void MainWindow::setSelectedAudioInputMode(const AudioInputMode mode, const bool emitChanged)
{
    const bool changed = m_appliedSettings.audioInputMode != mode;
    m_appliedSettings.audioInputMode = mode;
    syncAudioInputModeButtons();
    refreshUiState();
    if (emitChanged && changed)
    {
        emitSettingsChanged();
    }
}

void MainWindow::syncAudioInputModeButtons()
{
    if (m_gameModeButton != nullptr)
    {
        m_gameModeButton->setChecked(m_appliedSettings.audioInputMode == AudioInputMode::GameMode);
    }
    if (m_generalModeButton != nullptr)
    {
        m_generalModeButton->setChecked(m_appliedSettings.audioInputMode == AudioInputMode::GeneralMode);
    }
}

void MainWindow::beginStartupLoginFlow()
{
    if (liveGameAuthBypassEnabled())
    {
        logInfo(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_DEV_ONLY_ENABLED"));
        completeLogin(localDevBypassEmail(), localDevBypassToken());
        return;
    }

    m_authenticated = false;
    m_authenticatedEmail.clear();
    m_authenticatedIdToken.clear();
    hide();
    if (m_authClient == nullptr)
    {
        openLoginDialog();
        return;
    }

    m_sessionRestorePending = true;
    m_authClient->restoreSession();
}

void MainWindow::appendLogEntry(const LogEntry &entry)
{
    Q_UNUSED(entry)
}

void MainWindow::applyNativeWindowChrome()
{
    livegame::ui::applyModernWindowsChrome(this);
#if defined(Q_OS_WIN)
    if (!kUseCustomFramelessChrome)
    {
        const HWND hwnd = reinterpret_cast<HWND>(winId());
        if (hwnd != nullptr)
        {
            LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
            style &= ~LONG_PTR(WS_POPUP);
            style |= LONG_PTR(WS_OVERLAPPEDWINDOW);
            SetWindowLongPtr(hwnd, GWL_STYLE, style);
            SetWindowPos(hwnd,
                         nullptr,
                         0,
                         0,
                         0,
                         0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
#endif
}

void MainWindow::updateModernChromeState()
{
    if (m_modernChrome != nullptr)
    {
        m_modernChrome->setMaximized(isMaximized());
        m_modernChrome->setVisible(kUseCustomFramelessChrome);
    }

    if (m_chromeRootLayout != nullptr)
    {
        const int safeMargin = kUseCustomFramelessChrome && isMaximized()
            ? qMax(kMaximizedSafeMarginDip, qRound(kMaximizedSafeMarginDip * devicePixelRatioF()))
            : 0;
        m_chromeRootLayout->setContentsMargins(safeMargin, safeMargin, safeMargin, safeMargin);
    }
}

void MainWindow::toggleMaximizedState()
{
    if (isMaximized())
    {
        showNormal();
    }
    else
    {
        showMaximized();
    }
    updateModernChromeState();
    applyNativeWindowChrome();
}

void MainWindow::buildUi()
{
    auto *root = new ChameleonBackdropWidget(this);
    root->setObjectName(QStringLiteral("windowRoot"));
    root->setLayoutDirection(Qt::LeftToRight);
    root->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    root->setMinimumSize(1180, 720);
    setCentralWidget(root);
    m_windowRoot = root;
    m_windowScrollArea = nullptr;

    auto *rootLayout = new QVBoxLayout(root);
    m_chromeRootLayout = rootLayout;
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    m_modernChrome = new livegame::ui::ModernWindowChrome(root);
    m_modernChrome->setVisible(kUseCustomFramelessChrome);
    rootLayout->addWidget(m_modernChrome, 0);
    connect(m_modernChrome, &livegame::ui::ModernWindowChrome::minimizeRequested, this, &MainWindow::showMinimized);
    connect(m_modernChrome, &livegame::ui::ModernWindowChrome::maximizeRestoreRequested, this, &MainWindow::toggleMaximizedState);
    connect(m_modernChrome, &livegame::ui::ModernWindowChrome::closeRequested, this, &MainWindow::close);

    auto *contentHost = new QWidget(root);
    contentHost->setObjectName(QStringLiteral("ModernChromeContentHost"));
    contentHost->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *contentLayout = new QVBoxLayout(contentHost);
    m_windowRootLayout = contentLayout;
    contentLayout->setContentsMargins(8, 8, 8, 8);
    contentLayout->setSpacing(0);
    rootLayout->addWidget(contentHost, 1);

    buildDesktopRoot(contentHost);

    m_questAssistShortcut = new QShortcut(QKeySequence(Qt::Key_F8), this);
    m_questAssistShortcut->setContext(Qt::ApplicationShortcut);
    m_questAssistShortcut->setAutoRepeat(false);
    m_questAssistShortcut->setEnabled(false);
    connect(m_questAssistShortcut, &QShortcut::activated, this, &MainWindow::toggleQuestAssistCard);

    m_questSheet = nullptr;
    m_aboutSheet = new LiveGameSlideOverSheet(root);
    m_aboutSheet->raise();

    logInfo(QStringLiteral("UI"),
            QStringLiteral("[LG_UI_WIRING] connect_primary_button objectName='%1' valid=%2 ptr=0x%3 visible=%4")
                .arg(m_primaryControlButton != nullptr ? m_primaryControlButton->objectName() : QStringLiteral("-"),
                     m_primaryControlButton != nullptr ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(reinterpret_cast<quintptr>(m_primaryControlButton), 16),
                     (m_primaryControlButton != nullptr && m_primaryControlButton->isVisible()) ? QStringLiteral("true") : QStringLiteral("false")));
    connect(m_primaryControlButton, &QPushButton::clicked, this, [this]() {
        noteWindowInteraction();
        if (m_sessionState != nullptr && m_sessionState->pipelineRequested())
        {
            logInfo(QStringLiteral("UI"),
                    QStringLiteral("[LG_UI_WIRING] stopRequested emitted button_objectName='%1' ptr=0x%2 pipelineRequested=true")
                        .arg(m_primaryControlButton != nullptr ? m_primaryControlButton->objectName() : QStringLiteral("-"),
                             QString::number(reinterpret_cast<quintptr>(m_primaryControlButton), 16)));
            emit stopRequested();
            return;
        }
        if (m_startInteractionPending)
        {
            return;
        }

        m_startInteractionPending = true;
        setButtonTextIfChanged(m_primaryControlButton, QStringLiteral("..."));
        setEnabledIfChanged(m_primaryControlButton, false);
        setLabelTextIfChanged(m_controlDetailLabel, QStringLiteral("Starting..."));
        QTimer::singleShot(0, this, [this]() {
            logInfo(QStringLiteral("UI"),
                    QStringLiteral("[LG_UI_WIRING] startRequested emitted button_objectName='%1' ptr=0x%2")
                        .arg(m_primaryControlButton != nullptr ? m_primaryControlButton->objectName() : QStringLiteral("-"),
                             QString::number(reinterpret_cast<quintptr>(m_primaryControlButton), 16)));
            emit startRequested();
        });
    });
    if (m_gameModeButton != nullptr)
    {
        connect(m_gameModeButton, &QPushButton::clicked, this, [this]() {
            setSelectedAudioInputMode(AudioInputMode::GameMode);
        });
    }
    if (m_generalModeButton != nullptr)
    {
        connect(m_generalModeButton, &QPushButton::clicked, this, [this]() {
            setSelectedAudioInputMode(AudioInputMode::GeneralMode);
        });
    }
    if (m_liveSectionButton != nullptr)
    {
        connect(m_liveSectionButton, &QPushButton::clicked, this, &MainWindow::openLiveSection);
    }
    if (m_storyBriefButton != nullptr)
    {
        connect(m_storyBriefButton, &QPushButton::clicked, this, &MainWindow::openStoryBriefDialog);
    }
    if (m_uiGuideButton != nullptr)
    {
        connect(m_uiGuideButton, &QPushButton::clicked, this, [this]() {
            openUiGuideSection();
        });
    }
    if (m_gamePacksButton != nullptr)
    {
        connect(m_gamePacksButton, &QPushButton::clicked, this, &MainWindow::openGamePacksSection);
    }
    if (m_characterLabButton != nullptr)
    {
        connect(m_characterLabButton, &QPushButton::clicked, this, &MainWindow::openCharacterLabSection);
    }
    if (m_questHelpButton != nullptr)
    {
        connect(m_questHelpButton, &QPushButton::clicked, this, [this]() {
            if (!m_isDestroying && m_questAssistController != nullptr)
            {
                m_questAssistController->toggleQuestAssist(QuestAssistController::Trigger::Button);
            }
        });
    }
    if (m_historyButton != nullptr)
    {
        connect(m_historyButton, &QPushButton::clicked, this, [this]() {
            if (m_historyCard != nullptr)
            {
                m_historyCard->setVisible(!m_historyCard->isVisible());
            }
        });
    }
    if (m_uiGuideAction != nullptr)
    {
        connect(m_uiGuideAction, &QAction::triggered, this, [this](bool) {
            openUiGuideSection();
        });
    }
    if (m_gamePacksAction != nullptr)
    {
        connect(m_gamePacksAction, &QAction::triggered, this, [this](bool) {
            openGamePacksSection();
        });
    }
    if (m_characterLabAction != nullptr)
    {
        connect(m_characterLabAction, &QAction::triggered, this, [this](bool) {
            openCharacterLabSection();
        });
    }
    if (m_storyBriefAction != nullptr)
    {
        connect(m_storyBriefAction, &QAction::triggered, this, [this](bool) {
            openStoryBriefDialog();
        });
    }
    if (m_questHelpAction != nullptr)
    {
        connect(m_questHelpAction, &QAction::triggered, this, [this](bool) {
            if (!m_isDestroying && m_questAssistController != nullptr)
            {
                m_questAssistController->toggleQuestAssist(QuestAssistController::Trigger::Button);
            }
        });
    }
    if (m_accountButton != nullptr)
    {
        connect(m_accountButton, &QPushButton::clicked, this, &MainWindow::openAccountDialog);
    }
    if (m_settingsButton != nullptr)
    {
        connect(m_settingsButton, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    }
    if (m_overlayControlButton != nullptr)
    {
        connect(m_overlayControlButton, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    }
    if (m_languageControlButton != nullptr)
    {
        m_languageControlButton->setToolTip(QStringLiteral("Current language route: %1").arg(currentTargetLanguage()));
        connect(m_languageControlButton, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    }
    if (m_subtitleControlButton != nullptr)
    {
        m_subtitleControlButton->setToolTip(QStringLiteral("Live subtitles use the existing translation pipeline."));
        connect(m_subtitleControlButton, &QPushButton::clicked, this, &MainWindow::openLiveSection);
    }
    if (m_volumeControlButton != nullptr)
    {
        m_volumeControlButton->setToolTip(QStringLiteral("Audio capture follows the selected LiveGame input mode."));
        connect(m_volumeControlButton, &QPushButton::clicked, this, &MainWindow::openSettingsDialog);
    }
    connect(m_aboutSheet, &LiveGameSlideOverSheet::retryRequested, this, &MainWindow::openStoryBriefDialog);

    updateHistoryView();
    refreshUiState();
}

QFrame *MainWindow::buildDesktopRoot(QWidget *root)
{
    m_historyCard = nullptr;
    m_contentIconFrame = nullptr;
    m_embeddedQuestCard = nullptr;
    m_embeddedQuestStatusLabel = nullptr;
    m_embeddedQuestObjectiveCaptionLabel = nullptr;
    m_embeddedQuestObjectiveValueLabel = nullptr;
    m_embeddedQuestExplanationCaptionLabel = nullptr;
    m_embeddedQuestExplanationValueLabel = nullptr;
    m_identityActionShelf = nullptr;
    m_heroSupportShelf = nullptr;
    m_heroStageFrame = nullptr;
    m_identityDisplayFrame = nullptr;
    m_contentIconLabel = nullptr;
    m_liveContentStack = nullptr;
    m_liveTranslationPage = nullptr;
    m_uiGuideView = nullptr;
    m_gamePacksView = nullptr;
    m_liveSectionButton = nullptr;
    m_uiGuideButton = nullptr;
    m_gamePacksButton = nullptr;
    m_characterLabButton = nullptr;
    m_toolsButton = nullptr;
    m_toolsMenu = nullptr;
    m_uiGuideAction = nullptr;
    m_gamePacksAction = nullptr;
    m_characterLabAction = nullptr;
    m_questHelpAction = nullptr;
    m_storyBriefAction = nullptr;
    m_workbenchSplitter = nullptr;
    m_historyViewport = nullptr;
    m_historyListLayout = nullptr;
    m_historyHintLabel = nullptr;
    m_subtitleStage = nullptr;
    m_currentTranslationLabel = nullptr;
    m_currentSourceLabel = nullptr;
    m_heroStateBadge = nullptr;
    m_brandCaptionLabel = nullptr;
    m_identityDisplayLayout = nullptr;
    m_identityActionButtonsLayout = nullptr;
    m_identityCardLayout = nullptr;
    m_identityColumnLayout = nullptr;
    m_mascotCaptionLabel = nullptr;
    m_questHelpButton = nullptr;
    m_uiGuideButton = nullptr;
    m_gamePacksButton = nullptr;
    m_nyraPanel = nullptr;
    m_engineStatusCard = nullptr;
    m_nyraMoodCard = nullptr;
    m_centerColumnWidget = nullptr;
    m_engineStatusLabel = nullptr;
    m_nyraTitleLabel = nullptr;
    m_nyraSubtitleLabel = nullptr;
    m_nyraMoodLabel = nullptr;
    m_nyraMoodTagsLabel = nullptr;
    m_nyraQuoteLabel = nullptr;
    m_controlModeChipLabel = nullptr;
    m_topListeningStatusLabel = nullptr;
    m_gameContextLineLabel = nullptr;
    m_gameLiveTimerLabel = nullptr;
    m_bottomLatencyLabel = nullptr;
    m_bottomQualityLabel = nullptr;
    m_bottomEngineLabel = nullptr;
    m_bottomSecondaryAiLabel = nullptr;
    m_bottomPrivacyLabel = nullptr;
    m_sttStatusLabel = nullptr;
    m_aiStatusLabel = nullptr;
    m_overlayStatusLabel = nullptr;
    m_languageControlButton = nullptr;
    m_subtitleControlButton = nullptr;
    m_volumeControlButton = nullptr;
    m_overlayControlButton = nullptr;
    m_historyButton = nullptr;
    m_audioMeterWidget = nullptr;
    m_audioStatusLabel = nullptr;
    m_minimizeButton = nullptr;
    m_closeButton = nullptr;
    m_accountButton = nullptr;
    m_settingsButton = nullptr;

    auto *workspace = buildDesktopWorkspace(root);
    logInfo(QStringLiteral("UI"),
            QStringLiteral("Native desktop UI constructed rootChildren=%1 oldActiveBuildersCalled=false")
                .arg(root != nullptr ? root->children().size() : 0));
    logInfo(QStringLiteral("UI"),
            QStringLiteral("[LG_UI_WIRING] active_ui_path=buildUi->buildDesktopRoot->buildDesktopWorkspace setCentralWidget=windowRoot central_widget='%1' root='%2' old_builders_active=false primary_button_valid=%3 primary_button_objectName='%4' primary_button_ptr=0x%5")
                .arg(centralWidget() != nullptr ? centralWidget()->objectName() : QStringLiteral("-"),
                     workspace != nullptr ? workspace->objectName() : QStringLiteral("-"),
                     m_primaryControlButton != nullptr ? QStringLiteral("true") : QStringLiteral("false"),
                     m_primaryControlButton != nullptr ? m_primaryControlButton->objectName() : QStringLiteral("-"),
                     QString::number(reinterpret_cast<quintptr>(m_primaryControlButton), 16)));
    return workspace;
}

QFrame *MainWindow::buildDesktopWorkspace(QWidget *root)
{
    auto *workspace = makeLiveGamePanel(QStringLiteral("livegameRoot"), SurfaceRole::Canvas);
    workspace->setProperty("visibleDesktopRoot", true);
    workspace->setProperty("nativeDesktopWorkspace", true);
    workspace->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    if (m_windowRootLayout != nullptr)
    {
        m_windowRootLayout->addWidget(workspace, 1);
    }

    auto *outerLayout = new QVBoxLayout(workspace);
    outerLayout->setContentsMargins(16, 16, 16, 12);

    outerLayout->setSpacing(16);
    auto *topHeader = makeLiveGamePanel(QStringLiteral("liveGameTopBanner"), SurfaceRole::AppBar);
    topHeader->setParent(workspace);
    topHeader->setMinimumHeight(72);
    topHeader->setMaximumHeight(72);
    auto *topHeaderLayout = new QHBoxLayout(topHeader);
    topHeaderLayout->setContentsMargins(24, 10, 24, 10);
    topHeaderLayout->setSpacing(16);
    auto *appMark = makeAssetLabel(QStringLiteral("appBarLogo"),
                                   QStringLiteral("brand/livegame_mark.svg"),
                                   QSize(34, 34),
                                   topHeader);
    topHeaderLayout->addWidget(appMark, 0, Qt::AlignVCenter);
    auto *bannerTitle = new QLabel(QStringLiteral("LiveGame"), topHeader);
    bannerTitle->setObjectName(QStringLiteral("appBarTitle"));
    bannerTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    topHeaderLayout->addWidget(bannerTitle, 0, Qt::AlignVCenter);
    topHeaderLayout->addStretch(1);
    auto *listeningPill = new ListeningPillWidget(&m_topListeningStatusLabel, topHeader);
    topHeaderLayout->addWidget(listeningPill, 0, Qt::AlignCenter);
    topHeaderLayout->addStretch(1);
    auto *bannerSeal = new QLabel(QStringLiteral("Native desktop companion"), topHeader);
    bannerSeal->setObjectName(QStringLiteral("appBarCaption"));
    bannerSeal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    topHeaderLayout->addWidget(bannerSeal, 0, Qt::AlignVCenter);
    outerLayout->addWidget(topHeader, 0);
    auto *workbenchRow = new QWidget(workspace);
    workbenchRow->setObjectName(QStringLiteral("NativeWorkbenchRow"));
    workbenchRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *layout = new QHBoxLayout(workbenchRow);
    m_bodyLayout = layout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *leftRail = buildLeftControlRail(workspace);
    auto *centerHub = buildGameAssistHub(workspace);
    auto *rightFeed = buildPersistentTranslationFeed(workspace);
    auto *splitter = new QSplitter(Qt::Horizontal, workspace);
    splitter->setObjectName(QStringLiteral("NativeWorkbenchSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->setOpaqueResize(true);
    splitter->setHandleWidth(14);
    splitter->addWidget(leftRail);
    splitter->addWidget(centerHub);
    splitter->addWidget(rightFeed);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 8);
    splitter->setStretchFactor(2, 2);
    splitter->setSizes({292, 688, 332});
    m_workbenchSplitter = splitter;
    layout->addWidget(splitter, 1);
    outerLayout->addWidget(workbenchRow, 1);

    auto *footer = makeLiveGamePanel(QStringLiteral("statusStrip"), SurfaceRole::Footer);
    footer->setParent(workspace);
    footer->setObjectName(QStringLiteral("statusStrip"));
    footer->setMinimumHeight(36);
    footer->setMaximumHeight(40);
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(20, 4, 20, 4);
    footerLayout->setSpacing(14);
    const auto makeFooterLabel = [footer](const QString &objectName) {
        auto *label = new QLabel(QStringLiteral("-"), footer);
        label->setObjectName(objectName);
        label->setProperty("footerStatusText", true);
        label->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
        return label;
    };
    m_bottomLatencyLabel = makeFooterLabel(QStringLiteral("bottomLatencyLabel"));
    m_bottomQualityLabel = makeFooterLabel(QStringLiteral("bottomQualityLabel"));
    m_bottomEngineLabel = makeFooterLabel(QStringLiteral("bottomEngineLabel"));
    m_bottomSecondaryAiLabel = makeFooterLabel(QStringLiteral("bottomSecondaryAiLabel"));
    m_bottomPrivacyLabel = makeFooterLabel(QStringLiteral("bottomPrivacyLabel"));
    footerLayout->addWidget(m_bottomLatencyLabel, 0);
    footerLayout->addWidget(m_bottomQualityLabel, 0);
    footerLayout->addWidget(m_bottomEngineLabel, 0);
    footerLayout->addWidget(m_bottomSecondaryAiLabel, 0);
    footerLayout->addStretch(1);
    footerLayout->addWidget(m_bottomPrivacyLabel, 0);
    outerLayout->addWidget(footer, 0);

    Q_UNUSED(root)
    return workspace;
}

QFrame *MainWindow::buildLeftControlRail(QWidget *parent)
{
    auto *rail = makeLiveGamePanel(QStringLiteral("leftRail"), SurfaceRole::Rail);
    m_controlCard = rail;
    rail->setProperty("nativeDesktopColumn", true);
    rail->setProperty("desktopSurfaceRole", QStringLiteral("controlRail"));
    rail->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    rail->setMinimumWidth(280);
    rail->setMaximumWidth(312);

    auto *layout = new QVBoxLayout(rail);
    layout->setContentsMargins(20, 20, 20, 18);
    layout->setSpacing(12);

    auto *brandBanner = new QFrame(rail);
    brandBanner->setObjectName(QStringLiteral("nativeBrandBanner"));
    auto *statusPanel = new QFrame(rail);
    statusPanel->setObjectName(QStringLiteral("nyraCompanionPanel"));
    statusPanel->setMinimumHeight(166);
    statusPanel->setMaximumHeight(196);
    auto *statusLayout = new QVBoxLayout(statusPanel);
    statusLayout->setContentsMargins(16, 14, 16, 14);
    statusLayout->setSpacing(9);
    auto *statusHeader = new QHBoxLayout;
    statusHeader->setContentsMargins(0, 0, 0, 0);
    statusHeader->setSpacing(12);
    auto *portrait = makeAssetLabel(QStringLiteral("nyraPortrait"),
                                    QStringLiteral("brand/nyra_mark.svg"),
                                    QSize(58, 58),
                                    statusPanel);
    statusHeader->addWidget(portrait, 0, Qt::AlignVCenter);
    auto *nyraText = new QVBoxLayout;
    nyraText->setContentsMargins(0, 0, 0, 0);
    nyraText->setSpacing(4);
    m_nyraTitleLabel = new QLabel(QStringLiteral("Nyra"), statusPanel);
    m_nyraTitleLabel->setObjectName(QStringLiteral("nativePanelTitle"));
    nyraText->addWidget(m_nyraTitleLabel);
    m_nyraMoodLabel = new QLabel(QStringLiteral("Ready"), statusPanel);
    m_nyraMoodLabel->setObjectName(QStringLiteral("statusChip"));
    m_nyraMoodLabel->setProperty("nativeStatusRole", QStringLiteral("context"));
    nyraText->addWidget(m_nyraMoodLabel, 0, Qt::AlignLeft);
    statusHeader->addLayout(nyraText, 1);
    statusLayout->addLayout(statusHeader);

    m_nyraMoodTagsLabel = new QLabel(QStringLiteral("Idle - Ready - Focused"), statusPanel);
    m_nyraMoodTagsLabel->setObjectName(QStringLiteral("nativeMutedLine"));
    m_nyraMoodTagsLabel->setWordWrap(true);
    m_nyraMoodTagsLabel->setMaximumHeight(38);
    statusLayout->addWidget(m_nyraMoodTagsLabel);

    brandBanner->setMinimumHeight(72);
    brandBanner->setMaximumHeight(78);
    auto *brandBannerLayout = new QHBoxLayout(brandBanner);
    brandBannerLayout->setContentsMargins(16, 10, 16, 12);
    brandBannerLayout->setSpacing(12);
    auto *brandIcon = makeAssetLabel(QStringLiteral("nativeBrandIcon"),
                                     QStringLiteral("brand/livegame_mark.svg"),
                                     QSize(48, 48),
                                     brandBanner);
    brandBannerLayout->addWidget(brandIcon, 0, Qt::AlignVCenter);
    auto *brandText = new QVBoxLayout;
    brandText->setContentsMargins(0, 0, 0, 0);
    brandText->setSpacing(2);
    m_brandWordmarkLabel = new QLabel(QStringLiteral("LiveGame"), brandBanner);
    m_brandWordmarkLabel->setObjectName(QStringLiteral("nativeBrandTitle"));
    m_brandWordmarkLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    brandText->addWidget(m_brandWordmarkLabel);
    m_brandCaptionLabel = new QLabel(QStringLiteral("Desktop companion"), brandBanner);
    m_brandCaptionLabel->setObjectName(QStringLiteral("nativeBrandCaption"));
    m_brandCaptionLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_brandCaptionLabel->setWordWrap(false);
    m_brandCaptionLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    brandText->addWidget(m_brandCaptionLabel);
    brandBannerLayout->addLayout(brandText, 1);
    layout->addWidget(brandBanner);

    m_contextStateBadge = makePill(QStringLiteral("Idle"));
    m_contextStateBadge->setParent(statusPanel);
    m_contextStateBadge->setObjectName(QStringLiteral("statusChip"));
    m_contextStateBadge->setProperty("nativeStatusRole", QStringLiteral("content"));
    m_contextStateBadge->setMinimumHeight(26);
    m_contextStateBadge->setMaximumHeight(30);
    statusLayout->addWidget(m_contextStateBadge);

    m_audioMeterWidget = new LiveGameAudioMeterWidget(statusPanel);
    m_audioMeterWidget->setObjectName(QStringLiteral("NativeActivityBar"));
    m_audioMeterWidget->setProperty("nativeWarmActivity", true);
    m_audioMeterWidget->setMinimumSize(0, 30);
    m_audioMeterWidget->setMaximumHeight(30);
    m_audioMeterWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    statusLayout->addWidget(m_audioMeterWidget, 0);
    layout->addWidget(statusPanel, 0);

    m_controlTitleLabel = new QLabel(QStringLiteral("Live Translation"), rail);
    m_controlTitleLabel->setObjectName(QStringLiteral("nativePanelTitle"));
    layout->addWidget(m_controlTitleLabel);
    m_controlDetailLabel = new QLabel(QStringLiteral("Choose a capture mode, then start."), rail);
    m_controlDetailLabel->setObjectName(QStringLiteral("nativeControlDetail"));
    m_controlDetailLabel->setWordWrap(true);
    layout->addWidget(m_controlDetailLabel);

    m_primaryControlButton = makeLiveGameButton(QStringLiteral("primaryStartButton"),
                                               QStringLiteral("START"),
                                               ButtonRole::Primary,
                                               rail);
    applyOfficialIcon(m_primaryControlButton, QStringLiteral("icons/play.svg"), QSize(20, 20));
    m_primaryControlButton->setObjectName(QStringLiteral("primaryStartButton"));
    m_primaryControlButton->setProperty("mode", QStringLiteral("start"));
    m_primaryControlButton->setProperty("nativePrimaryControl", true);
    m_primaryControlButton->setMinimumHeight(52);
    m_primaryControlButton->setMaximumHeight(58);
    m_primaryControlButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(m_primaryControlButton);

    m_audioModeSelectorFrame = new QFrame(rail);
    m_audioModeSelectorFrame->setObjectName(QStringLiteral("NativeControlStrip"));
    auto *modeLayout = new QHBoxLayout(m_audioModeSelectorFrame);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(9);
    const auto makeModeButton = [rail](const QString &objectName, const QString &text) {
        auto *button = makeLiveGameButton(QStringLiteral("modeButton"), text, ButtonRole::Segment, rail);
        button->setObjectName(QStringLiteral("modeButton"));
        button->setProperty("nativeModeRole", objectName);
        button->setCheckable(true);
        button->setMinimumHeight(36);
        button->setMaximumHeight(40);
        return button;
    };
    m_gameModeButton = makeModeButton(QStringLiteral("gameModeButton"), QStringLiteral("Game Mode"));
    m_generalModeButton = makeModeButton(QStringLiteral("generalModeButton"), QStringLiteral("General Mode"));
    applyOfficialIcon(m_gameModeButton, QStringLiteral("icons/game_mode.svg"));
    applyOfficialIcon(m_generalModeButton, QStringLiteral("icons/general_mode.svg"));
    modeLayout->addWidget(m_gameModeButton);
    modeLayout->addWidget(m_generalModeButton);
    layout->addWidget(m_audioModeSelectorFrame);

    m_languageControlButton = nullptr;
    m_subtitleControlButton = nullptr;
    m_volumeControlButton = nullptr;
    m_overlayControlButton = nullptr;

    auto *shortcutFrame = new QFrame(rail);
    shortcutFrame->setObjectName(QStringLiteral("shortcutKeycapStrip"));
    auto *shortcutLayout = new QHBoxLayout(shortcutFrame);
    shortcutLayout->setContentsMargins(0, 0, 0, 0);
    shortcutLayout->setSpacing(8);
    const auto makeShortcutKeycap = [rail](const QString &text) {
        auto *label = new QLabel(text, rail);
        label->setObjectName(QStringLiteral("shortcutKeycap"));
        label->setAlignment(Qt::AlignCenter);
        label->setMinimumHeight(28);
        return label;
    };
    shortcutLayout->addWidget(makeShortcutKeycap(QStringLiteral("F1 OVL")));
    shortcutLayout->addWidget(makeShortcutKeycap(QStringLiteral("F2 TR")));
    shortcutLayout->addWidget(makeShortcutKeycap(QStringLiteral("F8 Quest")));
    layout->addWidget(shortcutFrame);

    auto *healthGrid = new QGridLayout;
    healthGrid->setContentsMargins(0, 0, 0, 0);
    healthGrid->setHorizontalSpacing(7);
    healthGrid->setVerticalSpacing(7);
    const auto makeHealthLabel = [rail](const QString &objectName, const QString &text) {
        auto *label = new QLabel(text, rail);
        label->setObjectName(objectName);
        label->setProperty("nativeHealth", true);
        label->setAlignment(Qt::AlignCenter);
        label->setMinimumHeight(32);
        return label;
    };
    m_audioStatusLabel = makeHealthLabel(QStringLiteral("audioStatusLabel"), QStringLiteral("AUDIO Idle"));
    m_aiStatusLabel = makeHealthLabel(QStringLiteral("aiStatusLabel"), QStringLiteral("AI Idle"));
    m_overlayStatusLabel = makeHealthLabel(QStringLiteral("overlayStatusLabel"), QStringLiteral("OVL Ready"));
    m_sttStatusLabel = makeHealthLabel(QStringLiteral("sttStatusLabel"), QStringLiteral("STT Idle"));
    m_audioStatusLabel->setObjectName(QStringLiteral("statusChip"));
    m_audioStatusLabel->setProperty("nativeStatusRole", QStringLiteral("audio"));
    m_aiStatusLabel->setObjectName(QStringLiteral("statusChip"));
    m_aiStatusLabel->setProperty("nativeStatusRole", QStringLiteral("translation"));
    m_overlayStatusLabel->setObjectName(QStringLiteral("statusChip"));
    m_overlayStatusLabel->setProperty("nativeStatusRole", QStringLiteral("overlay"));
    m_sttStatusLabel->setObjectName(QStringLiteral("statusChip"));
    m_sttStatusLabel->setProperty("nativeStatusRole", QStringLiteral("context"));
    healthGrid->addWidget(m_audioStatusLabel, 0, 0);
    healthGrid->addWidget(m_aiStatusLabel, 0, 1);
    healthGrid->addWidget(m_overlayStatusLabel, 1, 0);
    healthGrid->addWidget(m_sttStatusLabel, 1, 1);
    layout->addLayout(healthGrid);

    layout->addStretch(1);

    auto *bottomRow = new QHBoxLayout;
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(12);
    m_accountButton = makeLiveGameButton(QStringLiteral("accountButton"),
                                        QStringLiteral("Account"),
                                        ButtonRole::Secondary,
                                        rail);
    applyOfficialIcon(m_accountButton, QStringLiteral("icons/account.svg"));
    m_accountButton->setObjectName(QStringLiteral("accountButton"));
    m_accountButton->setProperty("nativeFooterRole", QStringLiteral("accountButton"));
    m_accountButton->setProperty("headerAction", true);
    m_settingsButton = makeLiveGameButton(QStringLiteral("settingsButton"),
                                         QStringLiteral("Settings"),
                                         ButtonRole::Secondary,
                                         rail);
    applyOfficialIcon(m_settingsButton, QStringLiteral("icons/settings.svg"));
    m_settingsButton->setObjectName(QStringLiteral("settingsButton"));
    m_settingsButton->setProperty("nativeFooterRole", QStringLiteral("settingsButton"));
    m_settingsButton->setProperty("headerAction", true);
    bottomRow->addWidget(m_accountButton);
    bottomRow->addWidget(m_settingsButton);
    layout->addLayout(bottomRow);

    Q_UNUSED(parent)
    return rail;
}

QFrame *MainWindow::buildGameAssistHub(QWidget *parent)
{
    auto *stackPanel = makeLiveGamePanel(QStringLiteral("centerPanel"), SurfaceRole::Workspace);
    m_liveCard = stackPanel;
    stackPanel->setProperty("nativeDesktopColumn", true);
    stackPanel->setProperty("desktopSurfaceRole", QStringLiteral("commandHub"));
    stackPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    stackPanel->setMinimumWidth(500);

    auto *outerLayout = new QVBoxLayout(stackPanel);
    m_liveCardLayout = outerLayout;
    outerLayout->setContentsMargins(24, 24, 24, 24);
    outerLayout->setSpacing(16);

    auto *hubHeader = new QHBoxLayout;
    hubHeader->setContentsMargins(0, 0, 0, 0);
    hubHeader->setSpacing(10);
    auto *hubTitle = new QLabel(QStringLiteral("Command Hub"), stackPanel);
    hubTitle->setObjectName(QStringLiteral("nativePanelTitle"));
    hubHeader->addWidget(hubTitle, 0, Qt::AlignVCenter);
    hubHeader->addStretch(1);
    m_heroStateBadge = makePill(QStringLiteral("Ready"));
    m_heroStateBadge->setParent(stackPanel);
    m_heroStateBadge->setObjectName(QStringLiteral("statusChip"));
    m_heroStateBadge->setProperty("nativeStatusRole", QStringLiteral("context"));
    hubHeader->addWidget(m_heroStateBadge, 0, Qt::AlignVCenter);
    outerLayout->addLayout(hubHeader);

    outerLayout->addWidget(buildQuickToolsRow(stackPanel), 0);

    m_liveContentStack = new QStackedWidget(stackPanel);
    m_liveContentStack->setObjectName(QStringLiteral("liveContentStack"));
    m_liveContentStack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto *assistPage = new QWidget(m_liveContentStack);
    assistPage->setObjectName(QStringLiteral("nativeAssistPage"));
    auto *layout = new QVBoxLayout(assistPage);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(14);

    auto *gameCard = makeLiveGamePanel(QStringLiteral("liveGameSessionCard"), SurfaceRole::Elevated);
    gameCard->setParent(assistPage);
    gameCard->setObjectName(QStringLiteral("liveGameSessionCard"));
    gameCard->setProperty("desktopSurfaceRole", QStringLiteral("activeContext"));
    gameCard->setMinimumHeight(112);
    gameCard->setMaximumHeight(136);
    auto *gameLayout = new QHBoxLayout(gameCard);
    gameLayout->setContentsMargins(22, 17, 22, 17);
    gameLayout->setSpacing(18);

    m_contentIconFrame = new QFrame(gameCard);
    m_contentIconFrame->setObjectName(QStringLiteral("nativeGameIconFrame"));
    m_contentIconFrame->setFixedSize(104, 72);
    auto *iconLayout = new QVBoxLayout(m_contentIconFrame);
    iconLayout->setContentsMargins(4, 4, 4, 4);
    m_contentIconLabel = new QLabel(m_contentIconFrame);
    m_contentIconLabel->setObjectName(QStringLiteral("contentIconLabel"));
    m_contentIconLabel->setPixmap(officialIcon(QStringLiteral("icons/game_mode.svg")).pixmap(QSize(34, 34)));

    m_gameLiveTimerLabel = new QLabel(QStringLiteral("Overlay Ready"), gameCard);
    m_gameLiveTimerLabel->setObjectName(QStringLiteral("statusChip"));
    m_gameLiveTimerLabel->setProperty("nativeStatusRole", QStringLiteral("overlay"));
    gameLayout->addWidget(m_gameLiveTimerLabel, 0, Qt::AlignVCenter);
    m_contentIconLabel->setAlignment(Qt::AlignCenter);
    iconLayout->addWidget(m_contentIconLabel, 1);
    gameLayout->addWidget(m_contentIconFrame, 0, Qt::AlignTop);

    auto *gameText = new QVBoxLayout;
    gameText->setContentsMargins(0, 0, 0, 0);
    gameText->setSpacing(8);
    auto *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(12);
    m_contentTitleLabel = new QLabel(QStringLiteral("No active game detected"), gameCard);
    m_contentTitleLabel->setObjectName(QStringLiteral("nativeGameTitle"));
    m_contentTitleLabel->setWordWrap(false);
    titleRow->addWidget(m_contentTitleLabel, 1);
    m_contextTypeBadge = makePill(QStringLiteral("-"));
    m_contextTypeBadge->setParent(gameCard);
    m_contextTypeBadge->setObjectName(QStringLiteral("statusChip"));
    m_contextTypeBadge->setProperty("nativeStatusRole", QStringLiteral("content"));
    m_contextTypeBadge->setProperty("storybookRole", QStringLiteral("statusChip"));
    titleRow->addWidget(m_contextTypeBadge, 0, Qt::AlignTop);
    gameText->addLayout(titleRow);
    m_contentSubtitleLabel = new QLabel(QStringLiteral("-"), gameCard);
    m_contentSubtitleLabel->setObjectName(QStringLiteral("nativeGameSubtitle"));
    m_contentSubtitleLabel->setWordWrap(true);
    gameText->addWidget(m_contentSubtitleLabel);
    gameLayout->addLayout(gameText, 1);
    layout->addWidget(gameCard, 0);

    auto *contextCard = makeLiveGamePanel(QStringLiteral("currentContextCard"), SurfaceRole::Context);
    contextCard->setParent(assistPage);
    contextCard->setMinimumHeight(84);
    contextCard->setMaximumHeight(112);
    auto *contextLayout = new QVBoxLayout(contextCard);
    contextLayout->setContentsMargins(20, 14, 20, 14);
    contextLayout->setSpacing(6);
    auto *contextTitle = new QLabel(QStringLiteral("Current Context"), contextCard);
    contextTitle->setObjectName(QStringLiteral("currentContextTitle"));
    contextLayout->addWidget(contextTitle);
    m_gameContextLineLabel = new QLabel(QStringLiteral("LiveGame is ready to translate game audio."), contextCard);
    m_gameContextLineLabel->setObjectName(QStringLiteral("currentContextBody"));
    m_gameContextLineLabel->setWordWrap(true);
    contextLayout->addWidget(m_gameContextLineLabel, 1);
    layout->addWidget(contextCard, 0);

    m_subtitleStage = new LiveGameSubtitleStage(assistPage);
    m_subtitleStage->setObjectName(QStringLiteral("floatingSubtitleStage"));
    m_subtitleStage->setMinimumHeight(300);
    m_subtitleStage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_currentTranslationLabel = m_subtitleStage->translationLabel();
    m_currentSourceLabel = m_subtitleStage->sourceLabel();
    layout->addWidget(m_subtitleStage, 1);

    m_liveContentStack->addWidget(assistPage);
    m_uiGuideView = new UiGuideView(m_liveContentStack);
    m_liveContentStack->addWidget(m_uiGuideView);
    m_gamePacksView = new GamePacksView(m_liveContentStack);
    m_liveContentStack->addWidget(m_gamePacksView);
    m_characterLabView = new CharacterLabView(m_liveContentStack);
    m_liveContentStack->addWidget(m_characterLabView);
    m_liveContentStack->setCurrentIndex(0);
    outerLayout->addWidget(m_liveContentStack, 1);

    Q_UNUSED(parent)
    return stackPanel;
}

QFrame *MainWindow::buildQuickToolsRow(QWidget *parent)
{
    auto *toolsPanel = new QFrame(parent);
    toolsPanel->setObjectName(QStringLiteral("toolButtonRow"));
    toolsPanel->setProperty("desktopSurfaceRole", QStringLiteral("toolNavigation"));
    toolsPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *layout = new QGridLayout(toolsPanel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setHorizontalSpacing(8);
    layout->setVerticalSpacing(8);

    const auto makeToolButton = [toolsPanel](const QString &objectName, const QString &text) {
        auto *button = makeLiveGameButton(QStringLiteral("toolTabButton"),
                                         text,
                                         ButtonRole::Tab,
                                         toolsPanel);
        button->setObjectName(QStringLiteral("toolTabButton"));
        button->setProperty("nativeToolRole", objectName);
        button->setProperty("nativeQuickTool", true);
        button->setMinimumHeight(38);
        button->setMaximumHeight(42);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        return button;
    };

    m_questHelpButton = makeToolButton(QStringLiteral("questHelpButton"),
                                       QStringLiteral("Quest Guide"));
    applyOfficialIcon(m_questHelpButton, QStringLiteral("icons/quest_guide.svg"));
    m_uiGuideButton = makeToolButton(QStringLiteral("uiGuideButton"),
                                     QStringLiteral("UI Guide"));
    applyOfficialIcon(m_uiGuideButton, QStringLiteral("icons/ui_guide.svg"));
    m_uiGuideButton->setCheckable(true);
    m_gamePacksButton = makeToolButton(QStringLiteral("gamePacksButton"),
                                       QStringLiteral("Game Pedia"));
    applyOfficialIcon(m_gamePacksButton, QStringLiteral("icons/pedia.svg"));
    m_gamePacksButton->setCheckable(true);
    m_characterLabButton = makeToolButton(QStringLiteral("characterLabButton"),
                                          QStringLiteral("Character Guide"));
    applyOfficialIcon(m_characterLabButton, QStringLiteral("icons/character.svg"));
    m_characterLabButton->setCheckable(true);
    m_storyBriefButton = makeToolButton(QStringLiteral("storyBriefButton"),
                                        QStringLiteral("World Info"));
    applyOfficialIcon(m_storyBriefButton, QStringLiteral("icons/world_info.svg"));

    layout->addWidget(m_questHelpButton, 0, 0);
    layout->addWidget(m_uiGuideButton, 0, 1);
    layout->addWidget(m_gamePacksButton, 0, 2);
    layout->addWidget(m_characterLabButton, 1, 0, 1, 2);
    layout->addWidget(m_storyBriefButton, 1, 2);
    layout->setColumnStretch(0, 1);
    layout->setColumnStretch(1, 1);
    layout->setColumnStretch(2, 1);

    Q_UNUSED(parent)
    return toolsPanel;
}

QFrame *MainWindow::buildPersistentTranslationFeed(QWidget *parent)
{
    auto *feed = makeLiveGamePanel(QStringLiteral("rightTranslationLog"), SurfaceRole::TranslationFeed);
    m_historyCard = feed;
    feed->setProperty("nativeDesktopColumn", true);
    feed->setProperty("nativeTranscriptPane", true);
    feed->setProperty("desktopSurfaceRole", QStringLiteral("translationLog"));
    feed->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    feed->setMinimumWidth(304);
    feed->setMaximumWidth(392);

    auto *layout = new QVBoxLayout(feed);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(12);

    auto *headerFrame = new QWidget(feed);
    headerFrame->setObjectName(QStringLiteral("NativeTranscriptHeader"));
    auto *header = new QHBoxLayout(headerFrame);
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(8);
    auto *feedIcon = makeAssetLabel(QStringLiteral("nativeFeedIcon"),
                                    QStringLiteral("icons/translation_log.svg"),
                                    QSize(22, 22),
                                    headerFrame);
    header->addWidget(feedIcon, 0, Qt::AlignVCenter);
    auto *title = new QLabel(QStringLiteral("Translation Log"), headerFrame);
    title->setObjectName(QStringLiteral("nativeFeedTitle"));
    title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    title->setMinimumWidth(126);
    header->addWidget(title, 1);
    m_historyHintLabel = new QLabel(QString::number(m_translationHistory.size()), headerFrame);
    m_historyHintLabel->setObjectName(QStringLiteral("nativeTranslationCountValue"));
    m_historyHintLabel->setAlignment(Qt::AlignCenter);
    m_historyHintLabel->setMinimumWidth(34);
    header->addWidget(m_historyHintLabel, 0);
    auto *autoScroll = new QPushButton(QStringLiteral("Auto"), headerFrame);
    autoScroll->setObjectName(QStringLiteral("autoLogControl"));
    autoScroll->setEnabled(false);
    autoScroll->setMinimumWidth(48);
    header->addWidget(autoScroll, 0);
    layout->addWidget(headerFrame, 0);

    auto *scroll = new QScrollArea(feed);
    scroll->setObjectName(QStringLiteral("NativeTranscriptList"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_historyViewport = new QWidget(scroll);
    m_historyViewport->setObjectName(QStringLiteral("NativeTranscriptViewport"));
    m_historyListLayout = new QVBoxLayout(m_historyViewport);
    m_historyListLayout->setContentsMargins(12, 12, 12, 12);
    m_historyListLayout->setSpacing(10);
    scroll->setWidget(m_historyViewport);
    layout->addWidget(scroll, 1);

    auto *latestButton = makeLiveGameButton(QStringLiteral("returnToLatestButton"),
                                           QStringLiteral("Return to latest"),
                                           ButtonRole::Secondary,
                                           feed);
    latestButton->setObjectName(QStringLiteral("returnToLatestButton"));
    latestButton->setMinimumHeight(38);
    latestButton->setMaximumHeight(42);
    connect(latestButton, &QPushButton::clicked, this, [scroll]() {
        if (scroll != nullptr && scroll->verticalScrollBar() != nullptr)
        {
            scroll->verticalScrollBar()->setValue(0);
        }
    });
    layout->addWidget(latestButton);

    Q_UNUSED(parent)
    return feed;
}

void MainWindow::applyDesktopTheme()
{
    const bool nativeDesktopWorkspaceActive = m_windowRoot != nullptr
        && m_windowRoot->findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr;
    if (!nativeDesktopWorkspaceActive)
    {
        return;
    }

    const auto clearWidgetStyle = [](QWidget *widget) {
        setStyleSheetIfChanged(widget, QString());
    };

    clearWidgetStyle(m_nyraTitleLabel);
    clearWidgetStyle(m_nyraMoodLabel);
    clearWidgetStyle(m_nyraMoodTagsLabel);
    clearWidgetStyle(m_nyraQuoteLabel);
    clearWidgetStyle(m_controlTitleLabel);
    clearWidgetStyle(m_controlDetailLabel);
    clearWidgetStyle(m_primaryControlButton);
    clearWidgetStyle(m_gameModeButton);
    clearWidgetStyle(m_generalModeButton);
    clearWidgetStyle(m_accountButton);
    clearWidgetStyle(m_settingsButton);
    clearWidgetStyle(m_audioModeSelectorFrame);
    clearWidgetStyle(m_historyCard);
    clearWidgetStyle(m_controlCard);

    if (QWidget *root = centralWidget())
    {
        for (QPushButton *button : root->findChildren<QPushButton *>())
        {
            if (button != nullptr && button->property("nativeQuickTool").toBool())
            {
                clearWidgetStyle(button);
            }
        }
    }
}
void MainWindow::refreshDesktopVisualState()
{
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    const QString statusText = liveStateLabel(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText);
    if (m_topListeningStatusLabel != nullptr)
    {
        const bool liveRequested = m_sessionState != nullptr && m_sessionState->pipelineRequested();
        const QString topStatusText = liveRequested || !m_liveTranslationText.trimmed().isEmpty()
            ? statusText
            : QStringLiteral("Awaiting signal from game audio");
        updatePill(m_topListeningStatusLabel,
                   topStatusText,
                   liveStateTone(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText));
    }
    setLabelTextIfChanged(m_engineStatusLabel, QStringLiteral("Understand menus and interface"));
    if (m_contextTypeBadge != nullptr)
    {
        setLabelTextIfChanged(m_contextTypeBadge,
                              hasKnownGameTitle(presentationStatus)
                                  ? QStringLiteral("Game Detected")
                                  : QStringLiteral("No Game Detected"));
    }
    const QString contextLine = hasUsableContentState(presentationStatus)
        ? contentSubtitleText(presentationStatus, false)
        : QStringLiteral("LiveGame is ready to translate game audio.");
    setLabelTextIfChanged(m_gameContextLineLabel, contextLine);
    setLabelTextIfChanged(m_gameLiveTimerLabel,
                          (m_sessionState != nullptr && m_sessionState->overlayVisible())
                              ? QStringLiteral("Overlay visible")
                              : QStringLiteral("Overlay Ready"));
    setLabelTextIfChanged(m_controlModeChipLabel,
                          QStringLiteral("Mode: %1").arg(audioInputModeLabel(m_appliedSettings.audioInputMode)));
    if (m_controlModeChipLabel != nullptr)
    {
        m_controlModeChipLabel->setProperty("pillTone", QStringLiteral("general"));
        applyPillTheme(m_controlModeChipLabel, resolvedChameleonPack());
    }

    QString mood = QStringLiteral("Ready");
    QString moodTags = QStringLiteral("Idle - Ready - Focused");
    if (m_nyraController != nullptr)
    {
        switch (m_nyraController->state())
        {
        case NyraState::Listening:
            mood = QStringLiteral("Listening");
            moodTags = QStringLiteral("Audio aware - Calm - Focused");
            break;
        case NyraState::Translating:
            mood = QStringLiteral("Translating");
            moodTags = QStringLiteral("Focused - Subtitle flow - Clear");
            break;
        case NyraState::Speaking:
            mood = QStringLiteral("Speaking");
            moodTags = QStringLiteral("Presenting - Last line - Synced");
            break;
        case NyraState::Helping:
            mood = QStringLiteral("Helping");
            moodTags = QStringLiteral("Quest support - Game context - Clear");
            break;
        case NyraState::MusicReactive:
            mood = QStringLiteral("Music");
            moodTags = QStringLiteral("Reactive - Audio flow - Warm");
            break;
        case NyraState::GameReactive:
            mood = QStringLiteral("Game Focus");
            moodTags = QStringLiteral("Profile aware - Context ready - Cinematic");
            break;
        case NyraState::Error:
            mood = QStringLiteral("Attention");
            moodTags = QStringLiteral("Soft alert - User action needed");
            break;
        case NyraState::Idle:
        default:
            break;
        }
    }
    setLabelTextIfChanged(m_nyraMoodLabel, mood);
    setLabelTextIfChanged(m_nyraMoodTagsLabel, moodTags);
    setLabelTextIfChanged(m_bottomLatencyLabel, QStringLiteral("Target: %1").arg(currentTargetLanguage()));
    setLabelTextIfChanged(m_bottomSecondaryAiLabel,
                          QStringLiteral("Mode: %1").arg(audioInputModeLabel(m_appliedSettings.audioInputMode)));
    setLabelTextIfChanged(m_bottomQualityLabel,
                          (m_sessionState != nullptr && m_sessionState->overlayVisible())
                              ? QStringLiteral("Overlay: Visible")
                              : QStringLiteral("Overlay: Ready"));
    setLabelTextIfChanged(m_bottomEngineLabel, QStringLiteral("Session: %1").arg(statusText));
    setLabelTextIfChanged(m_bottomPrivacyLabel, QString());
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event != nullptr && event->type() == QEvent::WindowStateChange)
    {
        setWorkspaceInteractionPerformanceMode(isMinimized());
        updateModernChromeState();
        applyNativeWindowChrome();
    }
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_isDestroying = true;
    logInfo(QStringLiteral("UI"), QStringLiteral("APP_SHUTDOWN_REQUESTED source=main_window_close"));
    unregisterQuestAssistGlobalHotkey();
    if (m_questAssistController != nullptr)
    {
        m_questAssistController->beginShutdown();
    }
    if (m_sessionState != nullptr && m_sessionState->pipelineRequested())
    {
        emit stopRequested();
    }
    logInfo(QStringLiteral("UI"), QStringLiteral("APP_SHUTDOWN_COMPLETE source=main_window_close"));
    QMainWindow::closeEvent(event);
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    QMainWindow::moveEvent(event);
    noteWindowInteraction();
    updateQuestAssistTarget(currentQuestHelpTarget());
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    updateModernChromeState();
    applyNativeWindowChrome();
    updateQuestAssistTarget(currentQuestHelpTarget());
    QTimer::singleShot(0, this, [this]() {
        logLargePixmapWidgetAudit(this);
    });
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#if defined(Q_OS_WIN)
    Q_UNUSED(eventType)
    auto *msg = static_cast<MSG *>(message);
    if (msg != nullptr && msg->message == WM_HOTKEY && static_cast<int>(msg->wParam) == kQuestAssistHotkeyId)
    {
        if (m_isDestroying)
        {
            if (result != nullptr)
            {
                *result = 0;
            }
            return true;
        }
        toggleQuestAssistCard();
        if (result != nullptr)
        {
            *result = 0;
        }
        return true;
    }

    if (!kUseCustomFramelessChrome)
    {
        return QMainWindow::nativeEvent(eventType, message, result);
    }

    if (msg != nullptr && msg->message == WM_NCHITTEST && result != nullptr)
    {
        const QPoint globalPos(GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam));
        const QRect windowRect = frameGeometry();
        const int border = qMax(kFramelessResizeBorderDip,
                                qRound(kFramelessResizeBorderDip * devicePixelRatioF()));
        const bool maximizedOrFullscreen = isMaximized() || isFullScreen();

        if (!maximizedOrFullscreen)
        {
            const bool left = globalPos.x() >= windowRect.left() && globalPos.x() < windowRect.left() + border;
            const bool right = globalPos.x() <= windowRect.right() && globalPos.x() > windowRect.right() - border;
            const bool top = globalPos.y() >= windowRect.top() && globalPos.y() < windowRect.top() + border;
            const bool bottom = globalPos.y() <= windowRect.bottom() && globalPos.y() > windowRect.bottom() - border;

            if (top && left)
            {
                *result = HTTOPLEFT;
                return true;
            }
            if (top && right)
            {
                *result = HTTOPRIGHT;
                return true;
            }
            if (bottom && left)
            {
                *result = HTBOTTOMLEFT;
                return true;
            }
            if (bottom && right)
            {
                *result = HTBOTTOMRIGHT;
                return true;
            }
            if (top)
            {
                *result = HTTOP;
                return true;
            }
            if (bottom)
            {
                *result = HTBOTTOM;
                return true;
            }
            if (left)
            {
                *result = HTLEFT;
                return true;
            }
            if (right)
            {
                *result = HTRIGHT;
                return true;
            }
        }

        if (m_modernChrome != nullptr && m_modernChrome->isDragAreaAt(globalPos))
        {
            *result = HTCAPTION;
            return true;
        }

        *result = HTCLIENT;
        return true;
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    noteWindowInteraction();
    updateResponsiveLayout();
    updateQuestAssistTarget(currentQuestHelpTarget());
}

void MainWindow::noteWindowInteraction()
{
    setWorkspaceInteractionPerformanceMode(true);
    if (m_windowInteractionSettleTimer != nullptr)
    {
        m_windowInteractionSettleTimer->start(kWorkspaceInteractionSettleMs);
    }
}

void MainWindow::setWorkspaceInteractionPerformanceMode(const bool enabled)
{
    m_workspaceInteractionPerformanceMode = enabled;
    if (m_uiGuideView != nullptr && m_activeWorkspaceSection == WorkspaceSection::UiGuide)
    {
        m_uiGuideView->setInteractionPerformanceMode(enabled || !isVisible() || isMinimized());
    }
    if (m_mascotArtWidget != nullptr)
    {
        m_mascotArtWidget->setPerformanceConstrained(enabled || !isVisible() || isMinimized());
    }
    if (m_windowRoot == nullptr)
    {
        return;
    }
    auto *backdrop = static_cast<ChameleonBackdropWidget *>(m_windowRoot);
    backdrop->setInteractionPerformanceMode(enabled);
}

MainWindow::LayoutMode MainWindow::layoutModeForWidth(const int width) const
{
    const int windowHeight = height();

    if (width < 1180 || windowHeight < 820)
    {
        return LayoutMode::Compact;
    }
    if (width < 1460 || windowHeight < 980)
    {
        return LayoutMode::Medium;
    }
    return LayoutMode::Full;
}

void MainWindow::updateResponsiveLayout()
{
    const LayoutMode mode = layoutModeForWidth(width());
    const bool compact = mode == LayoutMode::Compact;
    const bool medium = mode == LayoutMode::Medium;
    const bool brandWordmarkVisible = !compact || width() >= 920;
    const bool nativeDesktopWorkspaceActive = m_windowRoot != nullptr
        && m_windowRoot->findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr;

    if (m_responsiveLayoutInitialized
        && m_layoutMode == mode
        && m_lastBrandWordmarkVisible == brandWordmarkVisible)
    {
        return;
    }
    m_layoutMode = mode;
    m_responsiveLayoutInitialized = true;
    m_lastBrandWordmarkVisible = brandWordmarkVisible;

    if (nativeDesktopWorkspaceActive)
    {
        if (m_windowRootLayout != nullptr)
        {
            m_windowRootLayout->setContentsMargins(10, 10, 10, 10);
            m_windowRootLayout->setSpacing(0);
        }
        if (m_bodyLayout != nullptr)
        {
            m_bodyLayout->setDirection(QBoxLayout::LeftToRight);
            m_bodyLayout->setSpacing(0);
        }
        applyWorkspaceSectionLayout();
        if (m_windowRoot != nullptr)
        {
            m_windowRoot->updateGeometry();
        }
        if (m_questSheet != nullptr && m_windowRoot != nullptr)
        {
            m_questSheet->updateHostRect(m_windowRoot->rect());
        }
        if (m_aboutSheet != nullptr && m_windowRoot != nullptr)
        {
            m_aboutSheet->updateHostRect(m_windowRoot->rect());
        }
        return;
    }

    if (m_windowRootLayout != nullptr)
    {
        if (compact)
        {
            m_windowRootLayout->setContentsMargins(16, 14, 16, 16);
            m_windowRootLayout->setSpacing(12);
        }
        else if (medium)
        {
            m_windowRootLayout->setContentsMargins(22, 18, 22, 10);
            m_windowRootLayout->setSpacing(14);
        }
        else
        {
            m_windowRootLayout->setContentsMargins(28, 22, 28, 26);
            m_windowRootLayout->setSpacing(16);
        }
    }

    if (m_contextBarLayout != nullptr)
    {
        m_contextBarLayout->setDirection(QBoxLayout::LeftToRight);
        if (compact)
        {
            m_contextBarLayout->setContentsMargins(16, 14, 16, 14);
            m_contextBarLayout->setSpacing(10);
        }
        else if (medium)
        {
            m_contextBarLayout->setContentsMargins(18, 16, 18, 16);
            m_contextBarLayout->setSpacing(12);
        }
        else
        {
            m_contextBarLayout->setContentsMargins(18, 14, 18, 14);
            m_contextBarLayout->setSpacing(16);
        }
    }

    if (m_bodyLayout != nullptr)
    {
        m_bodyLayout->setDirection(QBoxLayout::LeftToRight);
        m_bodyLayout->setSpacing(compact ? 12 : (medium ? 14 : 16));
    }

    if (m_supportShelfLayout != nullptr)
    {
        m_supportShelfLayout->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        m_supportShelfLayout->setContentsMargins(compact ? 14 : 20,
                                                 compact ? 14 : 16,
                                                 compact ? 14 : 20,
                                                 compact ? 14 : 16);
        m_supportShelfLayout->setSpacing(compact ? 8 : (medium ? 12 : 14));
    }

    applyWorkspaceSectionLayout();

    if (m_heroStageLayout != nullptr)
    {
        if (compact)
        {
            m_heroStageLayout->setContentsMargins(0, 0, 0, 0);
            m_heroStageLayout->setSpacing(12);
        }
        else if (medium)
        {
            m_heroStageLayout->setContentsMargins(0, 0, 0, 0);
            m_heroStageLayout->setSpacing(16);
        }
        else
        {
            m_heroStageLayout->setContentsMargins(0, 0, 0, 0);
            m_heroStageLayout->setSpacing(18);
        }
    }

    if (m_identityColumnLayout != nullptr)
    {
        m_identityColumnLayout->setContentsMargins(0, 0, 0, 0);
        m_identityColumnLayout->setSpacing(compact ? 10 : 12);
    }

    if (m_identityCardLayout != nullptr)
    {
        if (compact)
        {
            m_identityCardLayout->setContentsMargins(16, 16, 16, 14);
            m_identityCardLayout->setSpacing(10);
        }
        else if (medium)
        {
            m_identityCardLayout->setContentsMargins(18, 18, 18, 16);
            m_identityCardLayout->setSpacing(12);
        }
        else
        {
            m_identityCardLayout->setContentsMargins(18, 18, 18, 18);
            m_identityCardLayout->setSpacing(14);
        }
    }

    if (m_identityDisplayLayout != nullptr)
    {
        if (compact)
        {
            m_identityDisplayLayout->setContentsMargins(0, 0, 0, 0);
            m_identityDisplayLayout->setSpacing(10);
        }
        else if (medium)
        {
            m_identityDisplayLayout->setContentsMargins(0, 0, 0, 0);
            m_identityDisplayLayout->setSpacing(12);
        }
        else
        {
            m_identityDisplayLayout->setContentsMargins(0, 0, 0, 0);
            m_identityDisplayLayout->setSpacing(14);
        }
    }

    if (m_identityActionButtonsLayout != nullptr)
    {
        m_identityActionButtonsLayout->setDirection(compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        m_identityActionButtonsLayout->setSpacing(compact ? 8 : 10);
    }

    if (m_heroStageFrame != nullptr)
    {
        m_heroStageFrame->setSizePolicy(QSizePolicy::Expanding, compact ? QSizePolicy::Preferred : QSizePolicy::Expanding);
    }

    if (m_liveCard != nullptr)
    {
        m_liveCard->setSizePolicy(QSizePolicy::Expanding, compact ? QSizePolicy::Preferred : QSizePolicy::Expanding);
    }

    if (m_historyCard != nullptr)
    {
        m_historyCard->setSizePolicy(QSizePolicy::Expanding, compact ? QSizePolicy::Preferred : QSizePolicy::Expanding);
        m_historyCard->setMinimumHeight(compact ? 170 : (medium ? 230 : 250));
    }
    if (m_historyHintLabel != nullptr)
    {
        m_historyHintLabel->setVisible(m_historyHintLabel->objectName() == QStringLiteral("nativeTranslationCountValue")
                                       || !compact);
    }
    if (m_controlDetailLabel != nullptr)
    {
        m_controlDetailLabel->setVisible(!compact);
    }
    if (m_brandCaptionLabel != nullptr)
    {
        m_brandCaptionLabel->setVisible(true);
    }
    if (m_brandWordmarkLabel != nullptr)
    {
        m_brandWordmarkLabel->setVisible(brandWordmarkVisible);
    }

    const auto updateLabelFont = [](QLabel *label, const qreal pointSize, const QFont::Weight weight) {
        if (label == nullptr)
        {
            return;
        }
        QFont font = label->font();
        if (qAbs(font.pointSizeF() - pointSize) < 0.05 && font.weight() == weight)
        {
            return;
        }
        font.setPointSizeF(pointSize);
        font.setWeight(weight);
        label->setFont(font);
    };
    updateLabelFont(m_contentTitleLabel, compact ? 18.0 : (medium ? 21.0 : 24.0), QFont::Black);
    updateLabelFont(m_contentSubtitleLabel, compact ? 10.5 : (medium ? 11.3 : 12.4), QFont::Medium);
    updateLabelFont(m_identityGameTitleLabel, compact ? 18.0 : (medium ? 22.0 : 28.0), QFont::Bold);
    updateLabelFont(m_identityGameSubtitleLabel, compact ? 9.4 : (medium ? 10.0 : 11.0), QFont::DemiBold);
    updateLabelFont(m_mascotCaptionLabel, compact ? 9.4 : (medium ? 10.0 : 10.6), QFont::DemiBold);
    updateLabelFont(m_controlTitleLabel, compact ? 12.4 : (medium ? 13.2 : 15.0), QFont::Bold);
    updateLabelFont(m_controlDetailLabel, medium ? 9.8 : 10.2, QFont::Medium);
    updateLabelFont(m_currentTranslationLabel, compact ? 30.0 : (medium ? 38.0 : 46.0), QFont::Black);
    updateLabelFont(m_currentSourceLabel, compact ? 13.0 : (medium ? 15.0 : 17.0), QFont::Medium);
    updateLabelFont(m_embeddedQuestStatusLabel, compact ? 8.9 : (medium ? 9.5 : 9.9), QFont::Medium);
    updateLabelFont(m_embeddedQuestObjectiveCaptionLabel, compact ? 8.5 : (medium ? 8.9 : 9.3), QFont::DemiBold);
    updateLabelFont(m_embeddedQuestObjectiveValueLabel, compact ? 9.9 : (medium ? 10.5 : 11.1), QFont::DemiBold);
    updateLabelFont(m_embeddedQuestExplanationCaptionLabel, compact ? 8.5 : (medium ? 8.9 : 9.3), QFont::DemiBold);
    updateLabelFont(m_embeddedQuestExplanationValueLabel, compact ? 9.5 : (medium ? 10.0 : 10.6), QFont::Medium);

    if (m_controlCard != nullptr)
    {
        m_controlCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_controlCard->setMinimumWidth(0);
        m_controlCard->setMaximumWidth(QWIDGETSIZE_MAX);
        m_controlCard->setMinimumHeight(compact ? 136 : (medium ? 96 : 104));
    }
    if (m_identityCard != nullptr)
    {
        m_identityCard->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        if (compact)
        {
            m_identityCard->setMinimumWidth(176);
            m_identityCard->setMaximumWidth(194);
        }
        else if (medium)
        {
            m_identityCard->setMinimumWidth(188);
            m_identityCard->setMaximumWidth(206);
        }
        else
        {
            m_identityCard->setMinimumWidth(194);
            m_identityCard->setMaximumWidth(214);
        }
    }
    if (m_nyraPanel != nullptr)
    {
        m_nyraPanel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        if (compact)
        {
            m_nyraPanel->setMinimumWidth(300);
            m_nyraPanel->setMaximumWidth(330);
        }
        else if (medium)
        {
            m_nyraPanel->setMinimumWidth(360);
            m_nyraPanel->setMaximumWidth(410);
        }
        else
        {
            m_nyraPanel->setMinimumWidth(410);
            m_nyraPanel->setMaximumWidth(470);
        }
    }
    if (m_currentTranslationLabel != nullptr && m_subtitleStage == nullptr)
    {
        m_currentTranslationLabel->setMinimumHeight(compact ? 150 : (medium ? 270 : 390));
    }
    if (m_mascotArtWidget != nullptr)
    {
        m_mascotArtWidget->setMinimumHeight(compact ? 360 : (medium ? 430 : 520));
        m_mascotArtWidget->setMaximumHeight(compact ? 430 : (medium ? 560 : 700));
    }

    if (m_storyBriefButton != nullptr)
    {
        m_storyBriefButton->setMinimumHeight(compact ? 40 : 42);
    }
    if (m_questHelpButton != nullptr)
    {
        m_questHelpButton->setMinimumHeight(compact ? 38 : 42);
    }
    if (m_liveSectionButton != nullptr)
    {
        m_liveSectionButton->setMinimumHeight(compact ? 40 : 42);
    }
    if (m_uiGuideButton != nullptr)
    {
        m_uiGuideButton->setMinimumHeight(compact ? 38 : 42);
    }
    if (m_gamePacksButton != nullptr)
    {
        m_gamePacksButton->setMinimumHeight(compact ? 38 : 42);
    }
    if (m_characterLabButton != nullptr)
    {
        m_characterLabButton->setMinimumHeight(compact ? 38 : 42);
    }
    if (m_embeddedQuestCard != nullptr)
    {
        m_embeddedQuestCard->setMinimumHeight(compact ? 154 : (medium ? 168 : 178));
    }
    if (m_primaryControlButton != nullptr)
    {
        m_primaryControlButton->setFixedSize(compact ? QSize(140, 62) : QSize(164, 70));
    }
    if (m_gameModeButton != nullptr)
    {
        m_gameModeButton->setMinimumHeight(compact ? 34 : 36);
    }
    if (m_generalModeButton != nullptr)
    {
        m_generalModeButton->setMinimumHeight(compact ? 34 : 36);
    }
    if (m_audioModeSelectorFrame != nullptr)
    {
        m_audioModeSelectorFrame->setFixedWidth(compact ? 232 : 252);
    }
    if (m_settingsButton != nullptr)
    {
        m_settingsButton->setMinimumHeight(compact ? 40 : 42);
    }
    if (m_accountButton != nullptr)
    {
        m_accountButton->setMinimumHeight(compact ? 34 : 34);
    }
    if (m_toolsButton != nullptr)
    {
        m_toolsButton->setMinimumHeight(compact ? 34 : 34);
    }

    if (m_windowRoot != nullptr)
    {
        m_windowRoot->updateGeometry();
    }
    if (m_subtitleStage != nullptr && m_currentTranslationLabel != nullptr)
    {
        m_currentTranslationLabel->setMinimumHeight(0);
        m_subtitleStage->updateGeometry();
    }
    if (m_questSheet != nullptr && m_windowRoot != nullptr)
    {
        m_questSheet->updateHostRect(m_windowRoot->rect());
    }
    if (m_aboutSheet != nullptr && m_windowRoot != nullptr)
    {
        m_aboutSheet->updateHostRect(m_windowRoot->rect());
    }
    if (m_windowScrollArea != nullptr)
    {
        m_windowScrollArea->ensureVisible(0, 0, 0, 0);
    }
}

void MainWindow::applyWorkspaceSectionLayout()
{
    const LayoutMode mode = m_responsiveLayoutInitialized ? m_layoutMode : layoutModeForWidth(width());
    const bool compact = mode == LayoutMode::Compact;
    const bool medium = mode == LayoutMode::Medium;
    const bool uiGuideActive = m_activeWorkspaceSection == WorkspaceSection::UiGuide;
    const bool gamePacksActive = m_activeWorkspaceSection == WorkspaceSection::GamePacks;
    const bool characterLabActive = m_activeWorkspaceSection == WorkspaceSection::CharacterLab;
    const bool toolPageActive = uiGuideActive || gamePacksActive || characterLabActive;
    const bool nativeDesktopWorkspaceActive = m_windowRoot != nullptr
        && m_windowRoot->findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr;

    if (nativeDesktopWorkspaceActive)
    {
        const bool guideImmersive = uiGuideActive || characterLabActive;
        if (m_liveCardLayout != nullptr)
        {
            m_liveCardLayout->setContentsMargins(26, 24, 26, 24);
            m_liveCardLayout->setSpacing(14);
        }
        if (m_controlCard != nullptr)
        {
            m_controlCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
            m_controlCard->setMinimumWidth(306);
            m_controlCard->setMaximumWidth(360);
            m_controlCard->setMinimumHeight(0);
        }
        if (m_liveCard != nullptr)
        {
            m_liveCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            m_liveCard->setMinimumWidth(620);
        }
        if (m_historyCard != nullptr)
        {
            m_historyCard->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
            m_historyCard->setVisible(!guideImmersive);
            m_historyCard->setMinimumWidth(guideImmersive ? 0 : 318);
        if (m_controlTitleLabel != nullptr)
        {
            m_controlTitleLabel->setVisible(true);
        }
            m_historyCard->setMaximumWidth(guideImmersive ? 0 : 392);
            m_historyCard->setMinimumHeight(0);
        }
        if (m_workbenchSplitter != nullptr)
        {
            m_workbenchSplitter->setHandleWidth(guideImmersive ? 10 : 14);
            m_workbenchSplitter->setStretchFactor(0, 0);
            m_workbenchSplitter->setStretchFactor(1, 8);
            m_workbenchSplitter->setStretchFactor(2, guideImmersive ? 0 : 2);
            if (!guideImmersive)
            {
                m_workbenchSplitter->setSizes({336, 920, 360});
            }
            else
            {
                m_workbenchSplitter->setSizes({336, 1120, 0});
            }
        }
        if (m_primaryControlButton != nullptr)
        {
            m_primaryControlButton->setMinimumHeight(62);
            m_primaryControlButton->setMaximumHeight(70);
            m_primaryControlButton->setMaximumWidth(QWIDGETSIZE_MAX);
            m_primaryControlButton->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }
        if (m_audioModeSelectorFrame != nullptr)
        {
            m_audioModeSelectorFrame->setMinimumWidth(0);
            m_audioModeSelectorFrame->setMaximumWidth(QWIDGETSIZE_MAX);
            m_audioModeSelectorFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        }
        if (m_controlDetailLabel != nullptr)
        {
            m_controlDetailLabel->setVisible(true);
        }
        if (m_brandWordmarkLabel != nullptr)
        {
            m_brandWordmarkLabel->setVisible(true);
        }
        if (m_historyHintLabel != nullptr)
        {
            m_historyHintLabel->setVisible(!guideImmersive);
        }
        return;
    }

    if (m_liveCardLayout != nullptr)
    {
            if (toolPageActive)
        {
            if (compact)
            {
                m_liveCardLayout->setContentsMargins(10, 10, 10, 10);
                m_liveCardLayout->setSpacing(10);
            }
            else if (medium)
            {
                m_liveCardLayout->setContentsMargins(14, 14, 14, 14);
                m_liveCardLayout->setSpacing(12);
            }
            else
            {
                m_liveCardLayout->setContentsMargins(16, 16, 16, 16);
                m_liveCardLayout->setSpacing(14);
            }
        }
        else if (compact)
        {
            m_liveCardLayout->setContentsMargins(16, 16, 16, 14);
            m_liveCardLayout->setSpacing(12);
        }
        else if (medium)
        {
            m_liveCardLayout->setContentsMargins(22, 22, 22, 18);
            m_liveCardLayout->setSpacing(14);
        }
        else
        {
            m_liveCardLayout->setContentsMargins(28, 26, 28, 26);
            m_liveCardLayout->setSpacing(20);
        }
    }

    if (m_controlCard != nullptr)
    {
        setVisibilityIfChanged(m_controlCard, true);
    }
    if (m_identityCard != nullptr)
    {
        setVisibilityIfChanged(m_identityCard, true);
    }
    if (m_identityDisplayFrame != nullptr)
    {
        setVisibilityIfChanged(m_identityDisplayFrame, !toolPageActive);
    }
}

void MainWindow::buildSettingsDialog()
{
    m_settingsDialog = new QDialog(this);
    m_settingsDialog->setObjectName(QStringLiteral("settingsDialog"));
    m_settingsDialog->setLayoutDirection(Qt::LeftToRight);
    m_settingsDialog->setWindowTitle(QStringLiteral("LiveGame Settings"));
    m_settingsDialog->setModal(false);
    m_settingsDialog->setMinimumWidth(460);
    m_settingsDialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(m_settingsDialog);
    dialogLayout->setContentsMargins(24, 24, 24, 20);
    dialogLayout->setSpacing(18);
    auto *titleLabel = new QLabel(QStringLiteral("Overlay Presentation"), m_settingsDialog);
    titleLabel->setObjectName(QStringLiteral("settingsTitle"));
    dialogLayout->addWidget(titleLabel);
    auto *subtitleLabel = new QLabel(QStringLiteral("Choose how translated lines appear in the overlay while LiveGame keeps the game mood."), m_settingsDialog);
    subtitleLabel->setObjectName(QStringLiteral("settingsSubtitle"));
    subtitleLabel->setWordWrap(true);
    dialogLayout->addWidget(subtitleLabel);

    auto *settingsCard = makeCard(QStringLiteral("settingsCard"));
    auto *cardLayout = new QVBoxLayout(settingsCard);
    cardLayout->setContentsMargins(18, 18, 18, 18);
    cardLayout->setSpacing(16);
    m_settingsPreviewWidget = new OverlayThemePreviewWidget(settingsCard);
    cardLayout->addWidget(m_settingsPreviewWidget);

    auto *form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(12);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_overlaySizeCombo = new QComboBox(settingsCard);
    for (const QString &sizePresetId : OverlayThemeManager::builtInSizePresetIds())
    {
        m_overlaySizeCombo->addItem(overlaySizeLabel(sizePresetId), sizePresetId);
    }
    form->addRow(QStringLiteral("Overlay size"), m_overlaySizeCombo);
    m_overlayThemeCombo = new QComboBox(settingsCard);
    for (const QString &themeId : OverlayThemeManager::builtInThemeIds())
    {
        m_overlayThemeCombo->addItem(overlayThemeLabel(themeId), themeId);
    }
    form->addRow(QStringLiteral("Overlay theme"), m_overlayThemeCombo);
    m_visualTextCheckBox = new QCheckBox(QStringLiteral("COR / Visual Text"), settingsCard);
    form->addRow(QStringLiteral("Visual text"), m_visualTextCheckBox);
    m_overlayWidgetsBetaCheckBox = new QCheckBox(QStringLiteral("Overlay Widgets (Beta)"), settingsCard);
    form->addRow(QStringLiteral("Widget system"), m_overlayWidgetsBetaCheckBox);
    auto *overlayWidgetsBetaHint = new QLabel(QStringLiteral("Uses the new widget overlay system. You can turn it off anytime."), settingsCard);
    overlayWidgetsBetaHint->setObjectName(QStringLiteral("settingsSubtitle"));
    overlayWidgetsBetaHint->setWordWrap(true);
    form->addRow(QString(), overlayWidgetsBetaHint);
    m_overlayWidgetsBetaSubtitleCheckBox = new QCheckBox(QStringLiteral("Subtitle Widget"), settingsCard);
    m_overlayWidgetsBetaFeedMiniCheckBox = new QCheckBox(QStringLiteral("Mini Translation Feed"), settingsCard);
    m_overlayWidgetsBetaQuestAssistCheckBox = new QCheckBox(QStringLiteral("Quest Assist Widget"), settingsCard);
    form->addRow(QStringLiteral("Beta widgets"), m_overlayWidgetsBetaSubtitleCheckBox);
    form->addRow(QString(), m_overlayWidgetsBetaFeedMiniCheckBox);
    form->addRow(QString(), m_overlayWidgetsBetaQuestAssistCheckBox);
    cardLayout->addLayout(form);
    dialogLayout->addWidget(settingsCard);

    auto *actionsLayout = new QHBoxLayout;
    actionsLayout->setContentsMargins(0, 0, 0, 0);
    actionsLayout->addStretch(1);
    auto *closeButton = new QPushButton(QStringLiteral("Close"), m_settingsDialog);
    closeButton->setObjectName(QStringLiteral("settingsDialogCloseButton"));
    connect(closeButton, &QPushButton::clicked, m_settingsDialog, &QDialog::hide);
    actionsLayout->addWidget(closeButton);
    dialogLayout->addLayout(actionsLayout);

    connect(m_overlayThemeCombo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this](const int) { emitSettingsChanged(); });
    connect(m_overlaySizeCombo,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this](const int) { emitSettingsChanged(); });
    connect(m_visualTextCheckBox, &QCheckBox::toggled, this, [this](const bool) { emitSettingsChanged(); });
    connect(m_overlayWidgetsBetaCheckBox, &QCheckBox::toggled, this, [this](const bool) { emitSettingsChanged(); });
    connect(m_overlayWidgetsBetaSubtitleCheckBox, &QCheckBox::toggled, this, [this](const bool) { emitSettingsChanged(); });
    connect(m_overlayWidgetsBetaFeedMiniCheckBox, &QCheckBox::toggled, this, [this](const bool) { emitSettingsChanged(); });
    connect(m_overlayWidgetsBetaQuestAssistCheckBox, &QCheckBox::toggled, this, [this](const bool) { emitSettingsChanged(); });
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_BETA_SETTING_VISIBLE"),
                                  QJsonObject{{QStringLiteral("default_on"), false}});
}
void MainWindow::connectSessionState()
{
    if (m_sessionState == nullptr)
    {
        refreshUiState();
        return;
    }

    connect(m_sessionState, &SessionState::pipelineRequestedChanged, this, [this](const bool requested) {
        m_startInteractionPending = false;
        m_lastRuntimeStatus.pipelineRequested = requested;
        refreshUiState();
    });
    connect(m_sessionState, &SessionState::runningChanged, this, [this](const bool) { refreshUiState(); });
    connect(m_sessionState, &SessionState::audioActiveChanged, this, [this](const bool active) {
        m_lastRuntimeStatus.audioCaptureActive = active;
        if (m_audioMeterWidget != nullptr)
        {
            m_audioMeterWidget->setActivity(m_sessionState != nullptr ? m_sessionState->audioActivity() : AudioActivitySnapshot{}, active);
        }
        refreshUiState();
    });
    connect(m_sessionState, &SessionState::audioActivityChanged, this, [this](const AudioActivitySnapshot &activity) {
        scheduleAudioActivityUiUpdate(activity);
    });
    connect(m_sessionState, &SessionState::audioStatusChanged, this, [this](const ServiceState state, const QString &) {
        if (state == ServiceState::Starting || state == ServiceState::Running || state == ServiceState::Error)
        {
            m_startInteractionPending = false;
        }
        scheduleRefreshUiState();
    });
    connect(m_sessionState, &SessionState::sttStatusChanged, this, [this](const ServiceState state, const QString &) {
        if (state == ServiceState::Error)
        {
            m_startInteractionPending = false;
        }
        scheduleRefreshUiState();
    });
    connect(m_sessionState, &SessionState::translationStatusChanged, this, [this](const ServiceState state, const QString &) {
        if (state == ServiceState::Error)
        {
            m_startInteractionPending = false;
        }
        scheduleRefreshUiState();
    });
    connect(m_sessionState, &SessionState::overlayStatusChanged, this, [this](const ServiceState, const QString &) {
        scheduleRefreshUiState();
    });
    connect(m_sessionState, &SessionState::overlayVisibilityChanged, this, [this](const bool visible) {
        if (m_questAssistController != nullptr)
        {
            m_questAssistController->setSubtitleOverlayActive(visible);
        }
        refreshUiState();
    });
    connect(m_sessionState, &SessionState::transcriptPreviewChanged, this, &MainWindow::handleTranscriptPreviewChanged);
    connect(m_sessionState,
            &SessionState::subtitlePresentationChanged,
            this,
            &MainWindow::handleSubtitlePresentationChanged);
    connect(m_sessionState,
            &SessionState::translationFeedSnapshotChanged,
            this,
            &MainWindow::handleTranslationFeedSnapshotChanged);
    connect(m_sessionState, &SessionState::runtimeStatusChanged, this, &MainWindow::updateRuntimeStatus);
    connect(m_sessionState, &SessionState::diagnosticEventsChanged, this, &MainWindow::updateDiagnosticNotes);

    m_lastRuntimeStatus = m_sessionState->runtimeStatus();
    syncPersistentContentState(m_lastRuntimeStatus);
    m_latestTranscriptText = Utility::normalizeDisplayText(m_sessionState->transcriptPreview());
    m_lastSubtitlePresentation = m_sessionState->subtitlePresentation();
    m_liveTranslationText = Utility::normalizeDisplayText(m_lastSubtitlePresentation.text);
    m_liveTranslationSourceText = Utility::normalizeDisplayText(m_lastSubtitlePresentation.sourceText);
    if (m_liveTranslationText.isEmpty())
    {
        m_liveTranslationSourceText.clear();
    }
    updateDiagnosticNotes(m_sessionState->diagnosticEvents());
    refreshUiState();
}

void MainWindow::syncPersistentContentState(const RuntimeStatusSnapshot &snapshot)
{
    const RuntimeStatusSnapshot normalizedSnapshot = normalizedGamePresentationStatus(snapshot);
    if (hasUsableContentState(normalizedSnapshot))
    {
        m_persistentContentStatus = normalizedSnapshot;
        m_hasPersistentContentStatus = true;
        if (m_persistentContentClearTimer != nullptr)
        {
            m_persistentContentClearTimer->stop();
        }
        return;
    }

    if (m_hasPersistentContentStatus
        && m_persistentContentClearTimer != nullptr
        && !m_persistentContentClearTimer->isActive())
    {
        m_persistentContentClearTimer->start(kPersistentContentStabilityWindowMs);
    }
}

void MainWindow::scheduleQuestSnapshotRefresh(const RuntimeStatusSnapshot &snapshot)
{
    Q_UNUSED(snapshot);
    if (m_questSnapshotRefreshTimer == nullptr)
    {
        return;
    }
    const bool questSurfaceOpen = (m_questHelpDialog != nullptr && m_questHelpDialog->isVisible())
        || (m_questSheet != nullptr && m_questSheet->isOpened());
    if (!questSurfaceOpen)
    {
        m_questSnapshotRefreshTimer->stop();
        return;
    }

    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    const QString activeGameId = presentationStatus.activeGameId.trimmed();
    if (!hasLiveQuestCaptureTarget(activeGameId))
    {
        m_questSnapshotRefreshTimer->stop();
        return;
    }

    if (!m_pendingQuestHelpOcrRequestId.isEmpty() || !m_backgroundQuestSnapshotRequestId.isEmpty())
    {
        return;
    }

    const int targetInterval = hasFreshQuestSnapshotForGame(activeGameId)
        ? kQuestSnapshotRefreshSteadyMs
        : kQuestSnapshotRefreshWarmMs;
    if (!m_questSnapshotRefreshTimer->isActive()
        || m_questSnapshotRefreshTimer->remainingTime() > targetInterval)
    {
        m_questSnapshotRefreshTimer->start(targetInterval);
    }
}

void MainWindow::requestBackgroundQuestSnapshot()
{
    if (m_questOcrService == nullptr
        || !m_backgroundQuestSnapshotRequestId.isEmpty()
        || !m_pendingQuestHelpOcrRequestId.isEmpty())
    {
        return;
    }

    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    const QString activeGameId = presentationStatus.activeGameId.trimmed();
    const QString activeGameTitle = presentationStatus.activeGameDisplayName.trimmed();
    if (!hasLiveQuestCaptureTarget(activeGameId))
    {
        return;
    }

    m_backgroundQuestSnapshotGameId = activeGameId;
    m_backgroundQuestSnapshotGameTitle = activeGameTitle;
    m_backgroundQuestSnapshotContextLines = currentQuestHelpContextLines();
    const QString targetExecutablePath =
        !presentationStatus.foregroundExecutablePath.trimmed().isEmpty()
            ? presentationStatus.foregroundExecutablePath.trimmed()
            : m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed();
    const QString previousVisualFingerprint =
        m_lastMonitorVisualFingerprintByGame.value(Utility::normalizeComparableText(activeGameId));
    const QString requestId = QStringLiteral("quest_snapshot_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_backgroundQuestSnapshotRequestId = m_questOcrService->requestFreshScan(activeGameId,
                                                                             activeGameTitle,
                                                                             presentationStatus.targetWindowHandle,
                                                                             presentationStatus.targetWindowRect,
                                                                             requestId,
                                                                             QuestOcrScanPurpose::MonitorProbe,
                                                                             previousVisualFingerprint,
                                                                             targetExecutablePath);
    if (m_backgroundQuestSnapshotRequestId.isEmpty())
    {
        return;
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("snapshot_refresh_requested component='MainWindow' requestId='%1' gameId='%2' has_fresh_snapshot=%3 hwnd='0x%4' exe='%5'")
                .arg(m_backgroundQuestSnapshotRequestId,
                     activeGameId,
                     hasFreshQuestSnapshotForGame(activeGameId) ? QStringLiteral("true")
                                                                : QStringLiteral("false"),
                     QString::number(presentationStatus.targetWindowHandle, 16),
                     targetExecutablePath));
}

void MainWindow::storeQuestContextSnapshot(const QuestOcrEvidence &evidence,
                                           const QStringList &contextLines,
                                           const bool backgroundCaptured)
{
    if (!evidence.valid)
    {
        return;
    }

    const QString snapshotKey = Utility::normalizeComparableText(evidence.gameId);
    if (snapshotKey.isEmpty())
    {
        return;
    }

    const auto existingIt = m_questSnapshotsByGame.constFind(snapshotKey);
    const bool replace = existingIt == m_questSnapshotsByGame.cend()
        || !existingIt.value().valid
        || !existingIt.value().capturedAt.isValid()
        || existingIt.value().capturedAt < evidence.capturedAt
        || (existingIt.value().capturedAt == evidence.capturedAt
            && evidence.generation >= existingIt.value().generation);
    if (!replace)
    {
        return;
    }

    QuestContextSnapshot snapshot;
    snapshot.gameId = evidence.gameId.trimmed();
    snapshot.gameTitle = evidence.gameTitle.trimmed();
    snapshot.questStableSignature = evidence.provisionalQuestStableSignature.trimmed();
    snapshot.questSignature = evidence.provisionalQuestSignature.trimmed();
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    snapshot.sourceExecutablePath = presentationStatus.foregroundExecutablePath.trimmed();
    snapshot.sourceWindowHandle = presentationStatus.targetWindowHandle;
    snapshot.sourceWindowRect = presentationStatus.targetWindowRect;
    snapshot.evidence = evidence;
    snapshot.contextLines = contextLines;
    snapshot.capturedAt = evidence.capturedAt;
    snapshot.generation = evidence.generation;
    snapshot.valid = true;
    snapshot.liveTargetAvailable = evidence.liveTargetValid;
    snapshot.backgroundCaptured = backgroundCaptured;
    m_questSnapshotsByGame.insert(snapshotKey, snapshot);

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("snapshot_stored component='MainWindow' requestId='%1' gameId='%2' captured_at='%3' quality=%4 background=%5 family='%6' layout='%7' signature='%8' fingerprint='%9'")
                .arg(evidence.requestId,
                     snapshot.gameId,
                     snapshot.capturedAt.toString(Qt::ISODate),
                     QString::number(evidence.qualityScore),
                     backgroundCaptured ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.regionFamilyId,
                     QuestObjectiveExtractor::screenModeName(evidence.screenMode),
                     snapshot.questSignature,
                     evidence.visualFingerprint));
    if (backgroundCaptured)
    {
        const QString confirmedSignature = m_lastConfirmedQuestSignatureByGame.value(snapshotKey).trimmed();
        m_lastMonitorVisualFingerprintByGame.insert(snapshotKey, evidence.visualFingerprint);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("monitor_pass component='MainWindow' gameId='%1' fingerprint='%2' unchanged=%3 provisional_signature='%4' confirmed_signature='%5' meaningful=%6")
                    .arg(snapshot.gameId,
                         evidence.visualFingerprint,
                         evidence.visualFingerprintUnchanged ? QStringLiteral("true") : QStringLiteral("false"),
                         snapshot.questSignature,
                         confirmedSignature,
                         evidence.provisionalSignatureMeaningful ? QStringLiteral("true")
                                                                 : QStringLiteral("false")));
        if (evidence.visualFingerprintUnchanged)
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("same_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='visual_fingerprint_unchanged'")
                        .arg(snapshot.gameId, confirmedSignature));
        }
        else if (!evidence.provisionalSignatureMeaningful || snapshot.questSignature.isEmpty())
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("result_retained component='MainWindow' gameId='%1' replaced_previous=false reason='weak_monitor_probe'")
                        .arg(snapshot.gameId));
        }
        else if (!confirmedSignature.isEmpty() && snapshot.questSignature == confirmedSignature)
        {
            m_pendingMonitorCandidateSignatureByGame.remove(snapshotKey);
            m_pendingMonitorCandidateCountByGame.remove(snapshotKey);
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("same_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='same_as_confirmed_signature'")
                        .arg(snapshot.gameId, snapshot.questSignature));
        }
        else
        {
            const QString previousCandidate = m_pendingMonitorCandidateSignatureByGame.value(snapshotKey);
            const int nextCount = previousCandidate == snapshot.questSignature
                ? m_pendingMonitorCandidateCountByGame.value(snapshotKey, 0) + 1
                : 1;
            m_pendingMonitorCandidateSignatureByGame.insert(snapshotKey, snapshot.questSignature);
            m_pendingMonitorCandidateCountByGame.insert(snapshotKey, nextCount);
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("change_candidate_detected component='MainWindow' gameId='%1' signature='%2' consecutive=%3")
                        .arg(snapshot.gameId,
                             snapshot.questSignature,
                             QString::number(nextCount)));
            if (nextCount >= 2)
            {
                logInfo(QStringLiteral("QuestHelp"),
                        QStringLiteral("change_confirmed component='MainWindow' gameId='%1' signature='%2' debounce_ms=%3")
                            .arg(snapshot.gameId,
                                 snapshot.questSignature,
                                 QString::number(kQuestHelpAutoRegenerateDebounceMs)));
                m_pendingMonitorCandidateSignatureByGame.remove(snapshotKey);
                m_pendingMonitorCandidateCountByGame.remove(snapshotKey);
                scheduleQuestHelpAutoGeneration(snapshot, true);
            }
        }
    }
    if (!m_isDestroying && m_questAssistController != nullptr)
    {
        if (const std::optional<QuestAssistSourceText> source = extractQuestAssistSourceText())
        {
            m_questAssistController->updateSafeSource(*source);
        }
    }
    refreshUiState();
}

QuestContextSnapshot MainWindow::latestQuestSnapshotForGame(const QString &gameId) const
{
    const QString key = Utility::normalizeComparableText(gameId);
    return key.isEmpty() ? QuestContextSnapshot{} : m_questSnapshotsByGame.value(key);
}

std::optional<QuestAssistSourceText> MainWindow::extractQuestAssistSourceText() const
{
    QuestAssistSourceText source;
    source.locale = QStringLiteral("ar");
    source.observedAt = QDateTime::currentDateTimeUtc();

    if (m_embeddedQuestDisplayedResult.success)
    {
        const QuestHelpResult &result = m_embeddedQuestDisplayedResult;
        source.missionTitle = !Utility::normalizeDisplayText(result.questTitleArabic).isEmpty()
            ? result.questTitleArabic
            : questAssistTitleText(result);
        source.objective = !Utility::normalizeDisplayText(result.currentObjectiveArabic).isEmpty()
            ? result.currentObjectiveArabic
            : Utility::normalizeDisplayText(result.objectiveText.isEmpty()
                                                ? result.selectedObjective
                                                : result.objectiveText);
        source.nextStep = result.nextStepArabic;
        source.hint = !Utility::normalizeDisplayText(result.shortExplanationArabic).isEmpty()
            ? result.shortExplanationArabic
            : result.briefContextArabic;
        source.sourceTag = result.fromCache
            ? QStringLiteral("quest_help_cache")
            : QStringLiteral("quest_help_safe_result");
        source.gameId = result.gameId.trimmed();
        source.observedAt = result.completedAt.isValid()
            ? result.completedAt
            : QDateTime::currentDateTimeUtc();
    }

    if (Utility::normalizeDisplayText(source.missionTitle).isEmpty()
        && Utility::normalizeDisplayText(source.objective).isEmpty())
    {
        const QuestHelpTarget target = currentQuestHelpTarget();
        const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(target.gameId);
        if (snapshot.valid && questContextSnapshotIsFresh(snapshot, kQuestSnapshotFreshnessWindowMs))
        {
            source.missionTitle = Utility::normalizeDisplayText(snapshot.evidence.questTitle).isEmpty()
                ? snapshot.evidence.rawQuestTitle
                : snapshot.evidence.questTitle;
            source.objective = Utility::normalizeDisplayText(snapshot.evidence.objective).isEmpty()
                ? snapshot.evidence.rawObjective
                : snapshot.evidence.objective;
            source.hint = Utility::normalizeDisplayText(snapshot.evidence.description).isEmpty()
                ? snapshot.evidence.visibleTextHint
                : snapshot.evidence.description;
            source.sourceTag = QStringLiteral("quest_snapshot");
            source.gameId = snapshot.gameId.trimmed();
            source.observedAt = snapshot.capturedAt.isValid()
                ? snapshot.capturedAt
                : QDateTime::currentDateTimeUtc();
        }
    }

    if (Utility::normalizeDisplayText(source.missionTitle).isEmpty()
        && Utility::normalizeDisplayText(source.objective).isEmpty()
        && (!Utility::normalizeDisplayText(m_questAssistCardState.translatedMissionText).isEmpty()
            || !Utility::normalizeDisplayText(m_questAssistCardState.translatedObjectiveText).isEmpty()
            || !Utility::normalizeDisplayText(m_questAssistCardState.rawMissionText).isEmpty()))
    {
        source.missionTitle = Utility::normalizeDisplayText(m_questAssistCardState.translatedMissionText).isEmpty()
            ? m_questAssistCardState.originalQuestTitle
            : m_questAssistCardState.translatedMissionText;
        source.objective = m_questAssistCardState.translatedObjectiveText;
        if (Utility::normalizeDisplayText(source.objective).isEmpty())
        {
            source.objective = m_questAssistCardState.rawMissionText;
        }
        source.sourceTag = QStringLiteral("quest_assist_card_cache");
        source.gameId = m_questAssistCardState.activeGameId.trimmed();
        source.observedAt = m_questAssistCardState.lastUpdatedAt.isValid()
            ? m_questAssistCardState.lastUpdatedAt
            : QDateTime::currentDateTimeUtc();
    }

    if (Utility::normalizeDisplayText(source.missionTitle).isEmpty()
        && Utility::normalizeDisplayText(source.objective).isEmpty())
    {
        return std::nullopt;
    }

    return source;
}

bool MainWindow::hasFreshQuestSnapshotForGame(const QString &gameId) const
{
    return questContextSnapshotIsFresh(latestQuestSnapshotForGame(gameId),
                                       kQuestSnapshotFreshnessWindowMs);
}

bool MainWindow::hasLiveQuestCaptureTarget(const QString &gameId) const
{
    const QString trimmedGameId = gameId.trimmed();
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    return presentationStatus.activeContentType == RuntimeContentType::Game
        && hasKnownGameTitle(presentationStatus)
        && presentationStatus.activeGameId.compare(trimmedGameId, Qt::CaseInsensitive) == 0
        && ((presentationStatus.targetWindowHandle != 0 && presentationStatus.targetWindowRect.isValid())
            || !presentationStatus.foregroundExecutablePath.trimmed().isEmpty()
            || !m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed().isEmpty());
}

void MainWindow::scheduleQuestHelpAutoGeneration(const QuestContextSnapshot &snapshot,
                                                 const bool signatureChanged)
{
    if (m_questHelpAutoRegenerateTimer == nullptr
        || m_questHelpService == nullptr
        || !m_questHelpService->isAvailable()
        || !snapshot.valid)
    {
        return;
    }

    const QString gameKey = Utility::normalizeComparableText(snapshot.gameId);
    const QString signature = snapshot.questSignature.trimmed();
    if (gameKey.isEmpty() || signature.isEmpty())
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("hard_fail_snapshot_too_weak component='MainWindow' gameId='%1' reason='missing_signature'")
                       .arg(snapshot.gameId));
        return;
    }

    if (!signatureChanged)
    {
        return;
    }

    if (m_lastAutoGeneratedQuestSignatureByGame.value(gameKey) == signature)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("duplicate_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='already_auto_generated'")
                    .arg(snapshot.gameId, signature));
        return;
    }

    if (m_pendingAutoQuestGameId.compare(snapshot.gameId, Qt::CaseInsensitive) == 0
        && m_pendingAutoQuestSignature == signature
        && m_questHelpAutoRegenerateTimer->isActive())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("duplicate_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='pending_same_signature'")
                    .arg(snapshot.gameId, signature));
        return;
    }

    m_pendingAutoQuestGameId = snapshot.gameId.trimmed();
    m_pendingAutoQuestSignature = signature;
    m_questHelpAutoRegenerateTimer->start(kQuestHelpAutoRegenerateDebounceMs);
}

void MainWindow::requestAutoQuestHelpForPendingSignature()
{
    const QString gameId = m_pendingAutoQuestGameId.trimmed();
    const QString signature = m_pendingAutoQuestSignature.trimmed();
    m_pendingAutoQuestGameId.clear();
    m_pendingAutoQuestSignature.clear();

    if (gameId.isEmpty() || signature.isEmpty() || m_questHelpService == nullptr)
    {
        return;
    }

    const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(gameId);
    if (!snapshot.valid || snapshot.questSignature.trimmed() != signature)
    {
        return;
    }

    const QString gameKey = Utility::normalizeComparableText(gameId);
    if (m_lastAutoGeneratedQuestSignatureByGame.value(gameKey) == signature)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("duplicate_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='debounced_signature_already_generated'")
                    .arg(gameId, signature));
        return;
    }

    const bool presentDialog = m_questHelpDialog != nullptr
        && m_questHelpDialog->isVisible()
        && snapshot.gameId.compare(currentQuestHelpTarget().gameId, Qt::CaseInsensitive) == 0;
    const QString requestId = QStringLiteral("quest_auto_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const QString effectiveRequestId = requestQuestHelpFromSnapshot(snapshot,
                                                                    presentDialog,
                                                                    true,
                                                                    requestId);
    if (effectiveRequestId.isEmpty())
    {
        return;
    }

    m_lastAutoGeneratedQuestSignatureByGame.insert(gameKey, signature);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("refresh_triggered component='MainWindow' requestId='%1' gameId='%2' signature='%3' present_dialog=%4")
                .arg(effectiveRequestId,
                     snapshot.gameId,
                     signature,
                     presentDialog ? QStringLiteral("true") : QStringLiteral("false")));
}

QString MainWindow::requestQuestHelpFromSnapshot(const QuestContextSnapshot &snapshot,
                                                 const bool presentDialog,
                                                 const bool autoTriggered,
                                                 const QString &requestId)
{
    if (!snapshot.valid || m_questHelpService == nullptr)
    {
        return {};
    }

    QuestOcrEvidence reusableEvidence = snapshot.evidence;
    const QString effectiveRequestId = requestId.trimmed().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
        : requestId.trimmed();
    reusableEvidence.requestId = effectiveRequestId;
    reusableEvidence.questHelpRequestId = effectiveRequestId;
    const QStringList effectiveContextLines = snapshot.contextLines.isEmpty()
        ? currentQuestHelpContextLines()
        : snapshot.contextLines;

    if (!presentDialog)
    {
        return m_questHelpService->requestQuestHelp(reusableEvidence, effectiveContextLines).trimmed();
    }

    if (m_questHelpDialog == nullptr)
    {
        return {};
    }

    m_pendingQuestHelpGameId = snapshot.gameId.trimmed();
    m_pendingQuestHelpGameTitle = snapshot.gameTitle.trimmed();
    m_pendingQuestHelpContextLines = effectiveContextLines;
    m_activeQuestSheetRequestId.clear();
    m_questHelpDialog->beginQuestRead(effectiveRequestId,
                                      snapshot.gameId,
                                      snapshot.gameTitle,
                                      snapshot.questSignature,
                                      snapshot.questStableSignature);
    transitionQuestHelpFlow(effectiveRequestId,
                            QuestHelpFlowState::RefreshPending,
                            autoTriggered
                                ? QStringLiteral("auto_regeneration_started")
                                : QStringLiteral("request_started"));
    transitionQuestHelpFlow(effectiveRequestId,
                            QuestHelpFlowState::AnalyzingCurrentQuest,
                            autoTriggered
                                ? QStringLiteral("auto_snapshot_reused")
                                : QStringLiteral("snapshot_reused"),
                            QString(),
                            QuestObjectiveExtractor::screenModeName(reusableEvidence.screenMode));
    m_questHelpDialog->requestFromEvidence(reusableEvidence, effectiveContextLines);
    return effectiveRequestId;
}

RuntimeStatusSnapshot MainWindow::stableContentStatus() const
{
    RuntimeStatusSnapshot status = normalizedGamePresentationStatus(m_lastRuntimeStatus);
    if (m_hasPersistentContentStatus)
    {
        const RuntimeStatusSnapshot persistedStatus = normalizedGamePresentationStatus(m_persistentContentStatus);
        status.activeGameId = persistedStatus.activeGameId;
        status.activeGameDisplayName = persistedStatus.activeGameDisplayName;
        status.activeContentType = persistedStatus.activeContentType;
        status.activeContentTitle = persistedStatus.activeContentTitle;
        status.activeContentAppName = persistedStatus.activeContentAppName;
        status.foregroundExecutablePath = persistedStatus.foregroundExecutablePath;
        status.targetWindowHandle = persistedStatus.targetWindowHandle;
        status.targetWindowRect = persistedStatus.targetWindowRect;
        status.profileLoaded = persistedStatus.profileLoaded;
        status.profileSupportTier = persistedStatus.profileSupportTier;
        status.profileQualityLabel = persistedStatus.profileQualityLabel;
        status.profileVersion = persistedStatus.profileVersion;
        status.recommendedModeAvailable = persistedStatus.recommendedModeAvailable;
        status.recommendedMode = persistedStatus.recommendedMode;
        status.contextSource = persistedStatus.contextSource;
        status.contextStable = persistedStatus.contextStable;
        status.contextRecentlyChanged = persistedStatus.contextRecentlyChanged;
        status.profileStatusText = persistedStatus.profileStatusText;
    }

    if (!hasKnownGameTitle(status) && hasRememberedGameTarget(m_lastRuntimeStatus))
    {
        status.activeGameId = m_lastRuntimeStatus.rememberedGameId.trimmed();
        status.activeGameDisplayName = m_lastRuntimeStatus.rememberedGameDisplayName.trimmed();
        status.activeContentType = RuntimeContentType::Game;
        status.activeContentTitle = status.activeGameDisplayName;
        status.activeContentAppName = status.activeGameDisplayName;
        status.foregroundExecutablePath = m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed();
        status.targetWindowHandle = 0;
        status.targetWindowRect = QRect();
    }

    if (hasKnownGameTitle(status)
        && status.targetWindowHandle == 0)
    {
        status.activeContentType = RuntimeContentType::Game;
        status.activeContentTitle = status.activeGameDisplayName.trimmed();
        status.activeContentAppName = status.activeGameDisplayName.trimmed();
        if (!m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed().isEmpty()
            && status.activeGameId.compare(m_lastRuntimeStatus.rememberedGameId, Qt::CaseInsensitive) == 0)
        {
            status.foregroundExecutablePath = m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed();
        }
    }

    return normalizedGamePresentationStatus(status);
}

bool MainWindow::hasUsableContentState(const RuntimeStatusSnapshot &snapshot) const
{
    if (hasKnownGameTitle(snapshot))
    {
        return true;
    }

    const QString title = snapshot.activeContentTitle.trimmed();
    if (!title.isEmpty() && title != QStringLiteral("No active game"))
    {
        return true;
    }

    const QString appName = snapshot.activeContentAppName.trimmed();
    return !appName.isEmpty() && appName != QStringLiteral("No active game");
}

void MainWindow::clearPersistentContentState()
{
    m_persistentContentStatus = RuntimeStatusSnapshot{};
    m_hasPersistentContentStatus = false;
    if (m_persistentContentClearTimer != nullptr)
    {
        m_persistentContentClearTimer->stop();
    }
}

void MainWindow::emitSettingsChanged()
{
    updateSettingsPreview();
    updateHeroPresentation();
    updateHistoryView();
    emit settingsChanged(currentSettings());
}

void MainWindow::openSettingsDialog()
{
    if (m_settingsDialog == nullptr)
    {
        return;
    }

    updateSettingsPreview();
    m_settingsDialog->adjustSize();
    m_settingsDialog->move(frameGeometry().center()
                           - QPoint(m_settingsDialog->width() / 2, m_settingsDialog->height() / 2));
    m_settingsDialog->show();
    m_settingsDialog->raise();
    m_settingsDialog->activateWindow();
}

void MainWindow::scheduleRefreshUiState()
{
    if (m_refreshUiStateQueued)
    {
        return;
    }

    m_refreshUiStateQueued = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_refreshUiStateQueued = false;
        refreshUiState();
    }, Qt::QueuedConnection);
}

void MainWindow::scheduleAudioActivityUiUpdate(const AudioActivitySnapshot &activity)
{
    m_pendingAudioActivityUiUpdate = activity;
    m_hasPendingAudioActivityUiUpdate = true;
    if (m_audioActivityUiTimer == nullptr)
    {
        applyPendingAudioActivityUiUpdate();
        return;
    }
    if (!m_audioActivityUiTimer->isActive())
    {
        m_audioActivityUiTimer->start();
    }
}

void MainWindow::applyPendingAudioActivityUiUpdate()
{
    if (!m_hasPendingAudioActivityUiUpdate)
    {
        return;
    }

    const AudioActivitySnapshot activity = m_pendingAudioActivityUiUpdate;
    m_hasPendingAudioActivityUiUpdate = false;
    if (m_audioMeterWidget != nullptr)
    {
        const bool active = (m_sessionState != nullptr && m_sessionState->pipelineRequested())
            || activity.captureActive
            || activity.aboveThreshold;
        m_audioMeterWidget->setActivity(activity, active);
    }
    updateNyraState();
}

void MainWindow::refreshUiState()
{
    updateContextBar();
    updateHeroPresentation();
    updateControlPresentation();
    updateBrandPresentation();
    updateNyraState();
    refreshDesktopVisualState();
}

void MainWindow::updateNyraState()
{
    if (m_nyraController == nullptr)
    {
        return;
    }

    const AudioActivitySnapshot activity = m_sessionState != nullptr
        ? m_sessionState->audioActivity()
        : AudioActivitySnapshot{};
    const qreal audioLevel = qBound<qreal>(0.0, qMax(activity.level, activity.peak), 1.0);
    const bool requested = m_sessionState != nullptr && m_sessionState->pipelineRequested();
    const bool audioActive = requested
        || activity.captureActive
        || activity.aboveThreshold
        || m_lastRuntimeStatus.audioCaptureActive;

    if (hasPipelineError(m_sessionState) || m_lastRuntimeStatus.sessionHealth == SessionHealth::AttentionRequired)
    {
        m_nyraController->noteError();
        return;
    }
    if ((m_questHelpDialog != nullptr && m_questHelpDialog->isVisible())
        || (m_questSheet != nullptr && m_questSheet->isOpened())
        || (m_aboutSheet != nullptr && m_aboutSheet->isOpened())
        || m_activeWorkspaceSection == WorkspaceSection::UiGuide)
    {
        m_nyraController->noteHelping();
        return;
    }
    if (!m_liveTranslationText.trimmed().isEmpty())
    {
        m_nyraController->noteSpeaking();
        return;
    }
    if (m_sessionState != nullptr && m_sessionState->translationState() == ServiceState::Running)
    {
        m_nyraController->noteTranslating();
        return;
    }
    if (audioActive)
    {
        if (m_lastRuntimeStatus.activeContentType == RuntimeContentType::Music)
        {
            m_nyraController->noteMusicReactive(audioLevel);
        }
        else
        {
            m_nyraController->noteListening(audioLevel);
        }
        return;
    }
    if (m_lastRuntimeStatus.activeContentType == RuntimeContentType::Game)
    {
        m_nyraController->noteGameReactive();
        return;
    }

    m_nyraController->noteIdle();
}

int MainWindow::workspaceSectionStackIndex(const WorkspaceSection section) const
{
    switch (section)
    {
    case WorkspaceSection::Live:
        return 0;
    case WorkspaceSection::UiGuide:
        return 1;
    case WorkspaceSection::GamePacks:
        return 2;
    case WorkspaceSection::CharacterLab:
        return 3;
    }
    return 0;
}

void MainWindow::switchWorkspaceSection(const WorkspaceSection section)
{
    if (m_liveContentStack == nullptr)
    {
        return;
    }

    m_activeWorkspaceSection = section;
    const int targetIndex = workspaceSectionStackIndex(section);
    if (m_liveContentStack->currentIndex() != targetIndex)
    {
        m_liveContentStack->setCurrentIndex(targetIndex);
    }
    if (m_liveSectionButton != nullptr)
    {
        const QSignalBlocker blocker(m_liveSectionButton);
        m_liveSectionButton->setChecked(section == WorkspaceSection::Live);
    }
    if (m_uiGuideButton != nullptr)
    {
        const QSignalBlocker blocker(m_uiGuideButton);
        m_uiGuideButton->setChecked(section == WorkspaceSection::UiGuide);
    }
    if (m_gamePacksButton != nullptr)
    {
        const QSignalBlocker blocker(m_gamePacksButton);
        m_gamePacksButton->setChecked(section == WorkspaceSection::GamePacks);
    }
    if (m_characterLabButton != nullptr)
    {
        const QSignalBlocker blocker(m_characterLabButton);
        m_characterLabButton->setChecked(section == WorkspaceSection::CharacterLab);
    }
    applyWorkspaceSectionLayout();
    setWorkspaceInteractionPerformanceMode(false);
}

void MainWindow::openLiveSection()
{
    switchWorkspaceSection(WorkspaceSection::Live);
}

void MainWindow::openUiGuideSection()
{
    if (m_nyraController != nullptr)
    {
        m_nyraController->noteHelping();
    }
    switchWorkspaceSection(WorkspaceSection::UiGuide);
}

void MainWindow::openGamePacksSection()
{
    if (m_nyraController != nullptr)
    {
        m_nyraController->noteHelping();
    }
    switchWorkspaceSection(WorkspaceSection::GamePacks);
}

void MainWindow::openCharacterLabSection()
{
    if (m_nyraController != nullptr)
    {
        m_nyraController->noteHelping();
    }
    switchWorkspaceSection(WorkspaceSection::CharacterLab);
}

void MainWindow::syncIdentityActionShelfVisibility()
{
    if (m_identityActionShelf == nullptr)
    {
        return;
    }

    const bool hasVisibleAction = (m_storyBriefButton != nullptr && !m_storyBriefButton->isHidden())
        || (m_questHelpButton != nullptr && !m_questHelpButton->isHidden())
        || (m_embeddedQuestCard != nullptr && !m_embeddedQuestCard->isHidden());
    setVisibilityIfChanged(m_identityActionShelf, hasVisibleAction);
}

void MainWindow::updateContextBar()
{
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    const bool rememberedGameLatched = !hasKnownGameTitle(m_lastRuntimeStatus)
        && hasRememberedGameTarget(m_lastRuntimeStatus)
        && hasKnownGameTitle(presentationStatus);
    const StoryBriefTarget storyTarget = currentStoryBriefTarget();
    const QuestHelpTarget questTarget = currentQuestHelpTarget();
    updatePill(m_contextTypeBadge,
               contentTypeLabel(presentationStatus.activeContentType),
               contentTypeTone(presentationStatus.activeContentType));
    setVisibilityIfChanged(m_contextTypeBadge, true);
    updatePill(m_contextStateBadge,
               liveStateLabel(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText),
               liveStateTone(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText));

    setLabelTextIfChanged(m_contentTitleLabel, contentTitleText(presentationStatus));
    setLabelTextIfChanged(m_contentSubtitleLabel, contentSubtitleText(presentationStatus, rememberedGameLatched));
    if (m_contentIconLabel != nullptr)
    {
        const QString cacheKey = contentIconCacheKey(presentationStatus, 52);
        if (m_contentIconLabel->property("contentIconCacheKey").toString() != cacheKey)
        {
            m_contentIconLabel->setPixmap(resolveContentIcon(presentationStatus, 52));
            m_contentIconLabel->setProperty("contentIconCacheKey", cacheKey);
        }
    }
    if (m_storyBriefButton != nullptr)
    {
        setVisibilityIfChanged(m_storyBriefButton, true);
        setEnabledIfChanged(m_storyBriefButton, storyTarget.valid);
    }
    if (m_storyBriefAction != nullptr)
    {
        m_storyBriefAction->setEnabled(storyTarget.valid);
        m_storyBriefAction->setToolTip(storyTarget.valid
                                           ? QStringLiteral("Open the existing Game Bio view for the detected game.")
                                           : QStringLiteral("Game Bio becomes available after a supported game is detected."));
    }
    if (m_questHelpButton != nullptr)
    {
        setVisibilityIfChanged(m_questHelpButton, true);
        setEnabledIfChanged(m_questHelpButton, true);
        m_questHelpButton->setToolTip(questHelpButtonToolTip(questTarget));
    }
    if (m_questHelpAction != nullptr)
    {
        m_questHelpAction->setEnabled(true);
        m_questHelpAction->setToolTip(questHelpButtonToolTip(questTarget));
    }
    if (m_liveSectionButton != nullptr)
    {
        setVisibilityIfChanged(m_liveSectionButton, true);
        setEnabledIfChanged(m_liveSectionButton, true);
    }
    if (m_uiGuideButton != nullptr)
    {
        setVisibilityIfChanged(m_uiGuideButton, true);
        setEnabledIfChanged(m_uiGuideButton, true);
        m_uiGuideButton->setToolTip(QStringLiteral("Translate in-game tutorial and help screens."));
    }
    if (m_gamePacksButton != nullptr)
    {
        setVisibilityIfChanged(m_gamePacksButton, true);
        setEnabledIfChanged(m_gamePacksButton, true);
        m_gamePacksButton->setToolTip(QStringLiteral("Build native Arabic game translation packs from safe localization files."));
    }
    if (m_characterLabButton != nullptr)
    {
        setVisibilityIfChanged(m_characterLabButton, true);
        setEnabledIfChanged(m_characterLabButton, true);
        m_characterLabButton->setToolTip(QString::fromUtf8(u8"ابنِ الشخصية"));
    }
    if (m_uiGuideAction != nullptr)
    {
        m_uiGuideAction->setEnabled(true);
        m_uiGuideAction->setToolTip(QStringLiteral("Translate in-game tutorial and help screens."));
    }
    if (m_gamePacksAction != nullptr)
    {
        m_gamePacksAction->setEnabled(true);
        m_gamePacksAction->setToolTip(QStringLiteral("Build native Arabic game translation packs from safe localization files."));
    }
    if (m_characterLabAction != nullptr)
    {
        m_characterLabAction->setEnabled(true);
        m_characterLabAction->setToolTip(QString::fromUtf8(u8"ابنِ الشخصية"));
    }
    if (m_toolsButton != nullptr)
    {
        m_toolsButton->setToolTip(QStringLiteral("Open tutorial translation, Quest Help, Game Pedia, Build Character, and Game Bio."));
    }
    syncEmbeddedCards(questTarget);
    syncIdentityActionShelfVisibility();
}

void MainWindow::syncEmbeddedCards(const QuestHelpTarget &questTarget)
{
    updateQuestAssistTarget(questTarget);
}

void MainWindow::positionQuestAssistCard()
{
    if (m_embeddedQuestCard != nullptr)
    {
        m_embeddedQuestCard->setVisible(false);
    }
}

void MainWindow::updateQuestAssistOverlayTarget(const QuestHelpTarget &target)
{
    updateQuestAssistTarget(target);
}

void MainWindow::renderQuestAssistOverlay()
{
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OLD_QUEST_HELP_PATH_BLOCKED trigger='legacy_render_overlay'"));
}

void MainWindow::updateQuestAssistTarget(const QuestHelpTarget &target)
{
    if (m_isDestroying || m_questAssistController == nullptr)
    {
        return;
    }
    m_questAssistController->setTargetContext(target.gameId,
                                              target.gameTitle,
                                              target.targetWindowHandle,
                                              target.targetWindowRect,
                                              target.targetExecutablePath,
                                              target.contextLines,
                                              target.liveCaptureAvailable);
}

void MainWindow::publishQuestAssistMissionFromResult(const QuestHelpResult &result)
{
    if (m_questAssistController == nullptr || !result.success)
    {
        return;
    }

    QuestAssistMission mission;
    mission.originalTitle = questAssistTitleText(result);
    mission.originalObjective = Utility::normalizeDisplayText(result.objectiveText.isEmpty()
                                                                  ? result.selectedObjective
                                                                  : result.objectiveText);
    mission.translatedTitle = normalizeQuestTitleField(result.questTitleArabic);
    mission.translatedObjective = questAssistObjectiveText(result);
    mission.nextStep = result.nextStepArabic;
    mission.hint = !Utility::normalizeDisplayText(result.shortExplanationArabic).isEmpty()
        ? result.shortExplanationArabic
        : result.briefContextArabic;
    mission.source = result.fromCache
        ? QStringLiteral("quest_help_cache")
        : QStringLiteral("quest_help_safe_result");
    mission.timestamp = result.completedAt.isValid()
        ? result.completedAt
        : QDateTime::currentDateTimeUtc();
    mission.confidence = result.success ? 0.85 : 0.0;
    mission.isFromCache = result.fromCache;
    mission.isFresh = true;
    mission.isExpensiveRead = false;

    if (Utility::normalizeDisplayText(mission.translatedTitle).isEmpty()
        && Utility::normalizeDisplayText(mission.translatedObjective).isEmpty()
        && Utility::normalizeDisplayText(mission.originalTitle).isEmpty()
        && Utility::normalizeDisplayText(mission.originalObjective).isEmpty())
    {
        logInfo(QStringLiteral("QuestAssist"),
                QStringLiteral("QUEST_ASSIST_MISSION_CHANGE_IGNORED_NO_SAFE_SOURCE reason='empty_result_fields'"));
        return;
    }
    m_questAssistController->updateSafeMission(mission);
}

bool MainWindow::registerQuestAssistGlobalHotkey()
{
#if defined(Q_OS_WIN)
    if (m_questAssistGlobalHotkeyRegistered)
    {
        return true;
    }

    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (hwnd == nullptr)
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("QUEST_ASSIST_GLOBAL_HOTKEY_REGISTER_FAILED reason='no_hwnd'"));
        return false;
    }

    UINT modifiers = 0;
#ifdef MOD_NOREPEAT
    modifiers |= MOD_NOREPEAT;
#endif
    if (RegisterHotKey(hwnd, kQuestAssistHotkeyId, modifiers, VK_F8))
    {
        m_questAssistGlobalHotkeyRegistered = true;
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_GLOBAL_HOTKEY_REGISTERED hwnd='0x%1' key='F8' modifiers=%2")
                    .arg(QString::number(reinterpret_cast<quintptr>(hwnd), 16),
                         QString::number(modifiers)));
        return true;
    }

    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("QUEST_ASSIST_GLOBAL_HOTKEY_REGISTER_FAILED hwnd='0x%1' key='F8' error=%2")
                   .arg(QString::number(reinterpret_cast<quintptr>(hwnd), 16),
                        QString::number(GetLastError())));
    return false;
#else
    return false;
#endif
}

void MainWindow::unregisterQuestAssistGlobalHotkey()
{
#if defined(Q_OS_WIN)
    if (!m_questAssistGlobalHotkeyRegistered)
    {
        return;
    }

    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (hwnd != nullptr && UnregisterHotKey(hwnd, kQuestAssistHotkeyId))
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_GLOBAL_HOTKEY_UNREGISTERED hwnd='0x%1'")
                    .arg(QString::number(reinterpret_cast<quintptr>(hwnd), 16)));
    }
    m_questAssistGlobalHotkeyRegistered = false;
#endif
}

void MainWindow::initializeQuestAssistHotkey()
{
    const bool registered = registerQuestAssistGlobalHotkey();
    if (m_questAssistShortcut != nullptr)
    {
        m_questAssistShortcut->setEnabled(!registered);
    }
}

void MainWindow::toggleQuestAssistCard()
{
    if (!m_isDestroying && m_questAssistController != nullptr)
    {
        m_questAssistController->toggleQuestAssist(QuestAssistController::Trigger::Hotkey);
    }
}

void MainWindow::hideQuestAssistCard()
{
    if (!m_isDestroying && m_questAssistController != nullptr)
    {
        m_questAssistController->hideNow(QStringLiteral("legacy_hide_request"));
    }
    m_questAssistCardState.visible = false;
    if (m_embeddedQuestCard != nullptr)
    {
        m_embeddedQuestCard->setVisible(false);
    }
    if (m_questAssistOverlay != nullptr)
    {
        m_questAssistOverlay->hideQuestCard();
    }
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_CARD_HIDE requestId='%1' gameId='%2'")
                .arg(m_questAssistCardState.requestId, m_questAssistCardState.activeGameId));
}

bool MainWindow::tryShowCachedQuestAssistResult(const QuestHelpTarget &target)
{
    Q_UNUSED(target);
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OLD_QUEST_HELP_PATH_BLOCKED trigger='legacy_cache_lookup'"));
    return false;

    if (!target.valid)
    {
        return false;
    }

    const bool currentDisplayedResultMatches =
        m_embeddedQuestDisplayedResult.success
        && gameIdentityMatches(m_embeddedQuestDisplayedResult.gameId,
                               m_embeddedQuestDisplayedResult.gameTitle,
                               target.gameId,
                               target.gameTitle);
    if (currentDisplayedResultMatches && !target.snapshotAvailable)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_CACHE_HIT requestId='%1' gameId='%2' signature='%3' source='current_card_state'")
                    .arg(m_questAssistCardState.requestId,
                         target.gameId,
                         m_embeddedQuestDisplayedResult.questSignature));
        showEmbeddedQuestResult(m_embeddedQuestDisplayedResult);
        return true;
    }

    if (!target.snapshotAvailable)
    {
        return false;
    }

    const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(target.gameId);
    const QString cacheKey = embeddedQuestCacheKey(target.gameId,
                                                   snapshot.questSignature,
                                                   snapshot.questStableSignature);
    const auto cachedIt = m_embeddedQuestResultsByKey.constFind(cacheKey);
    if (cachedIt == m_embeddedQuestResultsByKey.cend() || !cachedIt.value().success)
    {
        return false;
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_CACHE_HIT requestId='%1' gameId='%2' signature='%3' source='embedded_result_cache'")
                .arg(m_questAssistCardState.requestId, target.gameId, snapshot.questSignature));
    showEmbeddedQuestResult(cachedIt.value());
    return true;
}

QString MainWindow::questAssistMissionHashForSnapshot(const QuestContextSnapshot &snapshot) const
{
    if (!snapshot.valid)
    {
        return {};
    }
    return questAssistMissionHash(questAssistRawMissionText(snapshot.evidence));
}

QString MainWindow::questAssistMissionHashForEvidence(const QuestOcrEvidence &evidence) const
{
    return questAssistMissionHash(questAssistRawMissionText(evidence));
}

void MainWindow::trackQuestAssistMissionHash(const QString &gameId,
                                             const QString &missionHash,
                                             const QString &source)
{
    const QString normalizedHash = missionHash.trimmed();
    if (normalizedHash.isEmpty())
    {
        return;
    }

    m_questAssistCardState.activeGameId = gameId.trimmed();
    m_questAssistCardState.missionHash = normalizedHash;
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_HASH_TRACKED requestId='%1' gameId='%2' hash='%3' source='%4'")
                .arg(m_questAssistCardState.requestId,
                     gameId,
                     normalizedHash.left(16),
                     source));
}

bool MainWindow::questAssistNoResultCooldownActive(const QString &gameId,
                                                   const QString &missionHash,
                                                   const QString &source) const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_questAssistCardState.noResultCooldownUntilMs <= now)
    {
        return false;
    }

    const QString cooldownGameId = m_questAssistCardState.noResultGameId.trimmed();
    const QString requestedGameId = gameId.trimmed();
    if (!cooldownGameId.isEmpty()
        && !requestedGameId.isEmpty()
        && cooldownGameId.compare(requestedGameId, Qt::CaseInsensitive) != 0)
    {
        return false;
    }
    if (!cooldownGameId.isEmpty() && requestedGameId.isEmpty())
    {
        return false;
    }
    if (cooldownGameId.isEmpty() && !requestedGameId.isEmpty())
    {
        return false;
    }

    const QString cooldownHash = m_questAssistCardState.noResultMissionHash.trimmed();
    const QString requestedHash = missionHash.trimmed();
    if (!cooldownHash.isEmpty()
        && !requestedHash.isEmpty()
        && cooldownHash.compare(requestedHash, Qt::CaseInsensitive) != 0)
    {
        return false;
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_NO_RESULT_COOLDOWN_ACTIVE requestId='%1' gameId='%2' hash='%3' source='%4' reason='%5' remaining_ms=%6")
                .arg(m_questAssistCardState.requestId,
                     gameId,
                     requestedHash.left(16),
                     source,
                     m_questAssistCardState.noResultReason,
                     QString::number(m_questAssistCardState.noResultCooldownUntilMs - now)));
    return true;
}

void MainWindow::setQuestAssistNoResultCooldown(const QString &gameId,
                                                const QString &missionHash,
                                                const QString &reason)
{
    m_questAssistCardState.noResultGameId = gameId.trimmed();
    m_questAssistCardState.noResultMissionHash = missionHash.trimmed();
    m_questAssistCardState.noResultReason = reason.trimmed().isEmpty()
        ? QStringLiteral("no_result")
        : reason.trimmed();
    m_questAssistCardState.noResultCooldownUntilMs =
        QDateTime::currentMSecsSinceEpoch() + kQuestAssistNoResultCooldownMs;
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_NO_RESULT_COOLDOWN_SET requestId='%1' gameId='%2' hash='%3' reason='%4' cooldown_ms=%5")
                .arg(m_questAssistCardState.requestId,
                     m_questAssistCardState.noResultGameId,
                     m_questAssistCardState.noResultMissionHash.left(16),
                     m_questAssistCardState.noResultReason,
                     QString::number(kQuestAssistNoResultCooldownMs)));
}

bool MainWindow::questAssistHasDuplicateRequest(const QString &gameId,
                                                const QString &questSignature,
                                                const QString &questStableSignature,
                                                const QString &missionHash) const
{
    if (m_embeddedQuestRequestId.trimmed().isEmpty())
    {
        return false;
    }

    if (!gameIdentityMatches(m_embeddedQuestGameId, QString(), gameId, QString()))
    {
        return false;
    }

    const QString pendingSignature = m_embeddedQuestSignature.trimmed();
    const QString pendingStableSignature = m_embeddedQuestStableSignature.trimmed();
    const QString pendingMissionHash = m_questAssistCardState.missionHash.trimmed();
    const QString requestedMissionHash = missionHash.trimmed();
    return (!questSignature.trimmed().isEmpty() && pendingSignature == questSignature.trimmed())
        || (!questStableSignature.trimmed().isEmpty() && pendingStableSignature == questStableSignature.trimmed())
        || (!requestedMissionHash.isEmpty()
            && !pendingMissionHash.isEmpty()
            && pendingMissionHash.compare(requestedMissionHash, Qt::CaseInsensitive) == 0);
}

void MainWindow::requestQuestAssistOnDemandRead(const QuestHelpTarget &target)
{
    Q_UNUSED(target);
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OLD_QUEST_HELP_PATH_BLOCKED trigger='legacy_on_demand_read'"));
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_SINGLE_SHOT_READ_SKIPPED reason='old_quest_help_pipeline_forbidden'"));
    return;

    if (questAssistNoResultCooldownActive(target.gameId, m_questAssistCardState.missionHash, QStringLiteral("live_capture")))
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_ON_DEMAND_SUPPRESSED_BY_COOLDOWN requestId='%1' gameId='%2' source='live_capture'")
                    .arg(m_questAssistCardState.requestId, target.gameId));
        showEmbeddedQuestStatus(target.gameId,
                                QString(),
                                QString(),
                                QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                                false);
        return;
    }

    if (!m_pendingQuestAssistOcrRequestId.isEmpty())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_DUPLICATE_REQUEST_BLOCKED requestId='%1' gameId='%2' reason='ocr_inflight'")
                    .arg(m_pendingQuestAssistOcrRequestId, target.gameId));
        showEmbeddedQuestStatus(target.gameId,
                                QString(),
                                QString(),
                                QString::fromUtf8(u8"???? ????? ??????..."),
                                true);
        return;
    }

    if (m_questOcrService == nullptr || m_questHelpService == nullptr || !m_questHelpService->isAvailable())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_NO_MISSION_AVAILABLE requestId='%1' gameId='%2' reason='service_unavailable'")
                    .arg(m_questAssistCardState.requestId, target.gameId));
        setQuestAssistNoResultCooldown(target.gameId,
                                       m_questAssistCardState.missionHash,
                                       QStringLiteral("service_unavailable"));
        showEmbeddedQuestStatus(target.gameId,
                                QString(),
                                QString(),
                                QString::fromUtf8(u8"???? ????? ?????? ??? ????? ??????"),
                                false);
        return;
    }

    const QString requestId = QStringLiteral("quest_assist_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_questAssistCardState.requestId = requestId;
    m_questAssistCardState.status = QuestAssistCardStatus::Loading;
    m_pendingQuestAssistOcrRequestId = requestId;
    m_pendingQuestAssistGameId = target.gameId.trimmed();
    m_pendingQuestAssistGameTitle = target.gameTitle.trimmed();
    m_pendingQuestAssistContextLines = target.contextLines.isEmpty()
        ? currentQuestHelpContextLines()
        : target.contextLines;

    showEmbeddedQuestStatus(target.gameId,
                            QString(),
                            QString(),
                            QString::fromUtf8(u8"???? ????? ??????..."),
                            true);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_CACHE_MISS requestId='%1' gameId='%2' signature=''")
                .arg(requestId, target.gameId));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_REQUEST_ON_DEMAND requestId='%1' gameId='%2' source='live_capture'")
                .arg(requestId, target.gameId));

    const QString ocrRequestId = m_questOcrService->requestFreshScan(target.gameId,
                                                                     target.gameTitle,
                                                                     target.targetWindowHandle,
                                                                     target.targetWindowRect,
                                                                     requestId,
                                                                     QuestOcrScanPurpose::InitialSemanticCapture,
                                                                     QString(),
                                                                     target.targetExecutablePath);
    if (!ocrRequestId.trimmed().isEmpty())
    {
        m_pendingQuestAssistOcrRequestId = ocrRequestId.trimmed();
        m_questAssistCardState.requestId = ocrRequestId.trimmed();
        if (m_questAssistOcrTimeoutTimer != nullptr)
        {
            m_questAssistOcrTimeoutTimer->start();
        }
        return;
    }

    m_pendingQuestAssistOcrRequestId.clear();
    setQuestAssistNoResultCooldown(target.gameId,
                                   m_questAssistCardState.missionHash,
                                   QStringLiteral("request_not_started"));
    showEmbeddedQuestStatus(target.gameId,
                            QString(),
                            QString(),
                            QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                            false);
}

void MainWindow::handleQuestAssistOcrEvidence(const QuestOcrEvidence &evidence)
{
    Q_UNUSED(evidence);
    m_pendingQuestAssistOcrRequestId.clear();
    m_pendingQuestAssistContextLines.clear();
    if (m_questAssistOcrTimeoutTimer != nullptr)
    {
        m_questAssistOcrTimeoutTimer->stop();
    }
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OLD_QUEST_HELP_PATH_BLOCKED trigger='legacy_ocr_evidence'"));
    return;

    const QString requestId = evidence.requestId.trimmed();
    if (requestId.isEmpty() || requestId != m_pendingQuestAssistOcrRequestId)
    {
        return;
    }

    if (m_questAssistOcrTimeoutTimer != nullptr)
    {
        m_questAssistOcrTimeoutTimer->stop();
    }
    m_pendingQuestAssistOcrRequestId.clear();
    if (!m_questAssistCardState.visible)
    {
        m_pendingQuestAssistContextLines.clear();
        return;
    }

    const bool evidenceHasForwardableImage =
        !evidence.questScreenImagePng.isEmpty()
        && !evidence.questScreenImageHash.trimmed().isEmpty()
        && evidence.captureRect.isValid();
    if (!evidence.valid && !evidenceHasForwardableImage)
    {
        const QString evidenceMissionHash = questAssistMissionHashForEvidence(evidence);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_NO_MISSION_AVAILABLE requestId='%1' gameId='%2' reason='%3'")
                    .arg(requestId,
                         evidence.gameId,
                         evidence.rejectionReason.trimmed().isEmpty()
                             ? QStringLiteral("ocr_rejected")
                             : evidence.rejectionReason.trimmed()));
        showEmbeddedQuestStatus(evidence.gameId,
                                QString(),
                                QString(),
                                QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                                false);
        setQuestAssistNoResultCooldown(evidence.gameId,
                                       evidenceMissionHash,
                                       evidence.rejectionReason.trimmed().isEmpty()
                                           ? QStringLiteral("ocr_rejected")
                                           : evidence.rejectionReason.trimmed());
        m_pendingQuestAssistContextLines.clear();
        return;
    }

    const QString evidenceMissionHash = questAssistMissionHashForEvidence(evidence);

    if (evidence.valid)
    {
        storeQuestContextSnapshot(evidence, m_pendingQuestAssistContextLines, false);
        if (!m_embeddedQuestRequestId.trimmed().isEmpty())
        {
            if (questAssistHasDuplicateRequest(evidence.gameId,
                                               evidence.provisionalQuestSignature,
                                               evidence.provisionalQuestStableSignature,
                                               evidenceMissionHash))
            {
                logInfo(QStringLiteral("QuestHelp"),
                        QStringLiteral("QUEST_ASSIST_HASH_DUPLICATE_BLOCKED requestId='%1' gameId='%2' hash='%3' source='ocr_evidence'")
                            .arg(m_embeddedQuestRequestId, evidence.gameId, evidenceMissionHash.left(16)));
            }
            m_pendingQuestAssistContextLines.clear();
            return;
        }
        trackQuestAssistMissionHash(evidence.gameId, evidenceMissionHash, QStringLiteral("ocr_evidence"));
        if (tryShowCachedQuestAssistResult(currentQuestHelpTarget()))
        {
            m_pendingQuestAssistContextLines.clear();
            return;
        }
    }
    else
    {
        trackQuestAssistMissionHash(evidence.gameId, evidenceMissionHash, QStringLiteral("ocr_forwardable_image"));
    }

    if (m_questHelpService == nullptr)
    {
        setQuestAssistNoResultCooldown(evidence.gameId,
                                       evidenceMissionHash,
                                       QStringLiteral("service_unavailable"));
        showEmbeddedQuestStatus(evidence.gameId,
                                evidence.provisionalQuestSignature,
                                evidence.provisionalQuestStableSignature,
                                QString::fromUtf8(u8"???? ????? ?????? ??? ????? ??????"),
                                false);
        m_pendingQuestAssistContextLines.clear();
        return;
    }

    showEmbeddedQuestStatus(evidence.gameId,
                            evidence.provisionalQuestSignature,
                            evidence.provisionalQuestStableSignature,
                            QString::fromUtf8(u8"???? ????? ??????..."),
                            true);
    m_embeddedQuestRequestId = m_questHelpService->requestQuestHelp(evidence, m_pendingQuestAssistContextLines);
    m_questAssistCardState.requestId = m_embeddedQuestRequestId;
    m_pendingQuestAssistContextLines.clear();
    if (m_embeddedQuestRequestId.trimmed().isEmpty())
    {
        setQuestAssistNoResultCooldown(evidence.gameId,
                                       evidenceMissionHash,
                                       QStringLiteral("request_not_started"));
        showEmbeddedQuestStatus(evidence.gameId,
                                evidence.provisionalQuestSignature,
                                evidence.provisionalQuestStableSignature,
                                QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                                false);
    }
}

void MainWindow::syncEmbeddedQuestCard(const QuestHelpTarget &target)
{
    Q_UNUSED(target);
    if (m_embeddedQuestCard != nullptr)
    {
        m_embeddedQuestCard->setVisible(false);
    }
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OLD_QUEST_HELP_PATH_BLOCKED trigger='legacy_embedded_sync'"));
    return;

    if (m_embeddedQuestCard == nullptr)
    {
        return;
    }

    if (!m_questAssistCardState.visible)
    {
        m_embeddedQuestCard->setVisible(false);
        return;
    }

    if (!target.valid)
    {
        showEmbeddedQuestStatus(QString(),
                                QString(),
                                QString(),
                                QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                                false);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_NO_MISSION_AVAILABLE requestId='%1' gameId='' reason='%2'")
                    .arg(m_questAssistCardState.requestId,
                         target.unavailableReason.trimmed().isEmpty()
                             ? QStringLiteral("target_invalid")
                             : target.unavailableReason.trimmed()));
        return;
    }

    const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(target.gameId);
    const QString desiredSignature = target.snapshotAvailable ? snapshot.questSignature.trimmed() : QString();
    const QString desiredStableSignature = target.snapshotAvailable ? snapshot.questStableSignature.trimmed() : QString();
    const QString snapshotMissionHash = target.snapshotAvailable
        ? questAssistMissionHashForSnapshot(snapshot)
        : QString();
    const bool targetChanged = !gameIdentityMatches(m_embeddedQuestGameId,
                                                    QString(),
                                                    target.gameId,
                                                    target.gameTitle)
        || (!desiredSignature.isEmpty() && desiredSignature != m_embeddedQuestSignature)
        || (!desiredStableSignature.isEmpty() && desiredStableSignature != m_embeddedQuestStableSignature);

    if (targetChanged)
    {
        m_embeddedQuestGameId = target.gameId.trimmed();
        m_embeddedQuestRequestId.clear();
        m_embeddedQuestSignature = desiredSignature;
        m_embeddedQuestStableSignature = desiredStableSignature;
        m_embeddedQuestDisplayedResult = QuestHelpResult{};
        if (m_embeddedQuestStatusLabel != nullptr)
        {
            m_embeddedQuestStatusLabel->clear();
            m_embeddedQuestStatusLabel->setVisible(false);
        }
        if (m_embeddedQuestTitleCaptionLabel != nullptr)
        {
            m_embeddedQuestTitleCaptionLabel->setVisible(false);
        }
        if (m_embeddedQuestTitleValueLabel != nullptr)
        {
            m_embeddedQuestTitleValueLabel->clear();
            m_embeddedQuestTitleValueLabel->setVisible(false);
        }
        if (m_embeddedQuestObjectiveCaptionLabel != nullptr)
        {
            m_embeddedQuestObjectiveCaptionLabel->setVisible(false);
        }
        if (m_embeddedQuestObjectiveValueLabel != nullptr)
        {
            m_embeddedQuestObjectiveValueLabel->clear();
            m_embeddedQuestObjectiveValueLabel->setVisible(false);
        }
        if (m_embeddedQuestExplanationCaptionLabel != nullptr)
        {
            m_embeddedQuestExplanationCaptionLabel->setVisible(false);
        }
        if (m_embeddedQuestExplanationValueLabel != nullptr)
        {
            m_embeddedQuestExplanationValueLabel->clear();
            m_embeddedQuestExplanationValueLabel->setVisible(false);
        }
    }

    m_embeddedQuestCard->setVisible(false);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_EMBEDDED_CARD_BYPASSED_FOR_OVERLAY requestId='%1' gameId='%2'")
                .arg(m_questAssistCardState.requestId, target.gameId));
    updateQuestAssistOverlayTarget(target);

    if (!target.snapshotAvailable)
    {
        const QString waitingText = !m_pendingQuestAssistOcrRequestId.isEmpty()
            ? QString::fromUtf8(u8"???? ????? ??????...")
            : QString::fromUtf8(u8"?? ???? ???? ????? ??????");
        showEmbeddedQuestStatus(target.gameId,
                                QString(),
                                QString(),
                                waitingText,
                                !m_pendingQuestAssistOcrRequestId.isEmpty());
        return;
    }

    const QString cacheKey = embeddedQuestCacheKey(target.gameId,
                                                   snapshot.questSignature,
                                                   snapshot.questStableSignature);
    const auto cachedIt = m_embeddedQuestResultsByKey.constFind(cacheKey);
    if (cachedIt != m_embeddedQuestResultsByKey.cend() && cachedIt.value().success)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("QUEST_ASSIST_CACHE_HIT requestId='%1' gameId='%2' signature='%3' source='embedded_result_cache'")
                    .arg(m_questAssistCardState.requestId, target.gameId, snapshot.questSignature));
        trackQuestAssistMissionHash(target.gameId, snapshotMissionHash, QStringLiteral("snapshot_cache"));
        showEmbeddedQuestResult(cachedIt.value());
        return;
    }

    const bool hasQuestContent = (m_embeddedQuestObjectiveValueLabel != nullptr
                                  && m_embeddedQuestObjectiveValueLabel->isVisible()
                                  && !Utility::normalizeDisplayText(m_embeddedQuestObjectiveValueLabel->text()).isEmpty())
        || (m_embeddedQuestExplanationValueLabel != nullptr
            && m_embeddedQuestExplanationValueLabel->isVisible()
            && !Utility::normalizeDisplayText(m_embeddedQuestExplanationValueLabel->text()).isEmpty());
    const bool hasStatusOnly = m_embeddedQuestStatusLabel != nullptr
        && m_embeddedQuestStatusLabel->isVisible()
        && !Utility::normalizeDisplayText(m_embeddedQuestStatusLabel->text()).isEmpty();

    if (m_questHelpService == nullptr || !m_questHelpService->isAvailable())
    {
        if (!hasQuestContent)
        {
            showEmbeddedQuestStatus(target.gameId,
                                    snapshot.questSignature,
                                    snapshot.questStableSignature,
                                    QString::fromUtf8(u8"???? ????? ?????? ??? ????? ??????"),
                                    false);
        }
        return;
    }

    if (questAssistHasDuplicateRequest(target.gameId,
                                       snapshot.questSignature,
                                       snapshot.questStableSignature,
                                       snapshotMissionHash))
    {
        if (!snapshotMissionHash.isEmpty()
            && m_questAssistCardState.missionHash.compare(snapshotMissionHash, Qt::CaseInsensitive) == 0
            && snapshot.questSignature.trimmed().isEmpty()
            && snapshot.questStableSignature.trimmed().isEmpty())
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("QUEST_ASSIST_HASH_DUPLICATE_BLOCKED requestId='%1' gameId='%2' hash='%3' source='snapshot'")
                        .arg(m_embeddedQuestRequestId, target.gameId, snapshotMissionHash.left(16)));
        }
        else
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("QUEST_ASSIST_DUPLICATE_REQUEST_BLOCKED requestId='%1' gameId='%2' signature='%3'")
                        .arg(m_embeddedQuestRequestId, target.gameId, snapshot.questSignature));
        }
        showEmbeddedQuestStatus(target.gameId,
                                snapshot.questSignature,
                                snapshot.questStableSignature,
                                QString::fromUtf8(u8"???? ????? ??????..."),
                                true);
        return;
    }

    if (hasQuestContent || hasStatusOnly)
    {
        return;
    }

    trackQuestAssistMissionHash(target.gameId, snapshotMissionHash, QStringLiteral("snapshot_request"));
    showEmbeddedQuestStatus(target.gameId,
                            snapshot.questSignature,
                            snapshot.questStableSignature,
                            QString::fromUtf8(u8"???? ????? ??????..."),
                            true);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_CACHE_MISS requestId='%1' gameId='%2' signature='%3'")
                .arg(m_questAssistCardState.requestId, target.gameId, snapshot.questSignature));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("QUEST_ASSIST_REQUEST_ON_DEMAND requestId='%1' gameId='%2' source='snapshot' signature='%3'")
                .arg(m_questAssistCardState.requestId, target.gameId, snapshot.questSignature));
    m_embeddedQuestRequestId = requestQuestHelpFromSnapshot(snapshot,
                                                            false,
                                                            false,
                                                            QStringLiteral("quest_embed_%1")
                                                                .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
}

void MainWindow::showEmbeddedQuestResult(const QuestHelpResult &result)
{
    const QString originalTitle = questAssistTitleText(result);
    const QString translatedMission = questAssistTranslatedMissionText(result);
    QString objectiveText = questAssistObjectiveText(result);
    if (!translatedMission.isEmpty() && questSemanticFieldsLookEquivalent(objectiveText, translatedMission))
    {
        objectiveText.clear();
    }

    if (translatedMission.isEmpty() && objectiveText.isEmpty())
    {
        showEmbeddedQuestStatus(result.gameId,
                                result.questSignature,
                                result.questStableSignature,
                                QString::fromUtf8(u8"?? ???? ???? ????? ??????"),
                                false);
        return;
    }

    m_embeddedQuestGameId = result.gameId.trimmed();
    m_embeddedQuestRequestId.clear();
    m_embeddedQuestSignature = result.questSignature.trimmed();
    m_embeddedQuestStableSignature = result.questStableSignature.trimmed();
    m_embeddedQuestDisplayedResult = result;
    m_questAssistCardState.originalQuestTitle = originalTitle;
    m_questAssistCardState.rawMissionText = questAssistRawMissionText(result);
    m_questAssistCardState.normalizedMissionText = Utility::normalizeComparableText(m_questAssistCardState.rawMissionText);
    m_questAssistCardState.translatedMissionText = translatedMission;
    m_questAssistCardState.translatedObjectiveText = objectiveText;
    m_questAssistCardState.statusText.clear();
    m_questAssistCardState.missionHash = questAssistMissionHash(m_questAssistCardState.normalizedMissionText);
    m_questAssistCardState.questSignature = m_embeddedQuestSignature;
    m_questAssistCardState.questStableSignature = m_embeddedQuestStableSignature;
    m_questAssistCardState.activeGameId = result.gameId.trimmed();
    m_questAssistCardState.activeGameTitle = result.gameTitle.trimmed();
    m_questAssistCardState.requestId.clear();
    m_questAssistCardState.lastUpdatedAt = QDateTime::currentDateTimeUtc();
    m_questAssistCardState.status = QuestAssistCardStatus::Ready;
    trackQuestAssistMissionHash(result.gameId, m_questAssistCardState.missionHash, QStringLiteral("result"));

    if (m_questAssistCardState.visible)
    {
        updateQuestAssistOverlayTarget(currentQuestHelpTarget());
        renderQuestAssistOverlay();
        if (m_embeddedQuestCard != nullptr)
        {
            m_embeddedQuestCard->setVisible(false);
        }
        syncIdentityActionShelfVisibility();
        return;
    }

    if (m_embeddedQuestCard != nullptr)
    {
        setVisibilityIfChanged(m_embeddedQuestCard, true);
        positionQuestAssistCard();
    }
    if (m_embeddedQuestStatusLabel != nullptr)
    {
        m_embeddedQuestStatusLabel->clear();
        m_embeddedQuestStatusLabel->setVisible(false);
    }
    if (m_embeddedQuestTitleCaptionLabel != nullptr)
    {
        m_embeddedQuestTitleCaptionLabel->setVisible(!originalTitle.isEmpty());
    }
    if (m_embeddedQuestTitleValueLabel != nullptr)
    {
        m_embeddedQuestTitleValueLabel->setText(originalTitle);
        m_embeddedQuestTitleValueLabel->setVisible(!originalTitle.isEmpty());
    }
    if (m_embeddedQuestObjectiveCaptionLabel != nullptr)
    {
        m_embeddedQuestObjectiveCaptionLabel->setText(QString::fromUtf8(u8"????? ??????"));
        m_embeddedQuestObjectiveCaptionLabel->setVisible(!objectiveText.isEmpty());
    }
    if (m_embeddedQuestObjectiveValueLabel != nullptr)
    {
        m_embeddedQuestObjectiveValueLabel->setText(objectiveText);
        m_embeddedQuestObjectiveValueLabel->setVisible(!objectiveText.isEmpty());
    }
    if (m_embeddedQuestExplanationCaptionLabel != nullptr)
    {
        m_embeddedQuestExplanationCaptionLabel->setText(QString::fromUtf8(u8"????? ??????"));
        m_embeddedQuestExplanationCaptionLabel->setVisible(!translatedMission.isEmpty());
    }
    if (m_embeddedQuestExplanationValueLabel != nullptr)
    {
        m_embeddedQuestExplanationValueLabel->setText(translatedMission);
        m_embeddedQuestExplanationValueLabel->setVisible(!translatedMission.isEmpty());
    }
    syncIdentityActionShelfVisibility();
}

void MainWindow::showEmbeddedQuestStatus(const QString &gameId,
                                         const QString &questSignature,
                                         const QString &questStableSignature,
                                         const QString &statusText,
                                         const bool loading)
{
    m_embeddedQuestGameId = gameId.trimmed();
    m_embeddedQuestSignature = questSignature.trimmed();
    m_embeddedQuestStableSignature = questStableSignature.trimmed();
    m_questAssistCardState.activeGameId = gameId.trimmed();
    m_questAssistCardState.questSignature = questSignature.trimmed();
    m_questAssistCardState.questStableSignature = questStableSignature.trimmed();
    m_questAssistCardState.statusText = statusText;
    if (!loading)
    {
        m_questAssistCardState.originalQuestTitle.clear();
        m_questAssistCardState.translatedMissionText.clear();
        m_questAssistCardState.translatedObjectiveText.clear();
    }
    if (!loading)
    {
        m_embeddedQuestRequestId.clear();
        if (statusText != QString::fromUtf8(u8"?? ???? ???? ????? ??????"))
        {
            m_embeddedQuestDisplayedResult = QuestHelpResult{};
        }
        m_questAssistCardState.status = statusText == QString::fromUtf8(u8"?? ???? ???? ????? ??????")
            ? QuestAssistCardStatus::Empty
            : QuestAssistCardStatus::Error;
    }
    else
    {
        m_questAssistCardState.status = QuestAssistCardStatus::Loading;
    }

    if (m_questAssistCardState.visible)
    {
        updateQuestAssistOverlayTarget(currentQuestHelpTarget());
        renderQuestAssistOverlay();
        if (m_embeddedQuestCard != nullptr)
        {
            m_embeddedQuestCard->setVisible(false);
        }
        syncIdentityActionShelfVisibility();
        return;
    }

    if (m_embeddedQuestCard != nullptr)
    {
        setVisibilityIfChanged(m_embeddedQuestCard, true);
        positionQuestAssistCard();
    }
    if (m_embeddedQuestTitleCaptionLabel != nullptr)
    {
        m_embeddedQuestTitleCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestTitleValueLabel != nullptr)
    {
        m_embeddedQuestTitleValueLabel->clear();
        m_embeddedQuestTitleValueLabel->setVisible(false);
    }
    if (m_embeddedQuestObjectiveCaptionLabel != nullptr)
    {
        m_embeddedQuestObjectiveCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestObjectiveValueLabel != nullptr)
    {
        m_embeddedQuestObjectiveValueLabel->clear();
        m_embeddedQuestObjectiveValueLabel->setVisible(false);
    }
    if (m_embeddedQuestExplanationCaptionLabel != nullptr)
    {
        m_embeddedQuestExplanationCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestExplanationValueLabel != nullptr)
    {
        m_embeddedQuestExplanationValueLabel->clear();
        m_embeddedQuestExplanationValueLabel->setVisible(false);
    }
    if (m_embeddedQuestStatusLabel != nullptr)
    {
        m_embeddedQuestStatusLabel->setText(safeUiLabelText(statusText));
        m_embeddedQuestStatusLabel->setVisible(true);
    }
    syncIdentityActionShelfVisibility();
}

void MainWindow::clearEmbeddedQuestCard()
{
    m_embeddedQuestGameId.clear();
    m_embeddedQuestRequestId.clear();
    m_embeddedQuestSignature.clear();
    m_embeddedQuestStableSignature.clear();
    m_embeddedQuestDisplayedResult = QuestHelpResult{};
    m_questAssistCardState.originalQuestTitle.clear();
    m_questAssistCardState.translatedMissionText.clear();
    m_questAssistCardState.translatedObjectiveText.clear();
    m_questAssistCardState.statusText.clear();
    if (m_embeddedQuestStatusLabel != nullptr)
    {
        m_embeddedQuestStatusLabel->clear();
        m_embeddedQuestStatusLabel->setVisible(false);
    }
    if (m_embeddedQuestTitleCaptionLabel != nullptr)
    {
        m_embeddedQuestTitleCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestTitleValueLabel != nullptr)
    {
        m_embeddedQuestTitleValueLabel->clear();
        m_embeddedQuestTitleValueLabel->setVisible(false);
    }
    if (m_embeddedQuestObjectiveCaptionLabel != nullptr)
    {
        m_embeddedQuestObjectiveCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestObjectiveValueLabel != nullptr)
    {
        m_embeddedQuestObjectiveValueLabel->clear();
        m_embeddedQuestObjectiveValueLabel->setVisible(false);
    }
    if (m_embeddedQuestExplanationCaptionLabel != nullptr)
    {
        m_embeddedQuestExplanationCaptionLabel->setVisible(false);
    }
    if (m_embeddedQuestExplanationValueLabel != nullptr)
    {
        m_embeddedQuestExplanationValueLabel->clear();
        m_embeddedQuestExplanationValueLabel->setVisible(false);
    }
    if (m_embeddedQuestCard != nullptr)
    {
        m_embeddedQuestCard->setVisible(false);
    }
    syncIdentityActionShelfVisibility();
}

void MainWindow::handleEmbeddedQuestHelpReady(const QuestHelpResult &result)
{
    if (result.requestId.startsWith(QStringLiteral("quest_assist_")))
    {
        logInfo(QStringLiteral("QuestAssist"),
                QStringLiteral("QUEST_ASSIST_RESULT_ROUTED_TO_CONTROLLER requestId='%1' gameId='%2' success=%3")
                    .arg(result.requestId,
                         result.gameId,
                         result.success ? QStringLiteral("true") : QStringLiteral("false")));
        return;
    }

    if (result.success && !result.gameId.trimmed().isEmpty() && !result.questSignature.trimmed().isEmpty())
    {
        const QString gameKey = Utility::normalizeComparableText(result.gameId);
        if (!gameKey.isEmpty())
        {
            m_lastConfirmedQuestSignatureByGame.insert(gameKey, result.questSignature.trimmed());
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("selected_quest_signature component='MainWindow' gameId='%1' signature='%2' stable_signature='%3'")
                        .arg(result.gameId,
                             result.questSignature,
                             result.questStableSignature));
        }
    }

    const QString cacheKey = embeddedQuestCacheKey(result.gameId,
                                                   result.questSignature,
                                                   result.questStableSignature);
    if (result.success && !cacheKey.isEmpty())
    {
        const auto existingCacheIt = m_embeddedQuestResultsByKey.constFind(cacheKey);
        QString retainReason;
        if (existingCacheIt == m_embeddedQuestResultsByKey.cend()
            || shouldAcceptQuestResultReplacement(existingCacheIt.value(), result, &retainReason))
        {
            m_embeddedQuestResultsByKey.insert(cacheKey, result);
        }
        else
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("result_retained component='MainWindow' requestId='%1' gameId='%2' replaced_previous=false surface='cache' reason='%3'")
                        .arg(result.requestId, result.gameId, retainReason));
        }
    }

    if (!m_activeQuestSheetRequestId.isEmpty()
        && result.requestId == m_activeQuestSheetRequestId
        && m_questSheet != nullptr)
    {
        m_activeQuestSheetRequestId.clear();
        QString retainReason;
        if (!shouldAcceptQuestResultReplacement(m_activeQuestSheetDisplayedResult, result, &retainReason))
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("result_retained component='MainWindow' requestId='%1' gameId='%2' replaced_previous=false surface='sheet' reason='%3'")
                        .arg(result.requestId, result.gameId, retainReason));
        }
        else if (result.success)
        {
            const QuestHelpDisplayContent content = buildQuestHelpDisplayContent(result);
            m_activeQuestSheetDisplayedResult = result;
            m_questSheet->showQuestResult(result.gameTitle,
                                          content.title.isEmpty() ? QStringLiteral("Quest Help") : content.title,
                                          content.description,
                                          content.objective,
                                          content.explanation,
                                          content.youtubeSearchQuery);
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='sheet' state='result'")
                        .arg(result.requestId, result.gameId));
        }
        else
        {
            const QString statusText = result.failureReason == QuestHelpFailureReason::MissingApiKey
                ? QStringLiteral("Add an OpenAI API key before requesting Quest Help.")
                : QStringLiteral("LiveGame could not prepare quest guidance.");
            m_activeQuestSheetDisplayedResult = QuestHelpResult{};
            m_questSheet->showError(QStringLiteral("Quest Help"),
                                    result.gameTitle,
                                    statusText,
                                    true);
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='sheet' state='error' reason='%3'")
                           .arg(result.requestId, result.gameId, result.error));
        }
    }

    publishQuestAssistMissionFromResult(result);

    if (!m_questAssistCardState.visible)
    {
        if (result.requestId == m_embeddedQuestRequestId)
        {
            m_embeddedQuestRequestId.clear();
        }
        return;
    }

    const QuestHelpTarget target = currentQuestHelpTarget();
    if (!target.valid
        || !gameIdentityMatches(result.gameId, result.gameTitle, target.gameId, target.gameTitle))
    {
        return;
    }

    const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(target.gameId);
    const QString currentCacheKey = target.snapshotAvailable
        ? embeddedQuestCacheKey(snapshot.gameId,
                                snapshot.questSignature,
                                snapshot.questStableSignature)
        : QString();
    const bool matchesCurrentQuest = !currentCacheKey.isEmpty() && currentCacheKey == cacheKey;
    const bool matchesPendingRequest = !m_embeddedQuestRequestId.isEmpty()
        && result.requestId == m_embeddedQuestRequestId;
    if (!matchesCurrentQuest && !matchesPendingRequest)
    {
        return;
    }

    if (matchesPendingRequest)
    {
        m_embeddedQuestRequestId.clear();
    }

    if (result.success)
    {
        QString retainReason;
        if (!shouldAcceptQuestResultReplacement(m_embeddedQuestDisplayedResult, result, &retainReason))
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("result_retained component='MainWindow' requestId='%1' gameId='%2' replaced_previous=false surface='embedded' reason='%3'")
                        .arg(result.requestId, result.gameId, retainReason));
            return;
        }
        showEmbeddedQuestResult(result);
        return;
    }

    const bool alreadyShowingQuest = (m_embeddedQuestObjectiveValueLabel != nullptr
                                      && !Utility::normalizeDisplayText(m_embeddedQuestObjectiveValueLabel->text()).isEmpty())
        || (m_embeddedQuestExplanationValueLabel != nullptr
            && !Utility::normalizeDisplayText(m_embeddedQuestExplanationValueLabel->text()).isEmpty());
    if (!alreadyShowingQuest)
    {
        const QString statusText = result.failureReason == QuestHelpFailureReason::MissingApiKey
                ? QStringLiteral("Add an OpenAI API key before requesting Quest Help.")
                : QStringLiteral("LiveGame could not prepare quest guidance.");
        showEmbeddedQuestStatus(target.gameId,
                                snapshot.questSignature,
                                snapshot.questStableSignature,
                                statusText,
                                false);
    }
}

void MainWindow::updateHeroPresentation()
{
    const bool rtl = isArabicTarget(currentTargetLanguage());
    const QString translationText = Utility::normalizeDisplayText(m_liveTranslationText);
    const QString sourceText = Utility::normalizeDisplayText(translationText.isEmpty() ? QString() : m_liveTranslationSourceText);
    const bool showSourceSupportText = !sourceText.isEmpty();

    updatePill(m_heroStateBadge,
               liveStateLabel(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText),
               liveStateTone(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText));

    if (m_currentTranslationLabel != nullptr)
    {
        const bool empty = translationText.isEmpty();
        const bool textChanged = setLabelTextIfChanged(m_currentTranslationLabel, empty ? currentTranslationPlaceholder() : translationText);
        const bool emptyChanged = setBoolPropertyIfChanged(m_currentTranslationLabel, "empty", empty);
        setLayoutDirectionIfChanged(m_currentTranslationLabel, rtl ? Qt::RightToLeft : Qt::LeftToRight);
        setAlignmentIfChanged(m_currentTranslationLabel, Qt::AlignCenter);
        if (emptyChanged)
        {
            repolish(m_currentTranslationLabel);
        }
        if (textChanged && !empty && m_subtitleStage != nullptr)
        {
            m_subtitleStage->playArrival();
        }
    }

    const bool requested = m_sessionState != nullptr && m_sessionState->pipelineRequested();
    applyOfficialIcon(m_primaryControlButton,
                      requested ? QStringLiteral("icons/stop.svg") : QStringLiteral("icons/play.svg"),
                      QSize(20, 20));
    if (m_currentSourceLabel != nullptr)
    {
        setVisibilityIfChanged(m_currentSourceLabel, showSourceSupportText);
        if (showSourceSupportText)
        {
            setLabelTextIfChanged(m_currentSourceLabel, sourceText);
            const bool emptyChanged = setBoolPropertyIfChanged(m_currentSourceLabel, "empty", false);
            setLayoutDirectionIfChanged(m_currentSourceLabel, Qt::LeftToRight);
            setAlignmentIfChanged(m_currentSourceLabel, Qt::AlignCenter);
            if (emptyChanged)
            {
                repolish(m_currentSourceLabel);
            }
        }
    }
}

void MainWindow::updateControlPresentation()
{
    const bool requested = m_sessionState != nullptr && m_sessionState->pipelineRequested();
    if (m_primaryControlButton != nullptr)
    {
        const QString mode = requested ? QStringLiteral("stop") : QStringLiteral("start");
        setButtonTextIfChanged(m_primaryControlButton,
                               requested
                                   ? QStringLiteral("STOP")
                                   : (m_startInteractionPending ? QStringLiteral("...") : QStringLiteral("START")));
        if (setStringPropertyIfChanged(m_primaryControlButton, "mode", mode))
        {
            repolish(m_primaryControlButton);
        }
        setEnabledIfChanged(m_primaryControlButton, requested || !m_startInteractionPending);
    }

    syncAudioInputModeButtons();
    if (m_gameModeButton != nullptr)
    {
        m_gameModeButton->setEnabled(!requested);
    }
    if (m_generalModeButton != nullptr)
    {
        m_generalModeButton->setEnabled(!requested);
    }
    if (m_gameContextLineLabel != nullptr)
    {
        setLabelTextIfChanged(m_gameContextLineLabel,
                              QStringLiteral("Source to %1").arg(currentTargetLanguage()));
    }

    setLabelTextIfChanged(m_controlTitleLabel,
                          controlTitleText(m_sessionState, m_lastRuntimeStatus, m_liveTranslationText));
    setLabelTextIfChanged(m_controlDetailLabel,
                          controlDetailText(m_sessionState,
                                            m_lastRuntimeStatus,
                                            m_liveTranslationText,
                                            m_latestDiagnosticNote,
                                            m_appliedSettings.audioInputMode));
    if (m_audioStatusLabel != nullptr)
    {
        const AudioActivitySnapshot activity = m_sessionState != nullptr
            ? m_sessionState->audioActivity()
            : AudioActivitySnapshot{};
        const bool active = requested || activity.captureActive || m_lastRuntimeStatus.audioCaptureActive;
        const QString status = active
            ? (activity.aboveThreshold ? QStringLiteral("Speech") : QStringLiteral("Listening"))
            : (m_sessionState != nullptr ? serviceStateText(m_sessionState->audioState()) : QStringLiteral("Idle"));
        setLabelTextIfChanged(m_audioStatusLabel, QStringLiteral("AUDIO %1").arg(status));
    }
    if (m_sttStatusLabel != nullptr)
    {
        if (m_sttStatusLabel->objectName() == QStringLiteral("contextStatusLabel"))
        {
            const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
            setLabelTextIfChanged(m_sttStatusLabel,
                                  hasUsableContentState(presentationStatus)
                                      ? QStringLiteral("CTX Ready")
                                      : QStringLiteral("CTX -"));
        }
        else
        {
            setLabelTextIfChanged(m_sttStatusLabel,
                                  QStringLiteral("STT %1")
                                      .arg(m_sessionState != nullptr
                                               ? serviceStateText(m_sessionState->sttState())
                                               : QStringLiteral("Idle")));
        }
    }
    if (m_aiStatusLabel != nullptr)
    {
        setLabelTextIfChanged(m_aiStatusLabel,
                              QStringLiteral("AI %1")
                                  .arg(m_sessionState != nullptr
                                           ? serviceStateText(m_sessionState->translationState(), QStringLiteral("Translating"))
                                           : QStringLiteral("Idle")));
    }
    if (m_overlayStatusLabel != nullptr)
    {
        QString overlayText = QStringLiteral("Ready");
        if (m_sessionState != nullptr && m_sessionState->overlayVisible())
        {
            overlayText = QStringLiteral("Visible");
        }
        else if (m_sessionState != nullptr && m_sessionState->overlayState() == ServiceState::Starting)
        {
            const QString detail = m_sessionState->overlayDetail().trimmed();
            overlayText = detail.isEmpty() ? QStringLiteral("Submitted") : detail;
        }
        else if (m_sessionState != nullptr)
        {
            overlayText = serviceStateText(m_sessionState->overlayState(), QStringLiteral("Ready"));
        }
        setLabelTextIfChanged(m_overlayStatusLabel, QStringLiteral("OVL %1").arg(overlayText));
    }
    if (m_audioMeterWidget != nullptr)
    {
        const AudioActivitySnapshot activity = m_sessionState != nullptr
            ? m_sessionState->audioActivity()
            : AudioActivitySnapshot{};
        m_audioMeterWidget->setActivity(activity, requested || activity.captureActive || m_lastRuntimeStatus.audioCaptureActive);
    }
    if (m_languageControlButton != nullptr)
    {
        setButtonTextIfChanged(m_languageControlButton, currentTargetLanguage());
    }
    if (m_overlayControlButton != nullptr)
    {
        setButtonTextIfChanged(m_overlayControlButton,
                               (m_sessionState != nullptr && m_sessionState->overlayVisible())
                                   ? QStringLiteral("Overlay On")
                                   : QStringLiteral("Overlay"));
    }
}

void MainWindow::updateBrandPresentation()
{
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    if (m_windowRoot != nullptr)
    {
        static_cast<ChameleonBackdropWidget *>(m_windowRoot)->setRuntimeStatus(presentationStatus);
    }
    if (m_chameleonModeController != nullptr)
    {
        m_chameleonModeController->updateRuntimeStatus(presentationStatus);
    }
    const ChameleonThemePack &pack = resolvedChameleonPack();

    if (m_mascotArtWidget != nullptr)
    {
        const bool active = (m_sessionState != nullptr && m_sessionState->pipelineRequested())
            || !m_liveTranslationText.trimmed().isEmpty()
            || presentationStatus.activeContentType == RuntimeContentType::Game;
        const bool performanceConstrained = !isVisible() || isMinimized();
        m_mascotArtWidget->setActive(active);
        m_mascotArtWidget->setPerformanceConstrained(performanceConstrained || m_workspaceInteractionPerformanceMode);
    }

    if (m_identityGameTitleLabel != nullptr)
    {
        setLabelTextIfChanged(m_identityGameTitleLabel, identityTitleText(presentationStatus, pack));
    }
    if (m_identityGameSubtitleLabel != nullptr)
    {
        setLabelTextIfChanged(m_identityGameSubtitleLabel, identitySubtitleText(presentationStatus, pack));
    }
    if (m_mascotCaptionLabel != nullptr)
    {
        setLabelTextIfChanged(m_mascotCaptionLabel,
                              mascotCaptionText(m_sessionState,
                                                presentationStatus,
                                                m_liveTranslationText));
    }
    if (m_brandCaptionLabel != nullptr)
    {
        const bool modernDesktopActive = m_windowRoot != nullptr
            && m_windowRoot->findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr;
        setLabelTextIfChanged(m_brandCaptionLabel,
                              modernDesktopActive
                                  ? QStringLiteral("Desktop companion")
                                  : identityBrandCaptionText(presentationStatus, pack));
    }
}

void MainWindow::applyChameleonPack(const ChameleonThemePack &pack)
{
    if (!pack.isValid())
    {
        return;
    }

    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("main_window_apply packId='%1' gameId='%2' artwork0='%3'")
                 .arg(pack.packId,
                      pack.gameId,
                      pack.artworkPaths.isEmpty() ? QString() : pack.artworkPaths.first()));
    m_appliedChameleonPackId = pack.packId;

    if (m_subtitleStage != nullptr)
    {
        m_subtitleStage->setThemePack(pack);
    }
    if (m_questSheet != nullptr)
    {
        m_questSheet->setThemePack(pack);
    }
    if (m_aboutSheet != nullptr)
    {
        m_aboutSheet->setThemePack(pack);
    }

    if (m_windowRoot != nullptr)
    {
        if (auto *backdrop = dynamic_cast<ChameleonBackdropWidget *>(m_windowRoot))
        {
            backdrop->setThemePack(pack);
        }
    }
    // The desktop workspace uses painted/card widgets for these surfaces.
    if (m_identityCard != nullptr)
    {
        if (auto *identityPanel = dynamic_cast<ChameleonPanelFrame *>(m_identityCard))
        {
            identityPanel->setThemePack(pack);
        }
    }

    if (m_mascotArtWidget != nullptr)
    {
        m_mascotArtWidget->applyThemePack(pack);
    }

    refreshActionButtonStyles(pack);
    refreshPillStyles();
    applyDesktopTheme();

    const auto applySurfaceStyle = [&pack](QFrame *frame,
                                           const QColor &edgeColor,
                                           const QColor &startColor,
                                           const QColor &midColor,
                                           const QColor &endColor,
                                           const qreal radius,
                                           const qreal borderOpacity) {
        if (frame == nullptr)
        {
            return;
        }

        frame->setStyleSheet(
            QStringLiteral(
                "QFrame#%1 {"
                "border-radius: %2px;"
                "border: 1px solid %3;"
                "background: qlineargradient(x1:0, y1:0, x2:0, y2:1,"
                "stop:0 %4,"
                "stop:0.52 %5,"
                "stop:1 %6);"
                "}")
                .arg(frame->objectName())
                .arg(radius, 0, 'f', 0)
                .arg(rgbaCss(edgeColor, borderOpacity))
                .arg(rgbaCss(startColor, 0.97))
                .arg(rgbaCss(midColor, 0.98))
                .arg(rgbaCss(endColor, 0.99)));
    };

    const auto applyTransparentFrameStyle = [](QFrame *frame) {
        if (frame != nullptr)
        {
            frame->setStyleSheet(
                QStringLiteral("QFrame#%1 { border: 0; background: transparent; border-radius: 0; }")
                    .arg(frame->objectName()));
        }
    };
    applyTransparentFrameStyle(m_heroStageFrame);
    applyTransparentFrameStyle(m_heroSupportShelf);

    if (m_identityActionShelf != nullptr)
    {
        m_identityActionShelf->setStyleSheet(
            QStringLiteral(
                "QFrame#identityActionShelf {"
                "border-radius: 0;"
                "border: 0;"
                "border-top: 1px solid %1;"
                "background: transparent;"
                "}")
                .arg(rgbaCss(mixColors(pack.accent.rim, pack.accent.highlight, 0.18), 0.20)));
    }

    applySurfaceStyle(m_embeddedQuestCard,
                      mixColors(pack.accent.highlight, pack.accent.rim, 0.22),
                      mixColors(pack.accent.plaqueStart, QColor(21, 27, 39), 0.28),
                      mixColors(pack.accent.plaqueEnd, QColor(14, 18, 28), 0.28),
                      mixColors(pack.accent.plaqueEnd, QColor(9, 12, 20), 0.36),
                      8.0,
                      0.14);

    applySurfaceStyle(m_identityDisplayFrame,
                      mixColors(pack.accent.rim, pack.accent.highlight, 0.16),
                      mixColors(pack.accent.plaqueStart, QColor(16, 21, 32), 0.38),
                      mixColors(pack.accent.plaqueEnd, QColor(11, 15, 24), 0.42),
                      mixColors(pack.accent.plaqueEnd, QColor(7, 10, 18), 0.52),
                      22.0,
                      0.22);

    const auto setTextColor = [](QLabel *label, const QColor &color) {
        if (label != nullptr)
        {
            label->setStyleSheet(QStringLiteral("color: %1;").arg(rgbCss(color)));
        }
    };

    const bool modernDesktopActive = m_windowRoot != nullptr
        && m_windowRoot->findChild<QFrame *>(QStringLiteral("livegameRoot")) != nullptr;
    setTextColor(m_contentTitleLabel,
                 modernDesktopActive ? QColor(QStringLiteral("#F5F7FA")) : pack.accent.textPrimary);
    setTextColor(m_contentSubtitleLabel,
                 modernDesktopActive ? QColor(QStringLiteral("#B6C0CF")) : pack.accent.textSecondary.lighter(108));
    if (m_currentTranslationLabel != nullptr)
    {
        m_currentTranslationLabel->setStyleSheet(
            QStringLiteral(
                "QLabel#heroTranslation { color: %1; font-size: 50pt; font-weight: 850; }"
                "QLabel#heroTranslation[empty=\"true\"] { color: %2; font-size: 16pt; font-weight: 650; }")
                .arg(modernDesktopActive ? QStringLiteral("#F5F7FA") : rgbCss(pack.accent.textPrimary),
                     modernDesktopActive ? QStringLiteral("#7F8A9D")
                                         : rgbCss(mixColors(pack.accent.textSecondary, QColor(120, 134, 154), 0.34))));
    }
    if (m_currentSourceLabel != nullptr && m_subtitleStage == nullptr)
    {
        m_currentSourceLabel->setStyleSheet(
            QStringLiteral(
                "QLabel#heroSource { color: %1; }"
                "QLabel#heroSource[empty=\"true\"] { color: %2; }")
                .arg(rgbCss(pack.accent.textSecondary.lighter(108)),
                     rgbCss(mixColors(pack.accent.textSecondary, QColor(116, 128, 148), 0.50))));
    }
    setTextColor(m_controlTitleLabel, modernDesktopActive ? QColor(QStringLiteral("#F5F7FA")) : pack.accent.textPrimary);
    setTextColor(m_controlDetailLabel, modernDesktopActive ? QColor(QStringLiteral("#B6C0CF")) : pack.accent.textSecondary);
    setTextColor(m_identityGameTitleLabel, pack.accent.textPrimary);
    setTextColor(m_identityGameSubtitleLabel, pack.accent.textSecondary.lighter(108));
    setTextColor(m_embeddedQuestStatusLabel, pack.accent.textSecondary.lighter(104));
    setTextColor(m_embeddedQuestObjectiveCaptionLabel, pack.accent.textSecondary.lighter(116));
    setTextColor(m_embeddedQuestObjectiveValueLabel, pack.accent.textPrimary);
    setTextColor(m_embeddedQuestExplanationCaptionLabel, pack.accent.textSecondary.lighter(116));
    setTextColor(m_embeddedQuestExplanationValueLabel, pack.accent.textSecondary.lighter(106));
    setTextColor(m_brandWordmarkLabel,
                 modernDesktopActive ? QColor(QStringLiteral("#F5F7FA")) : pack.accent.textPrimary);
    setTextColor(m_brandCaptionLabel, modernDesktopActive ? QColor(QStringLiteral("#B6C0CF")) : pack.accent.textSecondary);
    setTextColor(m_mascotCaptionLabel, pack.accent.textSecondary.lighter(110));

    if (QWidget *root = centralWidget())
    {
        for (QLabel *sideBrand : root->findChildren<QLabel *>(QStringLiteral("sideBrandMark")))
        {
            sideBrand->setStyleSheet(QStringLiteral(
                                         "QLabel#sideBrandMark {"
                                         "border-radius: 16px;"
                                         "font-size: 14pt;"
                                         "font-weight: 850;"
                                         "color: %1;"
                                         "background: %2;"
                                         "border: 1px solid %3;"
                                         "}")
                                         .arg(rgbCss(pack.accent.textPrimary),
                                              rgbaCss(mixColors(pack.accent.primary, pack.accent.highlight, 0.14), 0.22),
                                              rgbaCss(mixColors(pack.accent.rim, pack.accent.highlight, 0.18), 0.28)));
        }

        for (QLabel *label : root->findChildren<QLabel *>(QStringLiteral("sideBrandTitle")))
        {
            setTextColor(label, pack.accent.textPrimary);
        }

        for (QLabel *label : root->findChildren<QLabel *>(QStringLiteral("topBarCaption")))
        {
            setTextColor(label, pack.accent.textSecondary);
        }

        for (QLabel *eyebrow : root->findChildren<QLabel *>(QStringLiteral("sectionEyebrow")))
        {
            setTextColor(eyebrow, pack.accent.textSecondary.lighter(116));
        }

        for (QLabel *hint : root->findChildren<QLabel *>(QStringLiteral("historyHint")))
        {
            setTextColor(hint, pack.accent.textSecondary.lighter(104));
        }

        for (QLabel *emptyLabel : root->findChildren<QLabel *>(QStringLiteral("historyEmpty")))
        {
            setTextColor(emptyLabel, pack.accent.textSecondary.lighter(102));
        }

        for (QFrame *entryCard : root->findChildren<QFrame *>(QStringLiteral("historyEntry")))
        {
            applyHistoryEntryTheme(entryCard, pack);
        }

        for (QFrame *waveStrip : root->findChildren<QFrame *>(QStringLiteral("idleWaveStrip")))
        {
            waveStrip->setStyleSheet(
                QStringLiteral(
                    "QFrame#idleWaveStrip {"
                    "border: 0;"
                    "border-radius: 1px;"
                    "background: qlineargradient(x1:0, y1:0, x2:1, y2:0,"
                    "stop:0 rgba(255, 255, 255, 0),"
                    "stop:0.22 %1,"
                    "stop:0.50 %2,"
                    "stop:0.78 %1,"
                    "stop:1 rgba(255, 255, 255, 0));"
                    "}")
                    .arg(rgbaCss(pack.accent.primary, 0.18),
                         rgbaCss(pack.accent.highlight, 0.40)));
        }
    }
}

void MainWindow::updateHistoryView()
{
    const bool showDebugSourceText = qEnvironmentVariableIsSet("LIVEGAME_AUDIT_LOGS")
        || qEnvironmentVariableIsSet("LIVEGAME_DEBUG_HISTORY_SOURCE");
    const QVector<TranslationHistoryItem> &visibleHistory = backendTranslationFeedUiEnabled()
        ? m_backendTranslationFeedHistory
        : m_translationHistory;
    if (m_historyHintLabel != nullptr
        && m_historyHintLabel->objectName() == QStringLiteral("nativeTranslationCountValue"))
    {
        setLabelTextIfChanged(m_historyHintLabel, QString::number(visibleHistory.size()));
    }

    if (m_historyListLayout == nullptr)
    {
        return;
    }

    clearLayout(m_historyListLayout);

    const bool nativeFeedActive = m_historyCard != nullptr
        && m_historyCard->property("nativeTranscriptPane").toBool();

    if (visibleHistory.isEmpty())
    {
        auto *emptyLabel = new QLabel(safeUiLabelText(historyEmptyPlaceholder()), m_historyViewport);
        emptyLabel->setObjectName(nativeFeedActive ? QStringLiteral("NativeTranscriptEmpty") : QStringLiteral("historyEmpty"));
        emptyLabel->setWordWrap(true);
        emptyLabel->setAlignment(Qt::AlignCenter);
        if (!nativeFeedActive)
        {
            emptyLabel->setStyleSheet(QStringLiteral("color: %1;").arg(rgbCss(resolvedChameleonPack().accent.textSecondary.lighter(102))));
        }
        m_historyListLayout->addWidget(emptyLabel);
        m_historyListLayout->addStretch(1);
        return;
    }

    const bool rtl = isArabicTarget(currentTargetLanguage());
    for (int index = 0; index < visibleHistory.size(); ++index)
    {
        const TranslationHistoryItem &item = visibleHistory.at(index);
        auto *entryCard = makeCard(nativeFeedActive
                                       ? QStringLiteral("NativeTranscriptRow")
                                       : QStringLiteral("historyEntry"));
        entryCard->setProperty("fresh", index == 0);
        if (!nativeFeedActive)
        {
            applyHistoryEntryTheme(entryCard, resolvedChameleonPack());
        }

        auto *entryLayout = new QVBoxLayout(entryCard);
        entryLayout->setContentsMargins(nativeFeedActive ? 0 : 18,
                                        nativeFeedActive ? 7 : 16,
                                        nativeFeedActive ? 0 : 18,
                                        nativeFeedActive ? 7 : 16);
        entryLayout->setSpacing(nativeFeedActive ? 4 : 8);

        QStringList metaParts;
        if (!item.timestamp.trimmed().isEmpty())
        {
            metaParts.append(item.timestamp.trimmed());
        }
        if (!item.contextTitle.trimmed().isEmpty())
        {
            metaParts.append(item.contextTitle.trimmed());
        }
        if (nativeFeedActive)
        {
            auto *metaRow = new QHBoxLayout;
            metaRow->setContentsMargins(0, 0, 0, 0);
            metaRow->setSpacing(6);
            const auto makeBadge = [entryCard](const QString &text, const QString &role) {
                auto *badge = new QLabel(text, entryCard);
                badge->setObjectName(QStringLiteral("languageBadge"));
                badge->setProperty("badgeRole", role);
                badge->setAlignment(Qt::AlignCenter);
                badge->setMinimumHeight(24);
                badge->setMinimumWidth(38);
                return badge;
            };
            metaRow->addWidget(makeBadge(QStringLiteral("EN"), QStringLiteral("source")));
            metaRow->addWidget(makeBadge(isArabicTarget(currentTargetLanguage()) ? QStringLiteral("AR") : currentTargetLanguage().left(2).toUpper(),
                                         QStringLiteral("target")));
            metaRow->addWidget(makeBadge(QStringLiteral("Conf --"), QStringLiteral("confidence")));
            auto *metaLabel = new QLabel(metaParts.join(QStringLiteral("  /  ")), entryCard);
            metaLabel->setObjectName(QStringLiteral("NativeTranscriptMeta"));
            metaLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            metaRow->addWidget(metaLabel, 1);
            entryLayout->addLayout(metaRow);
        }
        else
        {
            auto *metaLabel = new QLabel(metaParts.join(QStringLiteral("  /  ")), entryCard);
            metaLabel->setObjectName(QStringLiteral("historyMeta"));
            metaLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            entryLayout->addWidget(metaLabel);
        }

        auto *translationLabel = new QLabel(safeUiLabelText(item.translation), entryCard);
        translationLabel->setObjectName(nativeFeedActive ? QStringLiteral("NativeTranscriptText") : QStringLiteral("historyTranslation"));
        translationLabel->setWordWrap(true);
        translationLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        translationLabel->setLayoutDirection(rtl ? Qt::RightToLeft : Qt::LeftToRight);
        translationLabel->setAlignment((rtl ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignTop);
        entryLayout->addWidget(translationLabel);

        if (showDebugSourceText && !item.source.trimmed().isEmpty())
        {
            auto *sourceLabel = new QLabel(safeUiLabelText(item.source), entryCard);
            sourceLabel->setObjectName(nativeFeedActive ? QStringLiteral("NativeTranscriptSource") : QStringLiteral("historySource"));
            sourceLabel->setWordWrap(true);
            sourceLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
            sourceLabel->setLayoutDirection(Qt::LeftToRight);
            sourceLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            sourceLabel->setProperty("empty", false);
            entryLayout->addWidget(sourceLabel);
        }

        if (nativeFeedActive && correctionCaptureUiEnabled() && !item.feedEntryId.trimmed().isEmpty())
        {
            auto *correctionRow = new QHBoxLayout;
            correctionRow->setContentsMargins(0, 2, 0, 0);
            correctionRow->setSpacing(8);

            const QString statusText = item.hasAcceptedCorrection
                ? QStringLiteral("Corrected")
                : item.correctionPending ? QStringLiteral("Correction pending") : QStringLiteral("Uncorrected");
            auto *statusLabel = new QLabel(statusText, entryCard);
            statusLabel->setObjectName(QStringLiteral("NativeTranscriptCorrectionStatus"));
            statusLabel->setProperty("correctionStatus", item.correctionStatus);
            statusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            correctionRow->addWidget(statusLabel, 1);

            auto *correctButton = new QPushButton(item.hasAcceptedCorrection ? QStringLiteral("Edit correction")
                                                                             : QStringLiteral("Correct"),
                                                  entryCard);
            correctButton->setObjectName(QStringLiteral("NativeTranscriptCorrectButton"));
            correctButton->setMinimumHeight(28);
            correctButton->setProperty("feedEntryId", item.feedEntryId);
            correctButton->setProperty("subtitleUnitId", item.subtitleUnitId);
            correctButton->setProperty("logicalRequestId", item.logicalRequestId);
            connect(correctButton, &QPushButton::clicked, this, [this, item]() {
                openCorrectionDialogForHistoryItem(item);
            });
            correctionRow->addWidget(correctButton, 0);
            entryLayout->addLayout(correctionRow);
        }

        m_historyListLayout->addWidget(entryCard);
    }

    m_historyListLayout->addStretch(1);
}

bool MainWindow::backendTranslationFeedUiEnabled() const
{
    return m_appliedSettings.companionFeatureFlags.translationFeed;
}

bool MainWindow::correctionCaptureUiEnabled() const
{
    return m_appliedSettings.companionFeatureFlags.translationFeed
        && m_appliedSettings.companionFeatureFlags.userCorrections;
}

void MainWindow::handleTranslationFeedSnapshotChanged(const TranslationFeedSnapshot &snapshot)
{
    if (!backendTranslationFeedUiEnabled())
    {
        return;
    }

    TranslationFeedReadbackResult readback;
    readback.enabled = true;
    readback.published = true;
    readback.reason = QStringLiteral("session_state_snapshot");
    readback.consumer = QStringLiteral("MainWindow");
    readback.currentFeedSize = snapshot.size();
    readback.entries = snapshot;

    const TranslationFeedUiAdapter adapter;
    const TranslationFeedUiAdapterResult result =
        adapter.buildRows(readback, true, QStringLiteral("MainWindow"));
    if (!result.rendered)
    {
        return;
    }

    applyBackendTranslationFeedRows(result.rows);
}

void MainWindow::applyBackendTranslationFeedRows(const QVector<TranslationFeedUiRow> &rows)
{
    QVector<TranslationHistoryItem> history;
    history.reserve(rows.size());
    for (const TranslationFeedUiRow &row : rows)
    {
        const QString normalizedTranslation = Utility::normalizeDisplayText(row.translation);
        if (!isMeaningfulHistoryLine(normalizedTranslation))
        {
            continue;
        }

        TranslationHistoryItem item;
        item.translation = normalizedTranslation;
        item.source = Utility::normalizeDisplayText(row.source);
        item.feedEntryId = row.feedEntryId.trimmed();
        item.logicalRequestId = row.logicalRequestId.trimmed();
        item.subtitleUnitId = row.subtitleUnitId.trimmed();
        item.correctionId = row.correctionId.trimmed();
        item.correctionStatus = row.correctionStatus.trimmed().isEmpty()
            ? QStringLiteral("none")
            : row.correctionStatus.trimmed();
        item.correctionPending = row.correctionPending;
        item.hasAcceptedCorrection = row.hasAcceptedCorrection;
        item.sourceHash = historyIntegrityHash(item.source);
        item.sequence = row.sequence;
        item.finalPresentation = row.finalPresentation;
        item.timestamp = row.timestamp;
        item.contextTitle = row.contextTitle;
        history.append(item);
    }

    m_backendTranslationFeedHistory = history;
    updateHistoryView();
}

void MainWindow::openCorrectionDialogForHistoryItem(const TranslationHistoryItem &item)
{
    if (!correctionCaptureUiEnabled())
    {
        logCorrectionUiEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UI_SKIPPED"),
                             false,
                             QStringLiteral("feature_flag_disabled"),
                             item.feedEntryId,
                             item.subtitleUnitId,
                             item.logicalRequestId);
        return;
    }
    if (item.feedEntryId.trimmed().isEmpty())
    {
        logCorrectionUiEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UI_SKIPPED"),
                             true,
                             QStringLiteral("missing_feed_entry_id"),
                             item.feedEntryId,
                             item.subtitleUnitId,
                             item.logicalRequestId);
        return;
    }

    logCorrectionUiEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UI_OPENED"),
                         true,
                         QStringLiteral("dialog_opened"),
                         item.feedEntryId,
                         item.subtitleUnitId,
                         item.logicalRequestId,
                         item.correctionId);

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Correct Translation"));
    dialog.setModal(true);
    dialog.setMinimumWidth(520);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(18, 18, 18, 18);
    layout->setSpacing(10);

    auto *sourceTitle = new QLabel(QStringLiteral("Source"), &dialog);
    sourceTitle->setObjectName(QStringLiteral("CorrectionDialogSourceTitle"));
    layout->addWidget(sourceTitle);
    auto *sourceText = new QLabel(safeUiLabelText(item.source), &dialog);
    sourceText->setObjectName(QStringLiteral("CorrectionDialogSourceText"));
    sourceText->setWordWrap(true);
    sourceText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    sourceText->setLayoutDirection(Qt::LeftToRight);
    layout->addWidget(sourceText);

    auto *currentTitle = new QLabel(QStringLiteral("Current translation"), &dialog);
    currentTitle->setObjectName(QStringLiteral("CorrectionDialogCurrentTitle"));
    layout->addWidget(currentTitle);
    auto *currentText = new QLabel(safeUiLabelText(item.translation), &dialog);
    currentText->setObjectName(QStringLiteral("CorrectionDialogCurrentText"));
    currentText->setWordWrap(true);
    currentText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    currentText->setLayoutDirection(isArabicTarget(currentTargetLanguage()) ? Qt::RightToLeft : Qt::LeftToRight);
    currentText->setAlignment((isArabicTarget(currentTargetLanguage()) ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignTop);
    layout->addWidget(currentText);

    auto *correctedTitle = new QLabel(QStringLiteral("Corrected translation"), &dialog);
    correctedTitle->setObjectName(QStringLiteral("CorrectionDialogCorrectedTitle"));
    layout->addWidget(correctedTitle);
    auto *correctedEdit = new QPlainTextEdit(&dialog);
    correctedEdit->setObjectName(QStringLiteral("CorrectionDialogCorrectedText"));
    correctedEdit->setPlainText(item.translation);
    correctedEdit->setMinimumHeight(92);
    correctedEdit->setLayoutDirection(isArabicTarget(currentTargetLanguage()) ? Qt::RightToLeft : Qt::LeftToRight);
    layout->addWidget(correctedEdit);

    auto *errorLabel = new QLabel(&dialog);
    errorLabel->setObjectName(QStringLiteral("CorrectionDialogError"));
    errorLabel->setWordWrap(true);
    errorLabel->setVisible(false);
    layout->addWidget(errorLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        const QString corrected = Utility::normalizeDisplayText(correctedEdit->toPlainText());
        if (corrected.trimmed().isEmpty())
        {
            errorLabel->setText(QStringLiteral("Corrected translation cannot be empty."));
            errorLabel->setVisible(true);
            return;
        }

        TranslationCorrectionCaptureRequest request;
        request.feedEntryId = item.feedEntryId;
        request.subtitleUnitId = item.subtitleUnitId;
        request.logicalRequestId = item.logicalRequestId;
        request.correctedTranslatedText = corrected;
        request.status = QStringLiteral("accepted");
        logCorrectionUiEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UI_SUBMITTED"),
                             true,
                             QStringLiteral("submitted"),
                             item.feedEntryId,
                             item.subtitleUnitId,
                             item.logicalRequestId,
                             item.correctionId,
                             false,
                             corrected.size());
        emit correctionCaptureRequested(request);
        dialog.accept();
    });

    dialog.exec();
}

void MainWindow::handleCorrectionCaptureResult(const TranslationCorrectionCaptureResult &result)
{
    logCorrectionUiEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_UI_RESULT"),
                         correctionCaptureUiEnabled(),
                         result.reason,
                         result.feedEntryId,
                         QString(),
                         QString(),
                         result.correctionId,
                         result.success);
}

void MainWindow::updateRuntimeStatus(const RuntimeStatusSnapshot &snapshot)
{
    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("main_window_runtime_status activeGameId='%1' displayName='%2' contentType=%3 appliedPackBefore='%4'")
                 .arg(snapshot.activeGameId,
                      snapshot.activeGameDisplayName,
                      QString::number(static_cast<int>(snapshot.activeContentType)),
                      m_appliedChameleonPackId));
    const RuntimeStatusSnapshot normalizedSnapshot = normalizedGamePresentationStatus(snapshot);
    m_lastRuntimeStatus = normalizedSnapshot;
    if (m_gamePacksView != nullptr)
    {
        const QString executablePath = !normalizedSnapshot.rememberedGameExecutablePath.trimmed().isEmpty()
            ? normalizedSnapshot.rememberedGameExecutablePath.trimmed()
            : normalizedSnapshot.foregroundExecutablePath.trimmed();
        m_gamePacksView->setDetectedGamePath(executablePath);
    }
    syncPersistentContentState(normalizedSnapshot);
    scheduleQuestSnapshotRefresh(normalizedSnapshot);
    refreshUiState();
}

void MainWindow::handleQuestOcrEvidenceReady(const QuestOcrEvidence &evidence)
{
    const QString requestId = evidence.requestId.trimmed();
    const qint64 arrivedAtMs = QDateTime::currentMSecsSinceEpoch();
    if (requestId.isEmpty())
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ui_drop component='MainWindow' requestId='' gameId='%1' reason='missing_ocr_request_id'")
                       .arg(evidence.gameId));
        return;
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("ocr_result_arrived component='MainWindow' requestId='%1' gameId='%2' priority='%3' lifecycle='%4' valid=%5 reason='%6' queued_ms=%7 dispatchedAtMs=%8 completedAtMs=%9 arrivedAtMs=%10 pendingRequestId='%11' timedOut=%12")
                .arg(requestId,
                     evidence.gameId,
                     evidence.requestPriority == QuestOcrRequestPriority::UserInitiated ? QStringLiteral("user") : QStringLiteral("background"),
                     QString::number(static_cast<int>(evidence.lifecycleState)),
                     evidence.valid ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.rejectionReason,
                     QString::number(evidence.queueWaitMs),
                     QString::number(evidence.dispatchedAtMs),
                     QString::number(evidence.completedAtMs),
                     QString::number(arrivedAtMs),
                     m_pendingQuestHelpOcrRequestId,
                     m_pendingQuestHelpOcrTimedOut ? QStringLiteral("true") : QStringLiteral("false")));

    if (requestId.startsWith(QStringLiteral("quest_assist_")))
    {
        logInfo(QStringLiteral("QuestAssist"),
                QStringLiteral("QUEST_ASSIST_OCR_ROUTED_TO_CONTROLLER requestId='%1' gameId='%2'")
                    .arg(requestId, evidence.gameId));
        return;
    }

    if (requestId == m_backgroundQuestSnapshotRequestId)
    {
        m_backgroundQuestSnapshotRequestId.clear();
        if (evidence.visualFingerprintUnchanged)
        {
            const QString gameKey = Utility::normalizeComparableText(evidence.gameId);
            if (!gameKey.isEmpty())
            {
                m_lastMonitorVisualFingerprintByGame.insert(gameKey, evidence.visualFingerprint);
            }
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("same_signature_skipped component='MainWindow' gameId='%1' signature='%2' reason='visual_fingerprint_unchanged'")
                        .arg(evidence.gameId,
                             m_lastConfirmedQuestSignatureByGame.value(gameKey)));
        }
        else if (evidence.valid)
        {
            storeQuestContextSnapshot(evidence, m_backgroundQuestSnapshotContextLines, true);
        }
        else
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("snapshot_refresh_rejected component='MainWindow' requestId='%1' gameId='%2' reason='%3' layout='%4'")
                        .arg(requestId,
                             evidence.gameId,
                             evidence.rejectionReason,
                             QuestObjectiveExtractor::screenModeName(evidence.screenMode)));
        }
        m_backgroundQuestSnapshotContextLines.clear();
        scheduleQuestSnapshotRefresh(m_lastRuntimeStatus);
        return;
    }

    if (requestId == m_pendingQuestAssistOcrRequestId)
    {
        handleQuestAssistOcrEvidence(evidence);
        return;
    }

    transitionQuestHelpFlow(requestId,
                            evidence.valid ? QuestHelpFlowState::AnalyzingCurrentQuest
                                           : QuestHelpFlowState::OcrRejected,
                            QStringLiteral("ocr_result_received"),
                            evidence.rejectionReason,
                            QuestObjectiveExtractor::screenModeName(evidence.screenMode));

    if (m_cancelledQuestHelpOcrRequestIds.contains(requestId)
        || requestId == m_lastCancelledQuestHelpRequestId)
    {
        m_cancelledQuestHelpOcrRequestIds.removeAll(requestId);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("ui_drop component='MainWindow' requestId='%1' gameId='%2' reason='cancelled_ocr_result' activeRequestId='%3'")
                    .arg(requestId, evidence.gameId, m_pendingQuestHelpOcrRequestId));
        return;
    }

    if (requestId != m_pendingQuestHelpOcrRequestId)
    {
        const QString reason = QStringLiteral("stale_request_superseded");
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("ui_drop component='MainWindow' requestId='%1' gameId='%2' reason='%3' activeRequestId='%4'")
                    .arg(requestId, evidence.gameId, reason, m_pendingQuestHelpOcrRequestId));
        return;
    }

    if (m_questHelpOcrTimeoutTimer != nullptr)
    {
        m_questHelpOcrTimeoutTimer->stop();
    }

    if (m_questHelpDialog == nullptr)
    {
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::Cancelled,
                                QStringLiteral("ui_drop"),
                                QStringLiteral("dialog_unavailable_after_ocr"),
                                QuestObjectiveExtractor::screenModeName(evidence.screenMode));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='ocr' reason='dialog_unavailable_after_ocr'")
                       .arg(requestId, evidence.gameId));
        m_pendingQuestHelpOcrRequestId.clear();
        m_pendingQuestHelpOcrDispatched = false;
        m_pendingQuestHelpOcrTimedOut = false;
        m_pendingQuestHelpOcrDispatchedAtMs = 0;
        return;
    }

    const bool evidenceHasForwardableImage =
        !evidence.questScreenImagePng.isEmpty()
        && !evidence.questScreenImageHash.trimmed().isEmpty()
        && evidence.captureRect.isValid();
    if (!evidence.valid && !evidenceHasForwardableImage)
    {
        QuestHelpTarget target = currentQuestHelpTarget();
        if (target.gameId.isEmpty())
        {
            target.gameId = evidence.gameId.trimmed();
            target.gameTitle = evidence.gameTitle.trimmed();
            target.valid = !target.gameId.trimmed().isEmpty();
        }
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::OcrRejected,
                                QStringLiteral("ocr_rejected"),
                                evidence.rejectionReason,
                                QuestObjectiveExtractor::screenModeName(evidence.screenMode));
        m_questHelpDialog->showQuestReadFailure(target.gameId,
                                                evidence.gameTitle,
                                                questHelpReadFailureText(target, evidence.rejectionReason),
                                                QString(),
                                                evidence.rejectionReason,
                                                requestId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='error' reason='%3'")
                       .arg(requestId, evidence.gameId, evidence.rejectionReason));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='ocr' reason='%3'")
                       .arg(requestId, evidence.gameId, evidence.rejectionReason));
        m_pendingQuestHelpOcrRequestId.clear();
        m_pendingQuestHelpOcrDispatched = false;
        m_pendingQuestHelpOcrTimedOut = false;
        m_pendingQuestHelpOcrDispatchedAtMs = 0;
        scheduleQuestSnapshotRefresh(m_lastRuntimeStatus);
        return;
    }
    if (!evidence.valid && evidenceHasForwardableImage)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("[QUEST_HELP] weak_ocr_forwarded requestId='%1' gameId='%2' reason='%3' image_bytes=%4")
                    .arg(requestId,
                         evidence.gameId,
                         evidence.rejectionReason.trimmed().isEmpty()
                             ? QStringLiteral("local_ocr_weak")
                             : evidence.rejectionReason.trimmed(),
                         QString::number(evidence.questScreenImagePng.size())));
    }

    transitionQuestHelpFlow(requestId,
                            QuestHelpFlowState::AnalyzingCurrentQuest,
                            m_pendingQuestHelpOcrTimedOut ? QStringLiteral("late_ocr_accepted")
                                                          : QStringLiteral("ocr_accepted"),
                            m_pendingQuestHelpOcrTimedOut ? QStringLiteral("accepted_after_timeout")
                                                          : QString(),
                            QuestObjectiveExtractor::screenModeName(evidence.screenMode));
    storeQuestContextSnapshot(evidence, m_pendingQuestHelpContextLines, false);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='analyzing'")
                .arg(requestId, evidence.gameId));
    m_activeQuestSheetRequestId.clear();
    m_questHelpDialog->requestFromEvidence(evidence, m_pendingQuestHelpContextLines);
    m_pendingQuestHelpOcrRequestId.clear();
    m_pendingQuestHelpOcrDispatched = false;
    m_pendingQuestHelpOcrTimedOut = false;
    m_pendingQuestHelpOcrDispatchedAtMs = 0;
    scheduleQuestSnapshotRefresh(m_lastRuntimeStatus);
}

void MainWindow::updateDiagnosticNotes(const DiagnosticEventList &events)
{
    QString latestNote;
    for (auto it = events.crbegin(); it != events.crend(); ++it)
    {
        const QString summary = it->summary.trimmed();
        if (!summary.isEmpty())
        {
            latestNote = summary;
            break;
        }
    }

    if (m_latestDiagnosticNote == latestNote)
    {
        return;
    }

    m_latestDiagnosticNote = latestNote;
    refreshUiState();
}

void MainWindow::transitionQuestHelpFlow(const QString &requestId,
                                         const QuestHelpFlowState state,
                                         const QString &event,
                                         const QString &reason,
                                         const QString &layout,
                                         const QString &cacheKey)
{
    const QString normalizedRequestId = requestId.trimmed();
    if (!normalizedRequestId.isEmpty())
    {
        m_questHelpFlowRequestId = normalizedRequestId;
    }
    else if (state == QuestHelpFlowState::Idle)
    {
        m_questHelpFlowRequestId.clear();
    }

    m_questHelpFlowState = state;

    const QString effectiveRequestId = normalizedRequestId.isEmpty()
        ? m_questHelpFlowRequestId
        : normalizedRequestId;
    const QString effectiveGameId = !m_pendingQuestHelpGameId.trimmed().isEmpty()
        ? m_pendingQuestHelpGameId.trimmed()
        : m_lastRuntimeStatus.activeGameId.trimmed();
    const QString message =
        QStringLiteral("%1 component='MainWindow' requestId='%2' gameId='%3' state='%4' layout='%5' cacheKey='%6' reason='%7'")
            .arg(event.trimmed().isEmpty() ? QStringLiteral("state_transition") : event.trimmed(),
                 effectiveRequestId,
                 effectiveGameId,
                 questHelpFlowStateName(state),
                 layout.trimmed(),
                 cacheKey.trimmed(),
                 reason.trimmed());
    if (state == QuestHelpFlowState::OcrRejected || state == QuestHelpFlowState::ExplanationFailed)
    {
        logWarning(QStringLiteral("QuestHelp"), message);
    }
    else
    {
        logInfo(QStringLiteral("QuestHelp"), message);
    }
}

const ChameleonThemePack &MainWindow::resolvedChameleonPack() const
{
    return m_chameleonModeController != nullptr ? m_chameleonModeController->activePack() : fallbackChameleonPack();
}

void MainWindow::refreshPillStyles()
{
    const ChameleonThemePack &pack = resolvedChameleonPack();
    applyPillTheme(m_contextTypeBadge, pack);
    applyPillTheme(m_contextStateBadge, pack);
    applyPillTheme(m_heroStateBadge, pack);
}

void MainWindow::applyPillTheme(QLabel *pill, const ChameleonThemePack &pack) const
{
    Q_UNUSED(pack)
    if (pill == nullptr)
    {
        return;
    }

    setStyleSheetIfChanged(pill, QString());
}
void MainWindow::refreshActionButtonStyles(const ChameleonThemePack &pack)
{
    Q_UNUSED(pack)
}

void MainWindow::applyHistoryEntryTheme(QFrame *entryCard, const ChameleonThemePack &pack) const
{
    if (entryCard == nullptr)
    {
        return;
    }

    Q_UNUSED(pack)
    setStyleSheetIfChanged(entryCard, QString());
}

void MainWindow::updatePill(QLabel *pill, const QString &text, const QString &tone)
{
    if (pill == nullptr)
    {
        return;
    }

    setLabelTextIfChanged(pill, text);
    if (setStringPropertyIfChanged(pill, "pillTone", tone))
    {
        repolish(pill);
    }
    applyPillTheme(pill, resolvedChameleonPack());
}

void MainWindow::updateSettingsPreview()
{
    if (m_settingsPreviewWidget == nullptr)
    {
        return;
    }

    m_settingsPreviewWidget->applySettings(currentSettings());
}

void MainWindow::handleTranscriptPreviewChanged(const QString &preview)
{
    const QString normalized = Utility::normalizeDisplayText(preview);
    if (m_latestTranscriptText == normalized)
    {
        return;
    }

    m_latestTranscriptText = normalized;
    if (m_liveTranslationText.isEmpty())
    {
        updateHeroPresentation();
    }
}

void MainWindow::handleSubtitlePresentationChanged(const SubtitlePresentationSnapshot &presentation)
{
    const QString normalized = Utility::normalizeDisplayText(presentation.text);
    const QString normalizedSource = Utility::normalizeDisplayText(presentation.sourceText);
    if (m_questAssistController != nullptr)
    {
        m_questAssistController->setSubtitleOverlayActive(!normalized.isEmpty());
    }
    const bool sameLogicalRequest = !m_lastSubtitlePresentation.logicalRequestId.trimmed().isEmpty()
        && !presentation.logicalRequestId.trimmed().isEmpty()
        && m_lastSubtitlePresentation.logicalRequestId.compare(presentation.logicalRequestId, Qt::CaseInsensitive) == 0;
    const bool sameSequence = presentation.sequence > 0
        && m_lastSubtitlePresentation.sequence > 0
        && presentation.sequence == m_lastSubtitlePresentation.sequence;
    const bool sameSubtitleUnit = !m_lastSubtitlePresentation.subtitleUnitId.trimmed().isEmpty()
        && !presentation.subtitleUnitId.trimmed().isEmpty()
        && m_lastSubtitlePresentation.subtitleUnitId.compare(presentation.subtitleUnitId, Qt::CaseInsensitive) == 0;
    const bool continuingChain = sameLogicalRequest || sameSubtitleUnit || sameSequence;

    if (normalized.isEmpty())
    {
        if (isMeaningfulHistoryLine(m_liveTranslationText))
        {
            recordHistoryLine(m_liveTranslationText, m_liveTranslationSourceText, m_lastSubtitlePresentation);
        }
        m_lastSubtitlePresentation = presentation;
        m_liveTranslationText.clear();
        m_liveTranslationSourceText.clear();
        refreshUiState();
        return;
    }

    if (m_liveTranslationText.isEmpty())
    {
        m_lastSubtitlePresentation = presentation;
        m_liveTranslationText = normalized;
        m_liveTranslationSourceText = normalizedSource;
        refreshUiState();
        return;
    }

    if (!continuingChain && shouldPromoteTranslationToHistory(m_liveTranslationText, normalized))
    {
        recordHistoryLine(m_liveTranslationText, m_liveTranslationSourceText, m_lastSubtitlePresentation);
    }

    m_lastSubtitlePresentation = presentation;
    m_liveTranslationText = normalized;
    m_liveTranslationSourceText = normalizedSource;
    refreshUiState();
}

void MainWindow::recordHistoryLine(const QString &translationText,
                                   const QString &sourceText,
                                   const SubtitlePresentationSnapshot &presentation)
{
    if (backendTranslationFeedUiEnabled())
    {
        return;
    }

    const QString normalizedTranslation = Utility::normalizeDisplayText(translationText);
    if (!isMeaningfulHistoryLine(normalizedTranslation))
    {
        return;
    }

    const QString comparable = Utility::normalizeComparableText(normalizedTranslation);
    const QString normalizedSource = Utility::normalizeDisplayText(sourceText);
    const QString sourceHash = historyIntegrityHash(normalizedSource);
    const QString logicalRequestId = presentation.logicalRequestId.trimmed();
    const QString subtitleUnitId = presentation.subtitleUnitId.trimmed();
    int replaceIndex = -1;
    for (int index = 0; index < m_translationHistory.size(); ++index)
    {
        const TranslationHistoryItem &existing = m_translationHistory.at(index);
        const bool sameLogical = !logicalRequestId.isEmpty()
            && !existing.logicalRequestId.trimmed().isEmpty()
            && existing.logicalRequestId.compare(logicalRequestId, Qt::CaseInsensitive) == 0;
        const bool sameUnit = !subtitleUnitId.isEmpty()
            && !existing.subtitleUnitId.trimmed().isEmpty()
            && existing.subtitleUnitId.compare(subtitleUnitId, Qt::CaseInsensitive) == 0;
        const bool sameSequence = presentation.sequence > 0
            && existing.sequence > 0
            && presentation.sequence == existing.sequence;
        const bool sameSource = !sourceHash.isEmpty()
            && !existing.sourceHash.isEmpty()
            && sourceHash == existing.sourceHash;
        const bool sameTranslation = Utility::normalizeComparableText(existing.translation) == comparable;
        if (sameLogical
            || sameUnit
            || sameSequence
            || sameSource
            || (index == 0 && sameTranslation && !isNaturalRepeatableSubtitleLine(normalizedTranslation)))
        {
            replaceIndex = index;
            break;
        }
    }
    if (replaceIndex < 0
        && !m_translationHistory.isEmpty()
        && Utility::normalizeComparableText(m_translationHistory.constFirst().translation) == comparable
        && !isNaturalRepeatableSubtitleLine(normalizedTranslation))
    {
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("[TRANSLATION_HISTORY_UPDATE] action=replace_existing logical_id=%1 reason=front_duplicate")
                    .arg(logicalRequestId.isEmpty() ? QStringLiteral("-") : logicalRequestId));
        return;
    }

    TranslationHistoryItem item;
    item.translation = normalizedTranslation;
    item.source = normalizedSource;
    item.logicalRequestId = logicalRequestId;
    item.subtitleUnitId = subtitleUnitId;
    item.sourceHash = sourceHash;
    item.sequence = presentation.sequence;
    item.finalPresentation = presentation.finalPresentation;
    item.timestamp = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    const RuntimeStatusSnapshot status = stableContentStatus();
    item.contextTitle = hasUsableContentState(status) ? contentTitleText(status) : QString();
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const QString feedHash =
            PipelineDiagnostics::duplicateAuditTextHash(PipelineDiagnostics::normalizeDuplicateAuditText(normalizedTranslation));
        QString previousFeedEvent;
        const bool duplicateFeedRow = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("feed_row"),
            QStringLiteral("%1|%2|%3").arg(logicalRequestId.isEmpty() ? subtitleUnitId : logicalRequestId,
                                           QString::number(presentation.sourceRevision),
                                           feedHash),
            &previousFeedEvent);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), logicalRequestId.isEmpty() ? subtitleUnitId : logicalRequestId);
        fields.insert(QStringLiteral("source_unit_id"), subtitleUnitId);
        fields.insert(QStringLiteral("source_revision"), presentation.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), presentation.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), presentation.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), presentation.revisionId);
        fields.insert(QStringLiteral("feed_item_id"), replaceIndex >= 0 ? QString::number(replaceIndex) : QStringLiteral("new"));
        fields.insert(QStringLiteral("display_unit_id"), subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), presentation.finalPresentation ? QStringLiteral("final") : QStringLiteral("preview"));
        fields.insert(QStringLiteral("action"), replaceIndex >= 0 ? QStringLiteral("replace_existing") : QStringLiteral("append_new"));
        fields.insert(QStringLiteral("append_new_row"), replaceIndex < 0);
        fields.insert(QStringLiteral("update_existing_row"), replaceIndex >= 0);
        fields.insert(QStringLiteral("duplicate_feed_row"), duplicateFeedRow && replaceIndex < 0);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), normalizedTranslation);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("FEED_ITEM_DECISION"), fields);
        if (duplicateFeedRow && replaceIndex < 0)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-FEED-APPEND"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("feed/history"));
            duplicate.insert(QStringLiteral("utterance_id"), logicalRequestId.isEmpty() ? subtitleUnitId : logicalRequestId);
            duplicate.insert(QStringLiteral("source_revision"), presentation.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), presentation.revisionId);
            duplicate.insert(QStringLiteral("display_unit_id"), subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("feed appended a row for an utterance/revision/text hash already seen"));
            duplicate.insert(QStringLiteral("previous_event_id"), previousFeedEvent);
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }
    if (replaceIndex >= 0)
    {
        m_translationHistory.removeAt(replaceIndex);
        m_translationHistory.prepend(item);
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("[TRANSLATION_HISTORY_UPDATE] action=replace_existing logical_id=%1")
                    .arg(logicalRequestId.isEmpty() ? QStringLiteral("-") : logicalRequestId));
    }
    else
    {
        m_translationHistory.prepend(item);
        logInfo(QStringLiteral("SubtitleTiming"),
                QStringLiteral("[TRANSLATION_HISTORY_UPDATE] action=append_new logical_id=%1")
                    .arg(logicalRequestId.isEmpty() ? QStringLiteral("-") : logicalRequestId));
    }

    while (m_translationHistory.size() > kTranslationHistoryCapacity)
    {
        m_translationHistory.removeLast();
    }

    updateHistoryView();
}

bool MainWindow::shouldPromoteTranslationToHistory(const QString &currentText, const QString &nextText) const
{
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    const QString nextComparable = Utility::normalizeComparableText(nextText);
    if (currentComparable.isEmpty()
        || nextComparable.isEmpty()
        || currentComparable == nextComparable)
    {
        return false;
    }

    if (!isMeaningfulHistoryLine(currentText))
    {
        return false;
    }

    return !areComparableLineVariants(currentComparable, nextComparable);
}

QStringList MainWindow::currentQuestHelpContextLines() const
{
    QStringList newestFirstLines;

    const auto appendCandidate = [&newestFirstLines](const QString &candidate) {
        const QString normalized = Utility::normalizeDisplayText(candidate);
        if (!isMeaningfulHistoryLine(normalized))
        {
            return;
        }

        const QString comparable = Utility::normalizeComparableText(normalized);
        if (comparable.isEmpty())
        {
            return;
        }

        for (const QString &existing : newestFirstLines)
        {
            const QString existingComparable = Utility::normalizeComparableText(existing);
            if (existingComparable == comparable
                || areComparableLineVariants(existingComparable, comparable))
            {
                return;
            }
        }

        newestFirstLines.append(normalized);
    };

    appendCandidate(m_liveTranslationText);

    for (const TranslationHistoryItem &item : m_translationHistory)
    {
        if (newestFirstLines.size() >= kQuestHelpMaximumLines)
        {
            break;
        }

        appendCandidate(item.translation);
    }

    QStringList chronologicalLines;
    for (int index = newestFirstLines.size() - 1; index >= 0; --index)
    {
        chronologicalLines.append(newestFirstLines.at(index));
    }

    return chronologicalLines;
}

QPixmap MainWindow::resolveContentIcon(const RuntimeStatusSnapshot &snapshot, int size)
{
    const QString cacheKey = contentIconCacheKey(snapshot, size);
    const auto cached = m_contentIconCache.constFind(cacheKey);
    if (cached != m_contentIconCache.cend())
    {
        return cached.value();
    }

    QPixmap resolved;
    for (const QString &candidate : gameArtworkCandidates(snapshot))
    {
        const QPixmap artwork(candidate);
        if (!artwork.isNull())
        {
            resolved = artwork.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            break;
        }
    }

    if (resolved.isNull())
    {
        const QFileInfo executableInfo(snapshot.foregroundExecutablePath);
        if (executableInfo.exists())
        {
            QFileIconProvider provider;
            const QIcon icon = provider.icon(executableInfo);
            if (!icon.isNull())
            {
                resolved = icon.pixmap(size, size);
            }
        }
    }

    if (resolved.isNull())
    {
        resolved = buildFallbackContentIcon(snapshot, size);
    }

    m_contentIconCache.insert(cacheKey, resolved);
    return resolved;
}

QPixmap MainWindow::buildFallbackContentIcon(const RuntimeStatusSnapshot &snapshot, int size) const
{
    QColor startColor(QStringLiteral("#151C28"));
    QColor endColor(QStringLiteral("#070B13"));
    QColor ringColor(92, 109, 140, 150);

    switch (snapshot.activeContentType)
    {
    case RuntimeContentType::Game:
        startColor = QColor(QStringLiteral("#1A2A3A"));
        endColor = QColor(QStringLiteral("#0A1118"));
        ringColor = QColor(63, 203, 142, 150);
        break;
    case RuntimeContentType::Music:
        startColor = QColor(QStringLiteral("#232C3C"));
        endColor = QColor(QStringLiteral("#10141C"));
        ringColor = QColor(103, 92, 255, 135);
        break;
    case RuntimeContentType::Video:
        startColor = QColor(QStringLiteral("#2A2230"));
        endColor = QColor(QStringLiteral("#121017"));
        ringColor = QColor(232, 108, 108, 135);
        break;
    case RuntimeContentType::General:
        break;
    }

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds = QRectF(1.5, 1.5, size - 3.0, size - 3.0);
    QLinearGradient fill(bounds.topLeft(), bounds.bottomRight());
    fill.setColorAt(0.0, startColor);
    fill.setColorAt(1.0, endColor);
    painter.setBrush(fill);
    painter.setPen(QPen(ringColor, 1.2));
    painter.drawRoundedRect(bounds, size * 0.28, size * 0.28);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(103, 92, 255, 24));
    painter.drawEllipse(QRectF(bounds.left() + (size * 0.18),
                               bounds.top() + (size * 0.12),
                               size * 0.42,
                               size * 0.42));

    QString fallbackIconPath = QStringLiteral("icons/general_mode.svg");
    switch (snapshot.activeContentType)
    {
    case RuntimeContentType::Game:
        fallbackIconPath = QStringLiteral("icons/game_mode.svg");
        break;
    case RuntimeContentType::Video:
        fallbackIconPath = QStringLiteral("icons/world_info.svg");
        break;
    case RuntimeContentType::Music:
        fallbackIconPath = QStringLiteral("icons/status_health.svg");
        break;
    case RuntimeContentType::General:
        fallbackIconPath = QStringLiteral("icons/general_mode.svg");
        break;
    }
    const QSize iconExtent(qRound(size * 0.48), qRound(size * 0.48));
    const QPixmap fallbackIcon = officialIcon(fallbackIconPath).pixmap(iconExtent);
    if (!fallbackIcon.isNull())
    {
        const QPointF iconTopLeft(bounds.center().x() - (fallbackIcon.width() / 2.0),
                                  bounds.center().y() - (fallbackIcon.height() / 2.0));
        painter.drawPixmap(iconTopLeft, fallbackIcon);
        return pixmap;
    }

    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(qRound(size * 0.38));
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(QColor(QStringLiteral("#F5F7FA")));
    painter.drawText(bounds, Qt::AlignCenter, fallbackMonogram(snapshot));

    return pixmap;
}

MainWindow::StoryBriefTarget MainWindow::currentStoryBriefTarget() const
{
    StoryBriefTarget target;
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    const QString latchedGameId = hasKnownGameTitle(presentationStatus)
        ? presentationStatus.activeGameId.trimmed()
        : m_lastRuntimeStatus.rememberedGameId.trimmed();
    const QString latchedGameTitle = hasKnownGameTitle(presentationStatus)
        ? presentationStatus.activeGameDisplayName.trimmed()
        : m_lastRuntimeStatus.rememberedGameDisplayName.trimmed();
    if (latchedGameId.isEmpty() || latchedGameTitle.isEmpty())
    {
        return target;
    }

    target.gameId = latchedGameId;
    target.gameTitle = latchedGameTitle;
    target.valid = true;
    return target;
}

MainWindow::QuestHelpTarget MainWindow::currentQuestHelpTarget() const
{
    QuestHelpTarget target;
    const RuntimeStatusSnapshot presentationStatus = stableContentStatus();
    QString latchedGameId = hasKnownGameTitle(presentationStatus)
        ? presentationStatus.activeGameId.trimmed()
        : m_lastRuntimeStatus.rememberedGameId.trimmed();
    QString latchedGameTitle = hasKnownGameTitle(presentationStatus)
        ? presentationStatus.activeGameDisplayName.trimmed()
        : m_lastRuntimeStatus.rememberedGameDisplayName.trimmed();

    if (latchedGameId.isEmpty() || latchedGameTitle.isEmpty())
    {
        target.unavailableReason = QStringLiteral("app_game_not_latched");
        return target;
    }

    target.gameId = latchedGameId;
    target.gameTitle = latchedGameTitle;
    target.targetWindowHandle = presentationStatus.targetWindowHandle;
    target.targetWindowRect = presentationStatus.targetWindowRect;
    target.targetExecutablePath = !presentationStatus.foregroundExecutablePath.trimmed().isEmpty()
        ? presentationStatus.foregroundExecutablePath.trimmed()
        : m_lastRuntimeStatus.rememberedGameExecutablePath.trimmed();
    const QuestContextSnapshot snapshot = latestQuestSnapshotForGame(latchedGameId);
    target.snapshotAvailable = questContextSnapshotIsFresh(snapshot, kQuestSnapshotFreshnessWindowMs);
    target.liveCaptureAvailable = hasLiveQuestCaptureTarget(latchedGameId);
    target.contextLines = target.snapshotAvailable ? snapshot.contextLines : currentQuestHelpContextLines();
    if (target.contextLines.isEmpty())
    {
        target.contextLines = currentQuestHelpContextLines();
    }
    if (!target.snapshotAvailable && !target.liveCaptureAvailable)
    {
        target.unavailableReason = snapshot.valid
            ? QStringLiteral("snapshot_stale_or_missing")
            : QStringLiteral("no_recent_quest_snapshot");
    }
    target.valid = true;
    return target;
}

QString MainWindow::questHelpButtonToolTip(const QuestHelpTarget &target) const
{
    if (m_questHelpService == nullptr || !m_questHelpService->isAvailable())
    {
        return QStringLiteral("Quest Help needs the explanation service to be available.");
    }

    if (!target.valid)
    {
        return QStringLiteral("Open the active game so Quest Help can inherit its context.");
    }

    if (target.snapshotAvailable && target.liveCaptureAvailable)
    {
        return QStringLiteral("Quest Help can use the latest snapshot or read the live quest screen.");
    }
    if (target.snapshotAvailable)
    {
        return QStringLiteral("Quest Help can use the latest quest snapshot.");
    }
    if (target.liveCaptureAvailable)
    {
        return QStringLiteral("Quest Help can read the live quest screen.");
    }

    return QStringLiteral("Open the quest screen or wait for a fresh quest snapshot.");
}

void MainWindow::completeLogin(const QString &email, const QString &idToken)
{
    qDebug().noquote()
        << QStringLiteral("[LG_STARTUP_WINDOW_DIAG] completeLogin entered email='%1' token_empty=%2 visible_before=%3 window_state_before=0x%4 geometry_before='%5,%6 %7x%8'")
               .arg(email.trimmed(),
                    idToken.trimmed().isEmpty() ? QStringLiteral("true") : QStringLiteral("false"),
                    isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                    QString::number(static_cast<int>(windowState()), 16),
                    QString::number(geometry().x()),
                    QString::number(geometry().y()),
                    QString::number(geometry().width()),
                    QString::number(geometry().height()));

    m_authenticated = true;
    m_authenticatedEmail = email.trimmed();
    m_authenticatedIdToken = idToken.trimmed();
    m_sessionRestorePending = false;

    if (m_loginDialog != nullptr)
    {
        m_loginDialog->hide();
    }

    qDebug().noquote()
        << QStringLiteral("[LG_STARTUP_WINDOW_DIAG] before showNormal visible=%1 window_state=0x%2 geometry='%3,%4 %5x%6'")
               .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                    QString::number(static_cast<int>(windowState()), 16),
                    QString::number(geometry().x()),
                    QString::number(geometry().y()),
                    QString::number(geometry().width()),
                    QString::number(geometry().height()));
    showNormal();
    qDebug().noquote()
        << QStringLiteral("[LG_STARTUP_WINDOW_DIAG] after showNormal visible=%1 window_state=0x%2 geometry='%3,%4 %5x%6' window_handle_present=%7")
               .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                    QString::number(static_cast<int>(windowState()), 16),
                    QString::number(geometry().x()),
                    QString::number(geometry().y()),
                    QString::number(geometry().width()),
                    QString::number(geometry().height()),
                    windowHandle() != nullptr ? QStringLiteral("true") : QStringLiteral("false"));
    raise();
    activateWindow();
    qDebug().noquote()
        << QStringLiteral("[LG_STARTUP_WINDOW_DIAG] after raise_activate visible=%1 active=%2 minimized=%3 geometry='%4,%5 %6x%7'")
               .arg(isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                    isActiveWindow() ? QStringLiteral("true") : QStringLiteral("false"),
                    isMinimized() ? QStringLiteral("true") : QStringLiteral("false"),
                    QString::number(geometry().x()),
                    QString::number(geometry().y()),
                    QString::number(geometry().width()),
                    QString::number(geometry().height()));
}

void MainWindow::handleSessionRestored(bool success, const QString &message, const QString &email, const QString &token)
{
    m_sessionRestorePending = false;
    if (success)
    {
        completeLogin(email, token);
        return;
    }

    if (!message.trimmed().isEmpty())
    {
        logInfo(QStringLiteral("Auth"), message.trimmed());
    }

    openLoginDialog();
}

void MainWindow::openStoryBriefDialog()
{
    if (m_nyraController != nullptr)
    {
        m_nyraController->noteHelping();
    }
    const StoryBriefTarget target = currentStoryBriefTarget();
    if (!target.valid || m_aboutSheet == nullptr)
    {
        return;
    }

    if (m_questSheet != nullptr)
    {
        m_questSheet->closeSheet();
    }

    m_activeStoryBriefGameId = target.gameId.trimmed();
    m_activeStoryBriefGameTitle = target.gameTitle.trimmed();
    m_aboutSheet->showLoading(QStringLiteral("Game Bio"),
                              m_activeStoryBriefGameTitle,
                              QStringLiteral("Preparing the game brief..."));
    m_aboutSheet->openIn(m_windowRoot != nullptr ? m_windowRoot->rect() : rect(),
                         LiveGameSlideOverSheet::Side::Left);

    if (m_storyBriefService != nullptr
        && m_storyBriefService->hasCachedBrief(m_activeStoryBriefGameId, m_activeStoryBriefGameTitle))
    {
        const GameStoryBriefResult cached = m_storyBriefService->cachedBrief(m_activeStoryBriefGameId,
                                                                             m_activeStoryBriefGameTitle);
        m_activeStoryBriefRequestId.clear();
        m_aboutSheet->showStoryBrief(m_activeStoryBriefGameTitle, cached.briefText);
        return;
    }

    m_activeStoryBriefRequestId = m_storyBriefService != nullptr
        ? m_storyBriefService->requestBrief(m_activeStoryBriefGameId, m_activeStoryBriefGameTitle)
        : QString();
    if (m_activeStoryBriefRequestId.trimmed().isEmpty())
    {
        m_aboutSheet->showError(QStringLiteral("Game Bio"),
                                m_activeStoryBriefGameTitle,
                                QStringLiteral("LiveGame could not request the game brief."),
                                true);
    }
}

void MainWindow::handleStoryBriefReady(const GameStoryBriefResult &result)
{
    if (m_aboutSheet == nullptr
        || result.requestId.trimmed().isEmpty()
        || result.requestId != m_activeStoryBriefRequestId)
    {
        return;
    }

    m_activeStoryBriefRequestId.clear();
    if (result.success)
    {
        m_aboutSheet->showStoryBrief(result.gameTitle.trimmed().isEmpty()
                                         ? m_activeStoryBriefGameTitle
                                         : result.gameTitle.trimmed(),
                                     result.briefText);
        return;
    }

    QString message = QStringLiteral("LiveGame could not prepare the game brief. Try again.");
    if (result.failureReason == GameStoryBriefFailureReason::MissingApiKey)
    {
        message = QStringLiteral("Add an OpenAI API key before requesting the game brief.");
    }
    else if (result.failureReason == GameStoryBriefFailureReason::Timeout)
    {
        message = QStringLiteral("The game brief request timed out. Try again.");
    }
    else if (result.failureReason == GameStoryBriefFailureReason::NetworkError)
    {
        message = QStringLiteral("The network request failed while preparing the game brief.");
    }
    m_aboutSheet->showError(QStringLiteral("Game Bio"),
                            m_activeStoryBriefGameTitle,
                            message,
                            true);
}

void MainWindow::openAccountDialog()
{
    if (!m_authenticated)
    {
        hide();
        openLoginDialog();
        return;
    }

    if (m_accountDialog == nullptr)
    {
        return;
    }

    m_accountDialog->openDialog(m_authenticatedEmail);
}

void MainWindow::openLoginDialog()
{
    if (liveGameAuthBypassEnabled())
    {
        if (!m_authenticated)
        {
            logInfo(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_DEV_ONLY_ENABLED"));
            completeLogin(localDevBypassEmail(), localDevBypassToken());
        }
        return;
    }

    if (m_loginDialog == nullptr)
    {
        return;
    }

    if (m_accountDialog != nullptr)
    {
        m_accountDialog->hide();
    }
    if (m_subscriptionDialog != nullptr)
    {
        m_subscriptionDialog->hide();
    }

    m_loginDialog->openDialog();
}

void MainWindow::openSubscriptionDialog()
{
    if (!m_authenticated)
    {
        hide();
        openLoginDialog();
        return;
    }

    if (m_subscriptionDialog == nullptr)
    {
        return;
    }

    m_subscriptionDialog->openDialog();
}

void MainWindow::handleSignOutRequested()
{
    if (m_sessionState != nullptr && m_sessionState->pipelineRequested())
    {
        emit stopRequested();
    }

    if (m_accountDialog != nullptr)
    {
        m_accountDialog->hide();
    }
    if (m_subscriptionDialog != nullptr)
    {
        m_subscriptionDialog->hide();
    }

    if (liveGameAuthBypassEnabled())
    {
        logInfo(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_DEV_ONLY_ENABLED"));
        completeLogin(localDevBypassEmail(), localDevBypassToken());
        return;
    }

    m_authenticated = false;
    m_authenticatedEmail.clear();
    m_authenticatedIdToken.clear();
    hide();

    if (m_authClient != nullptr)
    {
        m_authClient->logout();
        return;
    }

    openLoginDialog();
}

void MainWindow::handleLogoutFinished(bool success, const QString &message)
{
    Q_UNUSED(success);
    if (!message.trimmed().isEmpty())
    {
        logInfo(QStringLiteral("Auth"), message.trimmed());
    }

    if (liveGameAuthBypassEnabled())
    {
        logInfo(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_DEV_ONLY_ENABLED"));
        completeLogin(localDevBypassEmail(), localDevBypassToken());
        return;
    }

    openLoginDialog();
}

void MainWindow::handleLoginDialogDismissed()
{
    if (!m_authenticated && !isVisible() && !m_sessionRestorePending)
    {
        QApplication::quit();
    }
}

void MainWindow::openQuestHelpDialog()
{
    if (m_nyraController != nullptr)
    {
        m_nyraController->noteHelping();
    }
    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QuestHelpTarget target = currentQuestHelpTarget();
    const QString displayGameId = target.gameId.trimmed();
    const QString displayGameTitle = target.gameTitle.trimmed();
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] request requestId='%1' gameId='%2' title='%3' liveCapture=%4 snapshot=%5 hwnd='0x%6'")
                .arg(requestId,
                     displayGameId,
                     displayGameTitle,
                     target.liveCaptureAvailable ? QStringLiteral("true") : QStringLiteral("false"),
                     target.snapshotAvailable ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(target.targetWindowHandle, 16)));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_HELP_CLICKED requestId='%1' gameId='%2' title='%3' liveCapture=%4 snapshot=%5 hwnd='0x%6'")
                .arg(requestId,
                     displayGameId,
                     displayGameTitle,
                     target.liveCaptureAvailable ? QStringLiteral("true") : QStringLiteral("false"),
                     target.snapshotAvailable ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(target.targetWindowHandle, 16)));

    if (m_pendingQuestHelpOcrRequestId.trimmed().isEmpty() == false)
    {
        const QString previousRequestId = m_pendingQuestHelpOcrRequestId;
        if (m_questHelpOcrTimeoutTimer != nullptr)
        {
            m_questHelpOcrTimeoutTimer->stop();
        }
        m_lastCancelledQuestHelpRequestId = previousRequestId;
        if (!m_cancelledQuestHelpOcrRequestIds.contains(previousRequestId))
        {
            m_cancelledQuestHelpOcrRequestIds.append(previousRequestId);
        }
        m_pendingQuestHelpOcrRequestId.clear();
        m_pendingQuestHelpOcrDispatched = false;
        m_pendingQuestHelpOcrTimedOut = false;
        m_pendingQuestHelpOcrDispatchedAtMs = 0;
        transitionQuestHelpFlow(previousRequestId,
                                QuestHelpFlowState::Cancelled,
                                QStringLiteral("ui_drop"),
                                QStringLiteral("superseded_by_new_request"));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='ocr' reason='superseded_by_new_request'")
                    .arg(previousRequestId, m_pendingQuestHelpGameId));
    }

    if (m_questHelpDialog == nullptr)
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("gating_failed component='MainWindow' requestId='%1' gameId='%2' reason='dialog_unavailable'")
                       .arg(requestId, displayGameId));
        return;
    }

    m_activeQuestSheetRequestId.clear();
    m_activeQuestSheetDisplayedResult = QuestHelpResult{};
    if (m_aboutSheet != nullptr)
    {
        m_aboutSheet->closeSheet();
    }
    if (m_questSheet != nullptr)
    {
        m_questSheet->closeSheet();
    }
    m_questHelpDialog->beginQuestRead(requestId,
                                      displayGameId,
                                      displayGameTitle);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='capture_pending'")
                .arg(requestId, displayGameId));
    transitionQuestHelpFlow(requestId,
                            QuestHelpFlowState::WaitingForInitialCapture,
                            QStringLiteral("request_started"));

    if (!target.valid)
    {
        const QString reason = target.unavailableReason.isEmpty()
            ? QStringLiteral("app_game_not_latched")
            : target.unavailableReason;
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::Cancelled,
                                QStringLiteral("gating_failed"),
                                reason);
        m_questHelpDialog->showQuestReadFailure(displayGameId,
                                                displayGameTitle,
                                                questHelpReadFailureText(target, reason),
                                                QString(),
                                                reason,
                                                requestId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='error' reason='%3'")
                       .arg(requestId, displayGameId, reason));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='entry' reason='%3'")
                       .arg(requestId, displayGameId, reason));
        return;
    }

    if (m_questHelpService == nullptr)
    {
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::ExplanationFailed,
                                QStringLiteral("gating_failed"),
                                QStringLiteral("service_unavailable"));
        m_questHelpDialog->showQuestReadFailure(displayGameId,
                                                displayGameTitle,
                                                questHelpReadFailureText(target, QStringLiteral("service_unavailable")),
                                                QString(),
                                                QStringLiteral("service_unavailable"),
                                                requestId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='error' reason='service_unavailable'")
                       .arg(requestId, displayGameId));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='entry' reason='service_unavailable'")
                       .arg(requestId, displayGameId));
        return;
    }

    if (m_questOcrService == nullptr)
    {
        transitionQuestHelpFlow(requestId,
                                QuestHelpFlowState::ExplanationFailed,
                                QStringLiteral("gating_failed"),
                                QStringLiteral("ocr_service_unavailable"));
        m_questHelpDialog->showQuestReadFailure(displayGameId,
                                                displayGameTitle,
                                                questHelpReadFailureText(target, QStringLiteral("ocr_service_unavailable")),
                                                QString(),
                                                QStringLiteral("ocr_service_unavailable"),
                                                requestId);
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] ui_rendered requestId='%1' gameId='%2' surface='dialog' state='error' reason='ocr_service_unavailable'")
                       .arg(requestId, displayGameId));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='MainWindow' requestId='%1' gameId='%2' success=false stage='entry' reason='ocr_service_unavailable'")
                       .arg(requestId, displayGameId));
        return;
    }

    if (!target.liveCaptureAvailable)
    {
        const QString reason = target.unavailableReason.isEmpty()
            ? QStringLiteral("live_target_unavailable")
            : target.unavailableReason;
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] live_capture_unavailable_forwarding_to_user_fallback requestId='%1' gameId='%2' reason='%3'")
                       .arg(requestId, displayGameId, reason));
    }

    transitionQuestHelpFlow(requestId,
                            QuestHelpFlowState::WaitingForInitialCapture,
                            QStringLiteral("gating_passed"));
    m_pendingQuestHelpGameId = target.gameId;
    m_pendingQuestHelpGameTitle = target.gameTitle;
    m_pendingQuestHelpContextLines = target.contextLines;
    m_pendingQuestHelpOcrRequestId = requestId;
    m_pendingQuestHelpOcrDispatched = false;
    m_pendingQuestHelpOcrTimedOut = false;
    m_pendingQuestHelpOcrDispatchedAtMs = 0;
    if (m_questSnapshotRefreshTimer != nullptr)
    {
        m_questSnapshotRefreshTimer->stop();
    }
    const QString ocrRequestId = m_questOcrService->requestFreshScan(target.gameId,
                                                                     target.gameTitle,
                                                                     target.targetWindowHandle,
                                                                     target.targetWindowRect,
                                                                     requestId,
                                                                     QuestOcrScanPurpose::InitialSemanticCapture,
                                                                     QString(),
                                                                     target.targetExecutablePath);
    if (!ocrRequestId.trimmed().isEmpty())
    {
        m_pendingQuestHelpOcrRequestId = ocrRequestId.trimmed();
    }
    transitionQuestHelpFlow(m_pendingQuestHelpOcrRequestId,
                            QuestHelpFlowState::WaitingForInitialCapture,
                            QStringLiteral("ocr_queued"));
}

QString MainWindow::questHelpReadFailureText(const QuestHelpTarget &target,
                                             const QString &reason) const
{
    const QString normalizedReason = reason.trimmed();
    if (normalizedReason == QStringLiteral("app_game_not_latched")
        || normalizedReason == QStringLiteral("no_supported_game_latched"))
    {
        return QStringLiteral("Open the active game before requesting Quest Help.");
    }
    if (normalizedReason == QStringLiteral("trusted_target_missing")
        || normalizedReason == QStringLiteral("live_target_unavailable"))
    {
        return QStringLiteral("LiveGame cannot reach the active game target right now.");
    }
    if (normalizedReason == QStringLiteral("game_window_not_found")
        || normalizedReason == QStringLiteral("target_executable_missing")
        || normalizedReason == QStringLiteral("target_executable_mismatch"))
    {
        return QStringLiteral("LiveGame cannot find the expected game window. Bring the game to the foreground.");
    }
    if (normalizedReason == QStringLiteral("livegame_window_rejected")
        || normalizedReason == QStringLiteral("non_game_window_rejected")
        || normalizedReason == QStringLiteral("window_executable_unknown"))
    {
        return QStringLiteral("Quest Help needs the supported game window, not another foreground app.");
    }
    if (normalizedReason == QStringLiteral("no_recent_quest_snapshot")
        || normalizedReason == QStringLiteral("snapshot_stale_or_missing"))
    {
        return QStringLiteral("A fresh quest snapshot is not available yet. Open the quest screen and try again.");
    }
    if (normalizedReason == QStringLiteral("service_unavailable")
        || normalizedReason == QStringLiteral("missing_api_key"))
    {
        return QStringLiteral("Quest Help needs the explanation service before it can answer.");
    }
    if (normalizedReason == QStringLiteral("ocr_service_unavailable"))
    {
        return QStringLiteral("Quest Help needs screen reading before it can inspect the quest.");
    }
    if (normalizedReason == QStringLiteral("capture_untrusted")
        || normalizedReason == QStringLiteral("capture_not_trusted")
        || normalizedReason == QStringLiteral("region_occluded")
        || normalizedReason == QStringLiteral("untrusted_capture_source"))
    {
        return QStringLiteral("LiveGame cannot trust the current screen capture. Keep the quest screen visible and try again.");
    }
    if (normalizedReason == QStringLiteral("trusted_capture_unavailable"))
    {
        return QStringLiteral("Trusted screen capture is unavailable for this target.");
    }
    if (normalizedReason == QStringLiteral("window_minimized"))
    {
        return QStringLiteral("Restore the game window before requesting Quest Help.");
    }
    if (normalizedReason == QStringLiteral("capture_failed_black_frame"))
    {
        return QStringLiteral("The capture returned a black frame. Bring the quest screen forward and try again.");
    }
    if (normalizedReason == QStringLiteral("capture_failed")
        || normalizedReason == QStringLiteral("wgc_frame_unavailable")
        || normalizedReason == QStringLiteral("dxgi_frame_unavailable")
        || normalizedReason == QStringLiteral("dxgi_frame_timeout"))
    {
        return QStringLiteral("LiveGame could not capture the quest screen right now.");
    }
    if (normalizedReason == QStringLiteral("capture_failed_invalid_size")
        || normalizedReason == QStringLiteral("capture_failed_low_contrast")
        || normalizedReason == QStringLiteral("vision_capture_missing")
        || normalizedReason == QStringLiteral("capture_rect_invalid")
        || normalizedReason == QStringLiteral("invalid_capture_frame"))
    {
        return QStringLiteral("The quest capture is not readable enough yet. Keep the quest text visible and try again.");
    }
    if (normalizedReason == QStringLiteral("field_shape_rejected")
        || normalizedReason == QStringLiteral("quest_text_not_found")
        || normalizedReason == QStringLiteral("quest_evidence_too_weak")
        || normalizedReason == QStringLiteral("insufficient_grounded_fields")
        || normalizedReason == QStringLiteral("ambiguous_quest_selection")
        || normalizedReason == QStringLiteral("ambiguous_quest_source"))
    {
        return QStringLiteral("LiveGame could not identify a clear quest objective on the screen.");
    }
    if (normalizedReason == QStringLiteral("vision_extraction_failed"))
    {
        return QStringLiteral("LiveGame could not extract grounded quest details from the current screen.");
    }
    if (normalizedReason == QStringLiteral("translation_failed"))
    {
        return QStringLiteral("Quest Help could not finish translating the grounded quest fields.");
    }
    if (normalizedReason == QStringLiteral("grounding_failed"))
    {
        return QStringLiteral("Quest Help rejected the result because it was not grounded enough.");
    }
    if (normalizedReason == QStringLiteral("renderability_failed"))
    {
        return QStringLiteral("Quest Help could not assemble a safe quest result from the available fields.");
    }
    if (normalizedReason == QStringLiteral("quest_journal_layout_not_detected")
        || normalizedReason == QStringLiteral("unsupported_layout_requires_quest_journal")
        || normalizedReason == QStringLiteral("unsupported_layout_requires_quest_screen"))
    {
        return QStringLiteral("Open the quest journal or quest screen so LiveGame can read the objective.");
    }
    if (normalizedReason == QStringLiteral("ocr_timeout")
        || normalizedReason == QStringLiteral("request_timed_out"))
    {
        return QStringLiteral("Quest Help timed out while reading the screen.");
    }

    if (!target.valid)
    {
        return QStringLiteral("Quest Help needs the active game context first.");
    }

    return QStringLiteral("Quest Help cannot read enough quest context yet.");
}

QString MainWindow::currentTargetLanguage() const
{
    return normalizedLanguage(m_appliedSettings.targetLanguage, QStringLiteral("Arabic"));
}

QString MainWindow::currentOverlayThemeId() const
{
    if (m_overlayThemeCombo != nullptr && m_overlayThemeCombo->currentIndex() >= 0)
    {
        return OverlayThemeManager::presetForId(m_overlayThemeCombo->currentData().toString()).id;
    }

    return OverlayThemeManager::presetForId(m_appliedSettings.overlayThemeId).id;
}

QString MainWindow::currentOverlaySizeId() const
{
    const QString candidate = m_overlaySizeCombo != nullptr && m_overlaySizeCombo->currentIndex() >= 0
        ? m_overlaySizeCombo->currentData().toString().trimmed().toCaseFolded()
        : m_appliedSettings.overlaySizePreset.trimmed().toCaseFolded();

    return OverlayThemeManager::builtInSizePresetIds().contains(candidate)
        ? candidate
        : OverlayThemeManager::defaultSizePresetId();
}
