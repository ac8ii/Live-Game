#include "ui/livegame_desktop_widgets.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStyle>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QtMath>

#include "ui/mascot_art_widget.h"

namespace
{

QColor withAlpha(QColor color, const qreal alpha)
{
    color.setAlphaF(qBound(0.0, alpha, 1.0));
    return color;
}

QColor mix(const QColor &from, const QColor &to, const qreal amount)
{
    const qreal t = qBound(0.0, amount, 1.0);
    return QColor::fromRgbF(from.redF() + ((to.redF() - from.redF()) * t),
                            from.greenF() + ((to.greenF() - from.greenF()) * t),
                            from.blueF() + ((to.blueF() - from.blueF()) * t),
                            from.alphaF() + ((to.alphaF() - from.alphaF()) * t));
}

QString rgba(QColor color, const qreal alphaScale = 1.0)
{
    color.setAlphaF(qBound(0.0, color.alphaF() * alphaScale, 1.0));
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(QString::number(color.alphaF(), 'f', 3));
}

ChameleonThemePack defaultPack()
{
    return ChameleonThemeRegistry::builtInDefaultPack();
}

QLabel *makeChip(const QString &text)
{
    auto *label = new QLabel(text);
    label->setAlignment(Qt::AlignCenter);
    label->setProperty("dockChip", true);
    label->setMinimumHeight(30);
    label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    return label;
}

int boundToUsableRange(const int minimum, const int value, const int maximum)
{
    if (maximum < minimum)
    {
        return maximum;
    }
    return qBound(minimum, value, maximum);
}

QString ghostButtonStyle(const ChameleonThemePack &pack)
{
    const QColor rim = mix(pack.accent.rim, QColor(255, 255, 255), 0.14);
    const QColor fill = mix(pack.accent.plaqueStart, QColor(14, 18, 27), 0.68);
    return QStringLiteral(
               "QPushButton {"
               "border-radius: 0;"
               "padding: 9px 14px;"
               "font-weight: 700;"
               "color: %1;"
               "border: 1px solid %2;"
               "background: %3;"
               "}"
               "QPushButton:hover {"
               "border-color: %4;"
               "background: %5;"
               "}"
               "QPushButton:pressed { background: %6; }"
               "QPushButton:disabled {"
               "color: rgba(200, 195, 222, 0.46);"
               "border-color: rgba(74, 63, 120, 0.30);"
               "background: rgba(24, 22, 44, 0.54);"
               "}")
        .arg(pack.accent.textPrimary.name(QColor::HexRgb),
             rgba(rim, 0.34),
             rgba(fill, 0.62),
             rgba(mix(pack.accent.highlight, QColor(255, 255, 255), 0.18), 0.50),
             rgba(mix(fill, pack.accent.primary, 0.16), 0.72),
             rgba(mix(fill, QColor(0, 0, 0), 0.18), 0.82));
}

} // namespace

