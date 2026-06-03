#include "ui/overlay_host/production_subtitle_widget.h"

#include "core/pipeline_diagnostics.h"

#include <QJsonObject>
#include <QVBoxLayout>

#include <utility>

ProductionSubtitleWidget::ProductionSubtitleWidget(QString widgetId, QWidget *parent)
    : QWidget(parent)
    , m_widgetId(std::move(widgetId))
{
    m_geometryPreference.anchor = OverlayAnchor::BottomCenter;
    m_geometryPreference.preferredSize = QSize(980, 118);
    m_geometryPreference.margins = QMargins(40, 40, 40, 42);

    setWindowFlags(Qt::Tool
                   | Qt::FramelessWindowHint
                   | Qt::WindowStaysOnTopHint
                   | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setLayoutDirection(Qt::RightToLeft);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 12, 20, 12);
    layout->setSpacing(4);

    m_label = new QLabel(this);
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setWordWrap(true);
    m_label->setTextFormat(Qt::PlainText);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_label->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_label, 1);

    m_badge = new QLabel(QStringLiteral("Overlay Widgets Beta"), this);
    m_badge->setAlignment(Qt::AlignCenter);
    m_badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_badge->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_badge, 0);

    setStyleSheet(QStringLiteral(
        "ProductionSubtitleWidget {"
        "background: rgba(10, 12, 18, 205);"
        "border: 1px solid rgba(235, 218, 172, 210);"
        "border-radius: 8px;"
        "}"
        "QLabel {"
        "color: rgb(255, 248, 230);"
        "font-size: 24px;"
        "font-weight: 700;"
        "}"
        "QLabel + QLabel {"
        "color: rgba(235, 218, 172, 145);"
        "font-size: 10px;"
        "font-weight: 500;"
        "}"));
    hide();

    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_CREATED"),
                                  QJsonObject{{QStringLiteral("widget_id"), m_widgetId}});
}

QString ProductionSubtitleWidget::widgetId() const
{
    return m_widgetId;
}

OverlayWidgetType ProductionSubtitleWidget::widgetType() const
{
    return OverlayWidgetType::Subtitle;
}

OverlayWidgetLayer ProductionSubtitleWidget::zOrderLayer() const
{
    return OverlayWidgetLayer::Subtitle;
}

OverlayWidgetGeometryPreference ProductionSubtitleWidget::geometryPreference() const
{
    return m_geometryPreference;
}

bool ProductionSubtitleWidget::initialize()
{
    m_initialized = inputTransparent() && noFocusPolicy() && nonInteractivePolicy();
    QWidget::setVisible(false);
    m_visible = false;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_NO_FOCUS"),
                                  QJsonObject{{QStringLiteral("pass"), noFocusPolicy()}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_CLICK_THROUGH"),
                                  QJsonObject{{QStringLiteral("pass"), inputTransparent()}});
    return m_initialized;
}

void ProductionSubtitleWidget::shutdown()
{
    QWidget::hide();
    clearSubtitle();
    m_visible = false;
    m_initialized = false;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_SHUTDOWN"),
                                  QJsonObject{{QStringLiteral("rendered"), m_renderedCount},
                                              {QStringLiteral("updated"), m_updatedCount}});
}

void ProductionSubtitleWidget::updateGeometry(const QRect &geometry)
{
    QWidget::setGeometry(geometry);
}

void ProductionSubtitleWidget::setVisible(const bool visible)
{
    m_visible = visible && m_initialized;
    QWidget::setVisible(m_visible);
}

bool ProductionSubtitleWidget::isVisible() const
{
    return m_visible && QWidget::isVisible();
}

bool ProductionSubtitleWidget::isInteractive() const
{
    return false;
}

bool ProductionSubtitleWidget::isClickThrough() const
{
    return true;
}

bool ProductionSubtitleWidget::renderCommittedSubtitle(const DialogueDisplayCandidate &candidate)
{
    if (!m_initialized)
    {
        ++m_fallbackRequiredCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_FALLBACK"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("not_initialized")}});
        return false;
    }

    const QString unitId = candidate.subtitleUnitId.trimmed().isEmpty()
        ? candidate.logicalRequestId.trimmed()
        : candidate.subtitleUnitId.trimmed();
    const QString text = displayTextForCandidate(candidate).trimmed();
    if (unitId.isEmpty() || text.isEmpty())
    {
        ++m_fallbackRequiredCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_FALLBACK"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("empty_unit_or_text")}});
        return false;
    }

    return setSubtitleText(unitId, text, candidate.finalPresentation || candidate.progressiveFinal);
}

bool ProductionSubtitleWidget::renderStreamingSubtitle(const StreamingOverlayLine &line)
{
    if (!m_initialized)
    {
        ++m_fallbackRequiredCount;
        return false;
    }
    const QString unitId = !line.subtitleUnitId.trimmed().isEmpty()
        ? line.subtitleUnitId.trimmed()
        : line.sourceItemId.trimmed();
    const QString text = !line.arabicText.trimmed().isEmpty()
        ? line.arabicText.trimmed()
        : (!line.finalText.trimmed().isEmpty() ? line.finalText.trimmed() : line.previewText.trimmed());
    return setSubtitleText(unitId, text, line.isFinal);
}

void ProductionSubtitleWidget::clearSubtitle()
{
    m_activeUnitId.clear();
    m_activeText.clear();
    m_textByUnitId.clear();
    if (m_label != nullptr)
    {
        m_label->clear();
    }
}

int ProductionSubtitleWidget::renderedCount() const
{
    return m_renderedCount;
}

