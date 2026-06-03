#include "ui/quest_assist_overlay_window.h"

#include <QApplication>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QLabel>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>

#include "core/logging.h"
#include "core/utility.h"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace
{

QString noMissionText()
{
    return QString::fromUtf8(u8"لا توجد مهمة واضحة حالياً");
}

QRect fallbackTargetRect()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    return screen != nullptr ? screen->availableGeometry() : QRect(80, 80, 960, 540);
}

QLabel *makePlainLabel(QWidget *parent, const QString &objectName)
{
    auto *label = new QLabel(parent);
    label->setObjectName(objectName);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setLayoutDirection(Qt::RightToLeft);
    label->setAlignment(Qt::AlignRight | Qt::AlignTop);
    label->setTextInteractionFlags(Qt::NoTextInteraction);
    return label;
}

void clampLabelLines(QLabel *label, const int lines)
{
    if (label == nullptr)
    {
        return;
    }
    const QFontMetrics metrics(label->font());
    label->setMaximumHeight(metrics.lineSpacing() * qMax(1, lines) + 4);
}

void setSectionVisible(QLabel *caption, QLabel *value, const QString &text, const int maxLines)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const bool visible = !normalized.isEmpty();
    if (caption != nullptr)
    {
        caption->setVisible(visible);
    }
    if (value != nullptr)
    {
        value->setText(normalized);
        value->setVisible(visible);
        clampLabelLines(value, maxLines);
    }
}

} // namespace

QuestAssistOverlayWindow::QuestAssistOverlayWindow(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("QuestAssistOverlayWindow"));
    setWindowTitle(QStringLiteral("LiveGame Quest Assist"));
    setWindowFlags(Qt::Tool
                   | Qt::FramelessWindowHint
                   | Qt::WindowStaysOnTopHint
                   | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setLayoutDirection(Qt::RightToLeft);
    buildUi();
    hide();
    logInfo(QStringLiteral("QuestAssist"), QStringLiteral("QUEST_ASSIST_OVERLAY_CREATED"));
}

void QuestAssistOverlayWindow::setTargetWindow(const quintptr hwnd, const QRect &rect)
{
    m_targetWindowHandle = hwnd;
    m_targetWindowRect = rect;
    reposition();
}

void QuestAssistOverlayWindow::setSubtitleOverlayActive(const bool active)
{
    if (m_subtitleOverlayActive == active)
    {
        return;
    }
    m_subtitleOverlayActive = active;
    reposition();
}

void QuestAssistOverlayWindow::showQuestCard(const QuestAssistCardState &state)
{
    m_state = state;
    m_state.visible = true;
    updateCardContent(m_state);
    reposition();
    show();
    raise();
    applyNoFocusWindowStyles();
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OVERLAY_SHOW requestId='%1' gameId='%2' hash='%3' status=%4")
                .arg(m_state.requestId,
                     m_state.activeGameId,
                     m_state.missionHash.left(16),
                     QString::number(static_cast<int>(m_state.status))));
}

void QuestAssistOverlayWindow::hideQuestCard(const bool logHide)
{
    hide();
    m_state.visible = false;
    if (logHide)
    {
        logInfo(QStringLiteral("QuestAssist"),
                QStringLiteral("QUEST_ASSIST_OVERLAY_HIDE requestId='%1' gameId='%2'")
                    .arg(m_state.requestId, m_state.activeGameId));
    }
}

void QuestAssistOverlayWindow::setLoadingState(const QString &statusText,
                                               const QString &requestId,
                                               const QString &missionHash)
{
    QuestAssistCardState state = m_state;
    state.status = QuestAssistCardStatus::Loading;
    state.statusText = Utility::normalizeDisplayText(statusText).isEmpty()
        ? QString::fromUtf8(u8"جاري تجهيز المهمة...")
        : statusText;
    if (!requestId.trimmed().isEmpty())
    {
        state.requestId = requestId.trimmed();
    }
    if (!missionHash.trimmed().isEmpty())
    {
        state.missionHash = missionHash.trimmed();
    }
    showQuestCard(state);
}

void QuestAssistOverlayWindow::setNoMissionState(const QString &statusText,
                                                 const QString &requestId,
                                                 const QString &missionHash)
{
    QuestAssistCardState state = m_state;
    state.status = QuestAssistCardStatus::Empty;
    state.statusText = Utility::normalizeDisplayText(statusText).isEmpty()
        ? noMissionText()
        : statusText;
    state.originalQuestTitle.clear();
    state.title.clear();
    state.objective.clear();
    state.nextStep.clear();
    state.hint.clear();
    state.translatedMissionText.clear();
    state.translatedObjectiveText.clear();
    if (!requestId.trimmed().isEmpty())
    {
        state.requestId = requestId.trimmed();
    }
    if (!missionHash.trimmed().isEmpty())
    {
        state.missionHash = missionHash.trimmed();
    }
    showQuestCard(state);
}