DesktopThemeTokens desktopThemeTokensForPack(const ChameleonThemePack &pack)
{
    const ChameleonThemePack fallback = defaultPack();
    const ChameleonThemePack &effective = pack.isValid() ? pack : fallback;
    const QString packId = effective.packId.toCaseFolded();
    const QString gameId = effective.gameId.toCaseFolded();

    DesktopThemeTokens tokens;
    tokens.rootBgTop = QColor(QStringLiteral("#0B1020"));
    tokens.rootBgBottom = QColor(QStringLiteral("#090B14"));
    tokens.panelBg = QColor(QStringLiteral("#18162C"));
    tokens.panelBgStrong = QColor(QStringLiteral("#241F42"));
    tokens.panelBorder = QColor(QStringLiteral("#4A3F78"));
    tokens.textPrimary = QColor(QStringLiteral("#F3F1EA"));
    tokens.textSecondary = QColor(QStringLiteral("#C8C3DE"));
    tokens.accentCyan = QColor(QStringLiteral("#67DDF4"));
    tokens.accentViolet = QColor(QStringLiteral("#5F54A0"));
    tokens.accentBlue = QColor(QStringLiteral("#4A3F78"));
    tokens.glow = QColor(QStringLiteral("#E6C56B"));
    tokens.danger = QColor(QStringLiteral("#E17686"));
    tokens.success = QColor(QStringLiteral("#87D9A5"));

    if (packId.contains(QStringLiteral("genshin")) || gameId.contains(QStringLiteral("genshin")))
    {
        tokens.rootBgTop = QColor(QStringLiteral("#04120e"));
        tokens.rootBgBottom = QColor(QStringLiteral("#112018"));
        tokens.panelBg = QColor(QStringLiteral("#0c2119"));
        tokens.panelBgStrong = QColor(QStringLiteral("#172b20"));
        tokens.panelBorder = QColor(QStringLiteral("#e7c06a"));
        tokens.accentCyan = QColor(QStringLiteral("#63f0a2"));
        tokens.accentViolet = QColor(QStringLiteral("#e7c06a"));
        tokens.accentBlue = QColor(QStringLiteral("#48c987"));
        tokens.glow = QColor(QStringLiteral("#ffd37a"));
        tokens.success = QColor(QStringLiteral("#8effc9"));
    }
    else if (packId.contains(QStringLiteral("wuthering")) || gameId.contains(QStringLiteral("wuthering")))
    {
        tokens.rootBgTop = QColor(QStringLiteral("#03120f"));
        tokens.rootBgBottom = QColor(QStringLiteral("#0a1f1a"));
        tokens.panelBg = QColor(QStringLiteral("#0b201b"));
        tokens.panelBgStrong = QColor(QStringLiteral("#102920"));
        tokens.panelBorder = QColor(QStringLiteral("#78ddb0"));
        tokens.accentCyan = QColor(QStringLiteral("#61f0a6"));
        tokens.accentViolet = QColor(QStringLiteral("#c9ad68"));
        tokens.accentBlue = QColor(QStringLiteral("#4bc987"));
        tokens.glow = QColor(QStringLiteral("#78f2bb"));
    }
    else if (packId.contains(QStringLiteral("nier")) || gameId.contains(QStringLiteral("nier")))
    {
        tokens.rootBgTop = QColor(QStringLiteral("#0b0c0d"));
        tokens.rootBgBottom = QColor(QStringLiteral("#201f1b"));
        tokens.panelBg = QColor(QStringLiteral("#191a1b"));
        tokens.panelBgStrong = QColor(QStringLiteral("#25231e"));
        tokens.panelBorder = QColor(QStringLiteral("#d6c8a8"));
        tokens.textPrimary = QColor(QStringLiteral("#f6f0e6"));
        tokens.textSecondary = QColor(QStringLiteral("#c9c0b0"));
        tokens.accentCyan = QColor(QStringLiteral("#e7dfd0"));
        tokens.accentViolet = QColor(QStringLiteral("#a99f8c"));
        tokens.accentBlue = QColor(QStringLiteral("#d1c4aa"));
        tokens.glow = QColor(QStringLiteral("#d9c893"));
    }

    return tokens;
}