int ProductionSubtitleWidget::updatedCount() const
{
    return m_updatedCount;
}

int ProductionSubtitleWidget::duplicateSuppressedCount() const
{
    return m_duplicateSuppressedCount;
}

int ProductionSubtitleWidget::fallbackRequiredCount() const
{
    return m_fallbackRequiredCount;
}

bool ProductionSubtitleWidget::inputTransparent() const
{
    return testAttribute(Qt::WA_TransparentForMouseEvents);
}

bool ProductionSubtitleWidget::noFocusPolicy() const
{
    return focusPolicy() == Qt::NoFocus && (windowFlags() & Qt::WindowDoesNotAcceptFocus);
}

bool ProductionSubtitleWidget::nonInteractivePolicy() const
{
    return !isInteractive();
}

QString ProductionSubtitleWidget::displayTextForCandidate(const DialogueDisplayCandidate &candidate) const
{
    const QString unitId = candidate.subtitleUnitId.trimmed().isEmpty()
        ? candidate.logicalRequestId.trimmed()
        : candidate.subtitleUnitId.trimmed();
    const QString current = m_textByUnitId.value(unitId);
    const QString patchKind = candidate.progressivePatchKind.trimmed().toCaseFolded();
    if (!current.isEmpty() && patchKind == QStringLiteral("append_suffix") && !candidate.appendSuffix.isEmpty())
    {
        const int prefixLength = qBound(0, candidate.stablePrefixLength, current.size());
        return current.left(prefixLength) + candidate.appendSuffix;
    }
    if (!current.isEmpty() && patchKind == QStringLiteral("replace_tail") && !candidate.replacementTail.isEmpty())
    {
        const int tailStart = qBound(0, candidate.mutableTailStart, current.size());
        return current.left(tailStart) + candidate.replacementTail;
    }
    return candidate.text;
}

bool ProductionSubtitleWidget::setSubtitleText(const QString &unitId, const QString &text, const bool final)
{
    if (unitId.isEmpty() || text.trimmed().isEmpty())
    {
        ++m_fallbackRequiredCount;
        return false;
    }
    if (m_activeUnitId == unitId && m_activeText == text)
    {
        ++m_duplicateSuppressedCount;
        return true;
    }

    const bool update = m_textByUnitId.contains(unitId);
    m_activeUnitId = unitId;
    m_activeText = text;
    m_textByUnitId.insert(unitId, text);
    if (m_label != nullptr)
    {
        m_label->setText(text);
    }
    if (m_badge != nullptr)
    {
        m_badge->setText(final ? QStringLiteral("final") : QStringLiteral("live"));
    }
    if (!m_visible)
    {
        setVisible(true);
    }
    if (update)
    {
        ++m_updatedCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_UPDATED"),
                                      QJsonObject{{QStringLiteral("unit_id"), unitId},
                                                  {QStringLiteral("chars"), text.size()}});
    }
    else
    {
        ++m_renderedCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_RENDERED"),
                                      QJsonObject{{QStringLiteral("unit_id"), unitId},
                                                  {QStringLiteral("chars"), text.size()}});
    }
    return true;
}

ProductionSubtitleWidgetPublisher::ProductionSubtitleWidgetPublisher(
    ProductionSubtitleWidget *widget,
    CommittedSubtitlePublisher *fallbackPublisher)
    : m_widget(widget)
    , m_fallbackPublisher(fallbackPublisher)
{
}

void ProductionSubtitleWidgetPublisher::publishCommittedSubtitle(const DialogueDisplayCandidate &candidate)
{
    if (m_active && m_widget != nullptr && m_widget->renderCommittedSubtitle(candidate))
    {
        ++m_widgetPublishCount;
        return;
    }
    fallback(candidate);
}

bool ProductionSubtitleWidgetPublisher::publishStreamingSubtitle(const StreamingOverlayLine &line)
{
    if (m_active && m_widget != nullptr && m_widget->renderStreamingSubtitle(line))
    {
        ++m_widgetPublishCount;
        return true;
    }
    return false;
}

void ProductionSubtitleWidgetPublisher::setWidget(ProductionSubtitleWidget *widget)
{
    m_widget = widget;
}

void ProductionSubtitleWidgetPublisher::setFallbackPublisher(CommittedSubtitlePublisher *fallbackPublisher)
{
    m_fallbackPublisher = fallbackPublisher;
}

void ProductionSubtitleWidgetPublisher::setActive(const bool active)
{
    m_active = active;
}

bool ProductionSubtitleWidgetPublisher::active() const
{
    return m_active;
}

int ProductionSubtitleWidgetPublisher::widgetPublishCount() const
{
    return m_widgetPublishCount;
}

int ProductionSubtitleWidgetPublisher::fallbackPublishCount() const
{
    return m_fallbackPublishCount;
}

int ProductionSubtitleWidgetPublisher::droppedCount() const
{
    return m_droppedCount;
}

int ProductionSubtitleWidgetPublisher::duplicateProductionSubtitleCount() const
{
    return m_duplicateProductionSubtitleCount;
}

void ProductionSubtitleWidgetPublisher::fallback(const DialogueDisplayCandidate &candidate)
{
    if (m_fallbackPublisher != nullptr)
    {
        ++m_fallbackPublishCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_SUBTITLE_WIDGET_FALLBACK"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("publisher_fallback")},
                                                  {QStringLiteral("unit_id"), candidate.subtitleUnitId}});
        m_fallbackPublisher->publishCommittedSubtitle(candidate);
        return;
    }
    ++m_droppedCount;
}