void QuestAssistOverlayWindow::reposition()
{
    const QRect targetRect = m_targetWindowRect.isValid() ? m_targetWindowRect : fallbackTargetRect();
    const int margin = 24;
    const int cardWidth = qBound(340, qRound(targetRect.width() * 0.24), 420);
    const int maxHeightPercent = m_subtitleOverlayActive ? 30 : 36;
    const int maxHeight = qMax(150, qRound(targetRect.height() * maxHeightPercent / 100.0));
    const int y = targetRect.top() + qMax(44, targetRect.height() / 12);
    const int x = targetRect.left() + margin;
    const int safeX = qBound(targetRect.left() + margin,
                             x,
                             qMax(targetRect.left() + margin, targetRect.right() - cardWidth - margin));
    const int safeY = qBound(targetRect.top() + margin,
                             y,
                             qMax(targetRect.top() + margin, targetRect.bottom() - maxHeight - margin));

    setFixedWidth(cardWidth);
    setMaximumHeight(maxHeight);
    adjustSize();
    const int finalHeight = qMin(qMax(sizeHint().height(), 128), maxHeight);
    setGeometry(QRect(QPoint(safeX, safeY), QSize(cardWidth, finalHeight)));
    logInfo(QStringLiteral("QuestAssist"),
            QStringLiteral("QUEST_ASSIST_OVERLAY_POSITIONED hwnd='0x%1' x=%2 y=%3 w=%4 h=%5 target_x=%6 target_y=%7 target_w=%8 target_h=%9 subtitle_active=%10")
                .arg(QString::number(m_targetWindowHandle, 16),
                     QString::number(safeX),
                     QString::number(safeY),
                     QString::number(cardWidth),
                     QString::number(finalHeight),
                     QString::number(targetRect.x()),
                     QString::number(targetRect.y()),
                     QString::number(targetRect.width()),
                     QString::number(targetRect.height()),
                     m_subtitleOverlayActive ? QStringLiteral("true") : QStringLiteral("false")));
}

bool QuestAssistOverlayWindow::isQuestCardVisible() const
{
    return isVisible();
}

void QuestAssistOverlayWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyNoFocusWindowStyles();
}