LiveGameSubtitleStage::LiveGameSubtitleStage(QWidget *parent)
    : QFrame(parent)
    , m_pack(defaultPack())
{
    setObjectName(QStringLiteral("floatingSubtitleStage"));
    setFrameShape(QFrame::NoFrame);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    setMinimumSize(520, 300);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(32, 30, 32, 28);
    layout->setSpacing(10);

    m_translationLabel = new QLabel(QStringLiteral("Start translation to see live subtitles."), this);
    m_translationLabel->setObjectName(QStringLiteral("heroTranslation"));
    m_translationLabel->setWordWrap(true);
    m_translationLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_translationLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_translationLabel->setMinimumHeight(210);
    m_translationLabel->setProperty("empty", true);
    m_translationLabel->setAlignment(Qt::AlignCenter);
    m_translationLabel->setLayoutDirection(Qt::RightToLeft);
    layout->addStretch(1);
    layout->addWidget(m_translationLabel, 0, Qt::AlignVCenter);

    m_sourceLabel = new QLabel(this);
    m_sourceLabel->setObjectName(QStringLiteral("heroSource"));
    m_sourceLabel->setWordWrap(true);
    m_sourceLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_sourceLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_sourceLabel->setAlignment(Qt::AlignCenter);
    m_sourceLabel->setVisible(false);
    layout->addWidget(m_sourceLabel, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    setThemePack(m_pack);
}

QLabel *LiveGameSubtitleStage::translationLabel() const
{
    return m_translationLabel;
}

QLabel *LiveGameSubtitleStage::sourceLabel() const
{
    return m_sourceLabel;
}

void LiveGameSubtitleStage::setThemePack(const ChameleonThemePack &pack)
{
    if (!pack.isValid())
    {
        return;
    }
    m_pack = pack;
    const QColor text = pack.accent.textPrimary.isValid() ? pack.accent.textPrimary : QColor(QStringLiteral("#f7fbff"));
    const QColor muted = pack.accent.textSecondary.isValid() ? pack.accent.textSecondary : QColor(QStringLiteral("#b9c5d0"));
    setStyleSheet(QStringLiteral(
                      "QLabel#heroTranslation { color: %1; font-size: 32pt; font-weight: 760; background: transparent; }"
                      "QLabel#heroTranslation[empty=\"true\"] { color: %2; font-size: 13pt; font-weight: 600; }"
                      "QLabel#heroSource { color: %3; font-size: 11pt; font-weight: 560; background: transparent; }")
                      .arg(text.name(QColor::HexRgb),
                           muted.name(QColor::HexRgb),
                           muted.name(QColor::HexRgb)));
    update();
}

void LiveGameSubtitleStage::playArrival()
{
    update();
}

void LiveGameSubtitleStage::setReducedMotion(const bool reducedMotion)
{
    m_reducedMotion = reducedMotion;
}

void LiveGameSubtitleStage::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    const QRect outer = rect().adjusted(0, 0, -1, -1);
    if (outer.isEmpty())
    {
        return;
    }

    const DesktopThemeTokens tokens = desktopThemeTokensForPack(m_pack);
    painter.fillRect(outer, mix(tokens.panelBgStrong, QColor(8, 12, 18), 0.35));
    painter.setPen(QPen(withAlpha(mix(tokens.panelBorder, tokens.textPrimary, 0.10), 0.34), 1));
    painter.drawLine(outer.topLeft(), outer.topRight());
    painter.drawLine(outer.bottomLeft(), outer.bottomRight());
}

