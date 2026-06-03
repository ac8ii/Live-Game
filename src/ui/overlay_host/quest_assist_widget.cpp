#include "ui/overlay_host/quest_assist_widget.h"

#include "core/pipeline_diagnostics.h"

#include <QJsonObject>
#include <QVBoxLayout>

#include <utility>

QuestAssistWidget::QuestAssistWidget(QString widgetId, QWidget *parent)
    : QWidget(parent)
    , m_widgetId(std::move(widgetId))
{
    m_geometryPreference.anchor = OverlayAnchor::TopRight;
    m_geometryPreference.preferredSize = QSize(380, 190);
    m_geometryPreference.margins = QMargins(32, 32, 32, 260);

    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setLayoutDirection(Qt::RightToLeft);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    m_label = new QLabel(QStringLiteral("No quest result"), this);
    m_label->setWordWrap(true);
    m_label->setTextFormat(Qt::PlainText);
    m_label->setAlignment(Qt::AlignTop | Qt::AlignRight);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_label->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_label);

    setStyleSheet(QStringLiteral(
        "QuestAssistWidget { background: rgba(18, 16, 24, 185); border: 1px solid rgba(196, 170, 235, 160); border-radius: 8px; }"
        "QLabel { color: rgb(246, 240, 255); font-size: 12px; font-weight: 600; }"));
    hide();
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_CREATED"),
                                  QJsonObject{{QStringLiteral("widget_id"), m_widgetId}});
}

QString QuestAssistWidget::widgetId() const { return m_widgetId; }
OverlayWidgetType QuestAssistWidget::widgetType() const { return OverlayWidgetType::QuestAssist; }
OverlayWidgetLayer QuestAssistWidget::zOrderLayer() const { return OverlayWidgetLayer::QuestAssist; }
OverlayWidgetGeometryPreference QuestAssistWidget::geometryPreference() const { return m_geometryPreference; }

bool QuestAssistWidget::initialize()
{
    m_initialized = testAttribute(Qt::WA_TransparentForMouseEvents) && focusPolicy() == Qt::NoFocus;
    QWidget::setVisible(false);
    m_visible = false;
    return m_initialized;
}

void QuestAssistWidget::shutdown()
{
    QWidget::hide();
    m_visible = false;
    m_initialized = false;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_SHUTDOWN"),
                                  QJsonObject{{QStringLiteral("updates"), m_updateCount}});
}

void QuestAssistWidget::updateGeometry(const QRect &geometry) { QWidget::setGeometry(geometry); }
void QuestAssistWidget::setVisible(const bool visible)
{
    m_visible = visible && m_initialized;
    QWidget::setVisible(m_visible);
    if (!m_visible)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_HIDDEN"), QJsonObject{});
    }
}
bool QuestAssistWidget::isVisible() const { return m_visible && QWidget::isVisible(); }
bool QuestAssistWidget::isInteractive() const { return false; }
bool QuestAssistWidget::isClickThrough() const { return true; }

void QuestAssistWidget::setState(const QuestAssistCardState &state)
{
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_BOUND_TO_EXISTING_STATE"),
                                  QJsonObject{{QStringLiteral("visible"), state.visible},
                                              {QStringLiteral("status"), static_cast<int>(state.status)}});
    setAdapterSnapshot(m_adapter.snapshotFromState(state));
}

void QuestAssistWidget::setAdapterSnapshot(const QuestAssistWidgetAdapterSnapshot &snapshot)
{
    QStringList lines;
    if (!snapshot.title.trimmed().isEmpty())
    {
        lines << snapshot.title.trimmed();
    }
    if (!snapshot.objective.trimmed().isEmpty())
    {
        lines << snapshot.objective.trimmed();
    }
    if (!snapshot.nextStep.trimmed().isEmpty())
    {
        lines << snapshot.nextStep.trimmed();
    }
    if (!snapshot.statusText.trimmed().isEmpty())
    {
        lines << snapshot.statusText.trimmed();
    }
    if (lines.isEmpty())
    {
        lines << QStringLiteral("No quest result");
    }
    if (m_label != nullptr)
    {
        m_label->setText(lines.join(QLatin1Char('\n')));
    }
    ++m_updateCount;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_WIDGET_UPDATED_FROM_EXISTING_STATE"),
                                  QJsonObject{{QStringLiteral("visible"), snapshot.visible},
                                              {QStringLiteral("state_available"), snapshot.stateAvailable},
                                              {QStringLiteral("status"), static_cast<int>(snapshot.status)},
                                              {QStringLiteral("freshness"), snapshot.freshness}});
}

void QuestAssistWidget::setEmptyState()
{
    if (m_label != nullptr)
    {
        m_label->setText(QStringLiteral("No quest result"));
    }
}

int QuestAssistWidget::updateCount() const { return m_updateCount; }

QString QuestAssistWidget::currentTextForDiagnostics() const
{
    return m_label != nullptr ? m_label->text() : QString();
}