void QuestAssistOverlayWindow::buildUi()
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    m_card = new QFrame(this);
    m_card->setObjectName(QStringLiteral("questAssistOverlayCard"));
    m_card->setLayoutDirection(Qt::RightToLeft);
    m_card->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_card->setFocusPolicy(Qt::NoFocus);

    auto *layout = new QVBoxLayout(m_card);
    layout->setContentsMargins(18, 15, 18, 15);
    layout->setSpacing(6);

    m_headerLabel = new QLabel(QString::fromUtf8(u8"◆ المهمة"), m_card);
    m_headerLabel->setObjectName(QStringLiteral("questAssistOverlayHeader"));
    m_headerLabel->setTextFormat(Qt::PlainText);
    m_headerLabel->setLayoutDirection(Qt::RightToLeft);
    m_headerLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(m_headerLabel, 0);

    m_accentRule = new QFrame(m_card);
    m_accentRule->setObjectName(QStringLiteral("questAssistOverlayAccentRule"));
    m_accentRule->setFixedHeight(1);
    layout->addWidget(m_accentRule, 0);

    m_statusLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayStatus"));
    layout->addWidget(m_statusLabel, 0);

    m_titleCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_titleCaptionLabel->setText(QString::fromUtf8(u8"المهمة"));
    layout->addWidget(m_titleCaptionLabel, 0);
    m_titleValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayTitleValue"));
    layout->addWidget(m_titleValueLabel, 0);

    m_objectiveCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_objectiveCaptionLabel->setText(QString::fromUtf8(u8"الهدف الحالي"));
    layout->addWidget(m_objectiveCaptionLabel, 0);
    m_objectiveValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayValue"));
    layout->addWidget(m_objectiveValueLabel, 0);

    m_nextStepCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_nextStepCaptionLabel->setText(QString::fromUtf8(u8"الخطوة التالية"));
    layout->addWidget(m_nextStepCaptionLabel, 0);
    m_nextStepValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayValue"));
    layout->addWidget(m_nextStepValueLabel, 0);

    m_destinationCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_destinationCaptionLabel->setText(QString::fromUtf8(u8"الوجهة / الهدف"));
    layout->addWidget(m_destinationCaptionLabel, 0);
    m_destinationValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayValue"));
    layout->addWidget(m_destinationValueLabel, 0);

    m_hintCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_hintCaptionLabel->setText(QString::fromUtf8(u8"تلميح"));
    layout->addWidget(m_hintCaptionLabel, 0);
    m_hintValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayHintValue"));
    layout->addWidget(m_hintValueLabel, 0);

    m_originalCaptionLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlayCaption"));
    m_originalCaptionLabel->setText(QStringLiteral("Visible source"));
    m_originalCaptionLabel->setLayoutDirection(Qt::LeftToRight);
    m_originalCaptionLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(m_originalCaptionLabel, 0);
    m_originalValueLabel = makePlainLabel(m_card, QStringLiteral("questAssistOverlaySourceValue"));
    m_originalValueLabel->setLayoutDirection(Qt::LeftToRight);
    m_originalValueLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(m_originalValueLabel, 0);

    m_card->setStyleSheet(QStringLiteral(
        "QFrame#questAssistOverlayCard {"
        "border-radius: 6px;"
        "border: 1px solid rgba(225, 190, 105, 0.70);"
        "background: rgba(5, 7, 10, 0.88);"
        "}"
        "QFrame#questAssistOverlayAccentRule { background: rgba(218, 178, 91, 0.55); }"
        "QLabel#questAssistOverlayHeader { color: #F6E3B0; font-size: 12px; font-weight: 800; }"
        "QLabel#questAssistOverlayStatus { color: #E7D9B7; font-size: 13px; }"
        "QLabel#questAssistOverlayCaption { color: #D6B468; font-size: 11px; font-weight: 700; }"
        "QLabel#questAssistOverlayTitleValue { color: #FFF3CC; font-size: 15px; font-weight: 800; }"
        "QLabel#questAssistOverlayValue { color: #F1E6CA; font-size: 13px; }"
        "QLabel#questAssistOverlayHintValue { color: #D8C8A6; font-size: 12px; }"
        "QLabel#questAssistOverlaySourceValue { color: rgba(216, 200, 166, 0.78); font-size: 11px; }"));
    rootLayout->addWidget(m_card);

    updateCardContent(QuestAssistCardState{});
}

void QuestAssistOverlayWindow::applyNoFocusWindowStyles()
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (hwnd == nullptr)
    {
        return;
    }

    LONG_PTR exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    exStyle |= WS_EX_LAYERED;
    exStyle |= WS_EX_TRANSPARENT;
    exStyle |= WS_EX_TOOLWINDOW;
    exStyle |= WS_EX_NOACTIVATE;
    SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);
    SetWindowPos(hwnd,
                 HWND_TOPMOST,
                 0,
                 0,
                 0,
                 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    if (!m_noFocusFlagsApplied)
    {
        m_noFocusFlagsApplied = true;
        logInfo(QStringLiteral("QuestAssist"),
                QStringLiteral("QUEST_ASSIST_OVERLAY_NO_FOCUS_FLAGS_APPLIED hwnd='0x%1'")
                    .arg(QString::number(reinterpret_cast<quintptr>(hwnd), 16)));
    }
#endif
}

void QuestAssistOverlayWindow::updateCardContent(const QuestAssistCardState &state)
{
    const bool ready = state.status == QuestAssistCardStatus::Ready;
    const QString statusText = Utility::normalizeDisplayText(state.statusText).isEmpty()
        ? (ready ? QString() : noMissionText())
        : state.statusText;

    if (m_statusLabel != nullptr)
    {
        m_statusLabel->setText(statusText);
        m_statusLabel->setVisible(!statusText.isEmpty());
        clampLabelLines(m_statusLabel, 2);
    }

    const QString title = Utility::normalizeDisplayText(state.title).isEmpty()
        ? state.translatedMissionText
        : state.title;
    const QString objective = Utility::normalizeDisplayText(state.objective).isEmpty()
        ? state.translatedObjectiveText
        : state.objective;

    setSectionVisible(m_titleCaptionLabel, m_titleValueLabel, title, 2);
    setSectionVisible(m_objectiveCaptionLabel, m_objectiveValueLabel, objective, 3);
    setSectionVisible(m_nextStepCaptionLabel, m_nextStepValueLabel, state.nextStep, 2);
    setSectionVisible(m_destinationCaptionLabel, m_destinationValueLabel, state.destinationOrTarget, 2);
    setSectionVisible(m_hintCaptionLabel, m_hintValueLabel, state.hint, 2);
    setSectionVisible(m_originalCaptionLabel, m_originalValueLabel, state.visibleSourceSummary, 2);
}
