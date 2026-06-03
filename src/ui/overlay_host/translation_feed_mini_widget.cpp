#include "ui/overlay_host/translation_feed_mini_widget.h"

#include "core/pipeline_diagnostics.h"

#include <QJsonObject>
#include <QVBoxLayout>

#include <utility>

TranslationFeedMiniWidget::TranslationFeedMiniWidget(QString widgetId, QWidget *parent)
    : QWidget(parent)
    , m_widgetId(std::move(widgetId))
{
    m_geometryPreference.anchor = OverlayAnchor::RightSide;
    m_geometryPreference.preferredSize = QSize(360, 220);
    m_geometryPreference.margins = QMargins(32, 32, 32, 220);

    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setLayoutDirection(Qt::RightToLeft);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    m_label = new QLabel(QStringLiteral("No feed entries"), this);
    m_label->setWordWrap(true);
    m_label->setTextFormat(Qt::PlainText);
    m_label->setAlignment(Qt::AlignTop | Qt::AlignRight);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_label->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_label);

    setStyleSheet(QStringLiteral(
        "TranslationFeedMiniWidget { background: rgba(16, 20, 28, 185); border: 1px solid rgba(120, 160, 210, 160); border-radius: 8px; }"
        "QLabel { color: rgb(238, 242, 250); font-size: 12px; font-weight: 600; }"));
    hide();
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_FEED_MINI_WIDGET_CREATED"),
                                  QJsonObject{{QStringLiteral("widget_id"), m_widgetId}});
}

QString TranslationFeedMiniWidget::widgetId() const { return m_widgetId; }
OverlayWidgetType TranslationFeedMiniWidget::widgetType() const { return OverlayWidgetType::FeedMini; }
OverlayWidgetLayer TranslationFeedMiniWidget::zOrderLayer() const { return OverlayWidgetLayer::FeedMini; }
OverlayWidgetGeometryPreference TranslationFeedMiniWidget::geometryPreference() const { return m_geometryPreference; }

bool TranslationFeedMiniWidget::initialize()
{
    m_initialized = testAttribute(Qt::WA_TransparentForMouseEvents) && focusPolicy() == Qt::NoFocus;
    QWidget::setVisible(false);
    m_visible = false;
    return m_initialized;
}

void TranslationFeedMiniWidget::shutdown()
{
    QWidget::hide();
    m_visible = false;
    m_initialized = false;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_FEED_MINI_WIDGET_SHUTDOWN"),
                                  QJsonObject{{QStringLiteral("updates"), m_updateCount}});
}

void TranslationFeedMiniWidget::updateGeometry(const QRect &geometry) { QWidget::setGeometry(geometry); }
void TranslationFeedMiniWidget::setVisible(const bool visible)
{
    m_visible = visible && m_initialized;
    QWidget::setVisible(m_visible);
    if (!m_visible)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_FEED_MINI_WIDGET_HIDDEN"), QJsonObject{});
    }
}
bool TranslationFeedMiniWidget::isVisible() const { return m_visible && QWidget::isVisible(); }
bool TranslationFeedMiniWidget::isInteractive() const { return false; }
bool TranslationFeedMiniWidget::isClickThrough() const { return true; }

void TranslationFeedMiniWidget::setEntries(const QVector<TranslationFeedEntry> &entries)
{
    QStringList rows;
    const int start = qMax(0, entries.size() - 4);
    for (int i = entries.size() - 1; i >= start; --i)
    {
        const TranslationFeedEntry &entry = entries.at(i);
        const QString text = compact(entry.translatedText.trimmed(), 90);
        if (!text.isEmpty())
        {
            rows << QStringLiteral("- %1").arg(text);
        }
    }
    if (m_label != nullptr)
    {
        m_label->setText(rows.isEmpty() ? QStringLiteral("No feed entries") : rows.join(QLatin1Char('\n')));
    }
    ++m_updateCount;
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_FEED_MINI_WIDGET_UPDATED"),
                                  QJsonObject{{QStringLiteral("entry_count"), entries.size()}});
}

int TranslationFeedMiniWidget::updateCount() const { return m_updateCount; }

QString TranslationFeedMiniWidget::compact(const QString &text, const int maxChars)
{
    const QString normalized = text.simplified();
    return normalized.size() <= maxChars ? normalized : normalized.left(qMax(0, maxChars - 1)) + QStringLiteral("...");
}