LiveGameSlideOverSheet::LiveGameSlideOverSheet(QWidget *parent)
    : QFrame(parent)
    , m_pack(defaultPack())
{
    setObjectName(QStringLiteral("slideOverSheet"));
    setFrameShape(QFrame::NoFrame);
    setLayoutDirection(Qt::RightToLeft);
    setVisible(false);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);

    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(12);
    auto *titleStack = new QVBoxLayout;
    titleStack->setContentsMargins(0, 0, 0, 0);
    titleStack->setSpacing(4);
    m_titleLabel = new QLabel(this);
    m_titleLabel->setObjectName(QStringLiteral("sheetTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    titleStack->addWidget(m_titleLabel);
    m_subtitleLabel = new QLabel(this);
    m_subtitleLabel->setObjectName(QStringLiteral("sheetSubtitle"));
    m_subtitleLabel->setWordWrap(true);
    m_subtitleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    titleStack->addWidget(m_subtitleLabel);
    header->addLayout(titleStack, 1);

    m_closeButton = new QPushButton(QStringLiteral("ط¥ط؛ظ„ط§ظ‚"), this);
    m_closeButton->setObjectName(QStringLiteral("sheetCloseButton"));
    m_closeButton->setMinimumHeight(38);
    header->addWidget(m_closeButton, 0, Qt::AlignTop);
    layout->addLayout(header);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("sheetStatus"));
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);
    m_statusLabel->setVisible(false);
    layout->addWidget(m_statusLabel);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("sheetScrollArea"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_bodyWidget = new QWidget(scroll);
    m_bodyWidget->setObjectName(QStringLiteral("sheetBodyWidget"));
    m_bodyLayout = new QVBoxLayout(m_bodyWidget);
    m_bodyLayout->setContentsMargins(2, 2, 2, 2);
    m_bodyLayout->setSpacing(14);
    m_bodyLayout->addStretch(1);
    scroll->setWidget(m_bodyWidget);
    layout->addWidget(scroll, 1);

    auto *footer = new QHBoxLayout;
    footer->setContentsMargins(0, 0, 0, 0);
    footer->addStretch(1);
    m_youtubeButton = new QPushButton(QStringLiteral("ط§ظ„ط¨ط­ط« ظپظٹ ظٹظˆطھظٹظˆط¨"), this);
    m_youtubeButton->setObjectName(QStringLiteral("sheetYoutubeButton"));
    m_youtubeButton->setMinimumHeight(40);
    m_youtubeButton->setVisible(false);
    m_youtubeButton->setEnabled(false);
    footer->addWidget(m_youtubeButton);
    m_retryButton = new QPushButton(QStringLiteral("ط¥ط¹ط§ط¯ط© ط§ظ„ظ…ط­ط§ظˆظ„ط©"), this);
    m_retryButton->setObjectName(QStringLiteral("sheetRetryButton"));
    m_retryButton->setMinimumHeight(40);
    m_retryButton->setVisible(false);
    footer->addWidget(m_retryButton);
    layout->addLayout(footer);

    connect(m_closeButton, &QPushButton::clicked, this, [this]() {
        closeSheet();
        emit closedByUser();
    });
    connect(m_youtubeButton, &QPushButton::clicked, this, [this]() {
        const QString searchQuery = m_youtubeSearchQuery.trimmed();
        if (searchQuery.isEmpty())
        {
            return;
        }

        QUrl url(QStringLiteral("https://www.youtube.com/results"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("search_query"), searchQuery);
        url.setQuery(query);
        QDesktopServices::openUrl(url);
    });
    connect(m_retryButton, &QPushButton::clicked, this, &LiveGameSlideOverSheet::retryRequested);

    setThemePack(m_pack);
}

bool LiveGameSlideOverSheet::isOpened() const
{
    return m_opened;
}

LiveGameSlideOverSheet::Side LiveGameSlideOverSheet::side() const
{
    return m_side;
}

void LiveGameSlideOverSheet::setThemePack(const ChameleonThemePack &pack)
{
    if (!pack.isValid())
    {
        return;
    }
    m_pack = pack;
    setStyleSheet(surfaceStyle());
    update();
}

void LiveGameSlideOverSheet::setHeaderText(const QString &title, const QString &subtitle)
{
    m_titleLabel->setText(title.trimmed());
    m_subtitleLabel->setText(subtitle.trimmed());
    m_subtitleLabel->setVisible(!subtitle.trimmed().isEmpty());
}

void LiveGameSlideOverSheet::showLoading(const QString &title, const QString &subtitle, const QString &message)
{
    setHeaderText(title, subtitle);
    clearBody();
    m_youtubeSearchQuery.clear();
    m_statusLabel->setText(message.trimmed());
    m_statusLabel->setProperty("tone", QStringLiteral("loading"));
    m_statusLabel->setVisible(true);
    m_youtubeButton->setVisible(false);
    m_youtubeButton->setEnabled(false);
    m_retryButton->setVisible(false);
    style()->unpolish(m_statusLabel);
    style()->polish(m_statusLabel);
}

void LiveGameSlideOverSheet::showError(const QString &title,
                                       const QString &subtitle,
                                       const QString &message,
                                       const bool allowRetry)
{
    setHeaderText(title, subtitle);
    clearBody();
    m_youtubeSearchQuery.clear();
    m_statusLabel->setText(message.trimmed());
    m_statusLabel->setProperty("tone", QStringLiteral("error"));
    m_statusLabel->setVisible(true);
    m_youtubeButton->setVisible(false);
    m_youtubeButton->setEnabled(false);
    m_retryButton->setVisible(allowRetry);
    style()->unpolish(m_statusLabel);
    style()->polish(m_statusLabel);
}

void LiveGameSlideOverSheet::showStoryBrief(const QString &gameTitle, const QString &briefText)
{
    setHeaderText(QStringLiteral("ظ†ط¨ط°ط© ط§ظ„ظ„ط¹ط¨ط©"), gameTitle.trimmed());
    clearBody();
    m_youtubeSearchQuery.clear();
    m_statusLabel->setVisible(false);
    addSection(QStringLiteral("ط§ظ„ظ…ظ„ط®طµ"), briefText.trimmed());
    m_youtubeButton->setVisible(false);
    m_youtubeButton->setEnabled(false);
    m_retryButton->setVisible(false);
}

void LiveGameSlideOverSheet::showQuestResult(const QString &gameTitle,
                                             const QString &questTitle,
                                             const QString &description,
                                             const QString &objective,
                                             const QString &explanation,
                                             const QString &youtubeSearchQuery)
{
    setHeaderText(QStringLiteral("ط´ط±ط­ ط§ظ„ظ…ظ‡ظ…ط©"), gameTitle.trimmed());
    clearBody();
    m_youtubeSearchQuery = youtubeSearchQuery.trimmed();
    m_statusLabel->setVisible(false);
    addSection(QStringLiteral("ط¹ظ†ظˆط§ظ† ط§ظ„ظ…ظ‡ظ…ط©"), questTitle.trimmed(), QStringLiteral("title"));
    addSection(QStringLiteral("ظˆطµظپ ط§ظ„ظ…ظ‡ظ…ط©"), description.trimmed(), QStringLiteral("translation"));
    addSection(QStringLiteral("ط§ظ„ظ‡ط¯ظپ ط§ظ„طھط§ظ„ظٹ"), objective.trimmed(), QStringLiteral("objective"));
    addSection(QStringLiteral("ط¯ظ„ظٹظ„ ظ…ط®طھطµط±"), explanation.trimmed(), QStringLiteral("guide"));
    m_youtubeButton->setVisible(!m_youtubeSearchQuery.isEmpty());
    m_youtubeButton->setEnabled(!m_youtubeSearchQuery.isEmpty());
    m_retryButton->setVisible(false);
}

void LiveGameSlideOverSheet::showQuestStatus(const QString &gameTitle,
                                             const QString &statusText,
                                             const bool loading)
{
    showLoading(QStringLiteral("ط´ط±ط­ ط§ظ„ظ…ظ‡ظ…ط©"),
                gameTitle.trimmed(),
                statusText.trimmed().isEmpty()
                    ? QStringLiteral("ط¬ط§ط±ظچ طھط¬ظ‡ظٹط² ط´ط±ط­ ط§ظ„ظ…ظ‡ظ…ط©...")
                    : statusText.trimmed());
    m_statusLabel->setProperty("tone", loading ? QStringLiteral("loading") : QStringLiteral("info"));
    style()->unpolish(m_statusLabel);
    style()->polish(m_statusLabel);
}

void LiveGameSlideOverSheet::openIn(const QRect &hostRect, const Side side)
{
    m_hostRect = hostRect;
    m_side = side;
    m_opened = true;
    raise();
    setVisible(true);
    moveToState(openedGeometry(hostRect), false);
}

void LiveGameSlideOverSheet::closeSheet()
{
    if (!m_opened && !isVisible())
    {
        return;
    }
    m_opened = false;
    moveToState(closedGeometry(m_hostRect, m_side), true);
}

void LiveGameSlideOverSheet::updateHostRect(const QRect &hostRect)
{
    m_hostRect = hostRect;
    if (m_opened)
    {
        setGeometry(openedGeometry(hostRect));
    }
}

QPushButton *LiveGameSlideOverSheet::retryButton() const
{
    return m_retryButton;
}

void LiveGameSlideOverSheet::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    const QRect outer = rect().adjusted(0, 0, -1, -1);
    if (outer.isEmpty())
    {
        return;
    }

    painter.fillRect(outer, mix(m_pack.accent.plaqueStart, QColor(12, 16, 24), 0.72));
    painter.setPen(QPen(withAlpha(mix(m_pack.accent.rim, QColor(255, 255, 255), 0.12), 0.38), 1));
    painter.drawRect(outer);
}

void LiveGameSlideOverSheet::clearBody()
{
    while (m_bodyLayout->count() > 0)
    {
        QLayoutItem *item = m_bodyLayout->takeAt(0);
        if (QWidget *widget = item->widget())
        {
            widget->deleteLater();
        }
        delete item;
    }
    m_bodyLayout->addStretch(1);
}

void LiveGameSlideOverSheet::addSection(const QString &caption, const QString &body, const QString &tone)
{
    const QString normalizedBody = body.trimmed();
    if (normalizedBody.isEmpty())
    {
        return;
    }
    const int insertAt = qMax(0, m_bodyLayout->count() - 1);
    auto *section = new QFrame(m_bodyWidget);
    section->setObjectName(QStringLiteral("sheetSection"));
    section->setProperty("tone", tone);
    auto *layout = new QVBoxLayout(section);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(5);
    auto *captionLabel = new QLabel(caption.trimmed(), section);
    captionLabel->setObjectName(QStringLiteral("sheetSectionCaption"));
    captionLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(captionLabel);
    auto *bodyLabel = new QLabel(normalizedBody, section);
    bodyLabel->setObjectName(QStringLiteral("sheetSectionBody"));
    bodyLabel->setWordWrap(true);
    bodyLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bodyLabel->setLayoutDirection(Qt::RightToLeft);
    bodyLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);
    layout->addWidget(bodyLabel);
    m_bodyLayout->insertWidget(insertAt, section);
}

QRect LiveGameSlideOverSheet::openedGeometry(const QRect &hostRect) const
{
    const int margin = qBound(18, hostRect.width() / 44, 34);
    const int sheetWidth = qBound(420, static_cast<int>(hostRect.width() * 0.34), 500);
    const int height = hostRect.height() - (margin * 2);
    const int x = m_side == Side::Right
        ? hostRect.right() - margin - sheetWidth + 1
        : hostRect.left() + margin;
    return QRect(x, hostRect.top() + margin, sheetWidth, height);
}

QRect LiveGameSlideOverSheet::closedGeometry(const QRect &hostRect, const Side side) const
{
    QRect opened = openedGeometry(hostRect);
    if (side == Side::Right)
    {
        opened.moveLeft(hostRect.right() + 24);
    }
    else
    {
        opened.moveRight(hostRect.left() - 24);
    }
    return opened;
}

void LiveGameSlideOverSheet::moveToState(const QRect &target, const bool hideWhenDone)
{
    setGeometry(target);
    if (hideWhenDone)
    {
        setVisible(false);
    }
}

QString LiveGameSlideOverSheet::surfaceStyle() const
{
    return QStringLiteral(
        "QLabel#sheetTitle { color: %1; font-size: 15pt; font-weight: 760; background: transparent; }"
        "QLabel#sheetSubtitle { color: %2; font-size: 9.5pt; font-weight: 600; background: transparent; }"
        "QLabel#sheetStatus { padding: 10px 12px; color: %1; font-size: 10pt; font-weight: 650; background: #18162C; border: 1px solid #4A3F78; }"
        "QLabel#sheetStatus[tone=\"error\"] { color: #F3F1EA; background: #432136; border-color: #E17686; }"
        "QScrollArea#sheetScrollArea { background: transparent; border: 0; }"
        "QWidget#sheetBodyWidget { background: transparent; }"
        "QFrame#sheetSection { background: #18162C; border-top: 1px solid #2C2748; }"
        "QLabel#sheetSectionCaption { color: %3; font-size: 8.8pt; font-weight: 760; background: transparent; }"
        "QLabel#sheetSectionBody { color: %1; font-size: 10.5pt; font-weight: 560; background: transparent; }"
        "QPushButton#sheetCloseButton, QPushButton#sheetRetryButton, QPushButton#sheetYoutubeButton { padding: 8px 12px; font-weight: 700; color: %1; border: 1px solid #4A3F78; background: #18162C; }"
        "QPushButton#sheetCloseButton:hover, QPushButton#sheetRetryButton:hover, QPushButton#sheetYoutubeButton:hover { border-color: #5F54A0; background: #241F42; }")
        .arg(m_pack.accent.textPrimary.name(QColor::HexRgb),
             m_pack.accent.textSecondary.name(QColor::HexRgb),
             m_pack.accent.highlight.name(QColor::HexRgb));
}
