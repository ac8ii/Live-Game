#include "ui/overlay_host/overlay_subtitle_widget_shell.h"

#include <QLabel>
#include <QVBoxLayout>

#include <utility>

OverlaySubtitleWidgetShell::OverlaySubtitleWidgetShell(QString widgetId, QWidget *parent)
    : QWidget(parent)
    , m_widgetId(std::move(widgetId))
{
    m_geometryPreference.anchor = OverlayAnchor::BottomCenter;
    m_geometryPreference.preferredSize = QSize(560, 96);
    m_geometryPreference.margins = QMargins(32, 32, 32, 32);

    setWindowFlags(Qt::Tool
                   | Qt::FramelessWindowHint
                   | Qt::WindowStaysOnTopHint
                   | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 10, 16, 10);
    layout->setSpacing(4);

    m_label = new QLabel(QStringLiteral("Diagnostic shadow overlay - non-production"), this);
    m_label->setAlignment(Qt::AlignCenter);
    m_label->setWordWrap(true);
    m_label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_label->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_label);

    m_badge = new QLabel(QStringLiteral("mock data only"), this);
    m_badge->setAlignment(Qt::AlignCenter);
    m_badge->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_badge->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(m_badge);

    setStyleSheet(QStringLiteral(
        "OverlaySubtitleWidgetShell {"
        "background: rgba(14, 18, 24, 200);"
        "border: 1px solid rgba(180, 210, 255, 220);"
        "border-radius: 6px;"
        "}"
        "QLabel {"
        "color: rgb(245, 248, 255);"
        "font-size: 14px;"
        "font-weight: 600;"
        "}"
        "QLabel + QLabel {"
        "color: rgba(245, 248, 255, 150);"
        "font-size: 10px;"
        "font-weight: 500;"
        "}"));
    hide();
}

QString OverlaySubtitleWidgetShell::widgetId() const
{
    return m_widgetId;
}

OverlayWidgetType OverlaySubtitleWidgetShell::widgetType() const
{
    return OverlayWidgetType::DiagnosticSubtitleShell;
}

OverlayWidgetLayer OverlaySubtitleWidgetShell::zOrderLayer() const
{
    return OverlayWidgetLayer::Diagnostics;
}

OverlayWidgetGeometryPreference OverlaySubtitleWidgetShell::geometryPreference() const
{
    return m_geometryPreference;
}

bool OverlaySubtitleWidgetShell::initialize()
{
    m_initialized = true;
    QWidget::setVisible(false);
    m_visible = false;
    return true;
}

void OverlaySubtitleWidgetShell::shutdown()
{
    QWidget::hide();
    m_visible = false;
    m_initialized = false;
}

void OverlaySubtitleWidgetShell::updateGeometry(const QRect &geometry)
{
    QWidget::setGeometry(geometry);
}

void OverlaySubtitleWidgetShell::setVisible(const bool visible)
{
    m_visible = visible && m_initialized;
    QWidget::setVisible(m_visible);
}

bool OverlaySubtitleWidgetShell::isVisible() const
{
    return m_visible && QWidget::isVisible();
}

bool OverlaySubtitleWidgetShell::isInteractive() const
{
    return false;
}

bool OverlaySubtitleWidgetShell::isClickThrough() const
{
    return true;
}

void OverlaySubtitleWidgetShell::setDiagnosticText(const QString &text)
{
    if (m_label != nullptr)
    {
        m_label->setText(text.trimmed().isEmpty()
                             ? QStringLiteral("Diagnostic shadow overlay - non-production")
                             : text.trimmed());
    }
}

QString OverlaySubtitleWidgetShell::diagnosticText() const
{
    return m_label != nullptr ? m_label->text() : QString();
}

bool OverlaySubtitleWidgetShell::setMockCommittedSubtitle(const OverlayMockCommittedSubtitle &subtitle)
{
    if (!subtitle.diagnosticOnly || subtitle.text.trimmed().isEmpty())
    {
        return false;
    }

    m_mockSubtitleActive = true;
    m_lastMockSubtitleText = subtitle.text.trimmed();
    ++m_mockSubtitleRenderCount;
    if (m_label != nullptr)
    {
        m_label->setText(m_lastMockSubtitleText);
    }
    if (m_badge != nullptr)
    {
        m_badge->setText(QStringLiteral("diagnostic mock - %1 r%2 %3")
                             .arg(subtitle.utteranceId.trimmed().isEmpty()
                                      ? QStringLiteral("mock-utterance")
                                      : subtitle.utteranceId.trimmed(),
                                  QString::number(subtitle.revision),
                                  subtitle.final ? QStringLiteral("final") : QStringLiteral("draft")));
    }
    return true;
}

void OverlaySubtitleWidgetShell::clearMockCommittedSubtitle()
{
    m_mockSubtitleActive = false;
    m_lastMockSubtitleText.clear();
    if (m_label != nullptr)
    {
        m_label->setText(QStringLiteral("Diagnostic shadow overlay - non-production"));
    }
    if (m_badge != nullptr)
    {
        m_badge->setText(QStringLiteral("mock data only"));
    }
}

QString OverlaySubtitleWidgetShell::lastMockSubtitleText() const
{
    return m_lastMockSubtitleText;
}

int OverlaySubtitleWidgetShell::mockSubtitleRenderCount() const
{
    return m_mockSubtitleRenderCount;
}

bool OverlaySubtitleWidgetShell::mockSubtitleActive() const
{
    return m_mockSubtitleActive;
}

bool OverlaySubtitleWidgetShell::setStagedCommittedSubtitleCopy(const OverlayStagedCommittedSubtitleCopy &subtitle)
{
    if (!subtitle.diagnosticOnly
        || !subtitle.immutableCopyOnly
        || subtitle.diagnosticSourceMarker != QStringLiteral("staged_committed_copy")
        || subtitle.text.trimmed().isEmpty())
    {
        return false;
    }

    m_stagedCopyActive = true;
    m_lastStagedSubtitleText = subtitle.text.trimmed();
    m_lastStagedUtteranceId = subtitle.utteranceId.trimmed();
    m_lastStagedPatchKind = subtitle.copiedPatchKind.trimmed();
    m_lastStagedRevision = subtitle.revision;
    ++m_stagedCopyRenderCount;
    if (m_label != nullptr)
    {
        m_label->setText(m_lastStagedSubtitleText);
    }
    if (m_badge != nullptr)
    {
        const QString utteranceId = m_lastStagedUtteranceId.isEmpty()
            ? QStringLiteral("staged-utterance")
            : m_lastStagedUtteranceId;
        const QString patchKind = m_lastStagedPatchKind.isEmpty()
            ? QStringLiteral("metadata")
            : m_lastStagedPatchKind;
        m_badge->setText(QStringLiteral("diagnostic staged copy - %1 r%2 %3 %4")
                             .arg(utteranceId,
                                  QString::number(m_lastStagedRevision),
                                  subtitle.final ? QStringLiteral("final") : QStringLiteral("draft"),
                                  patchKind));
    }
    return true;
}

void OverlaySubtitleWidgetShell::clearStagedCommittedSubtitleCopy()
{
    m_stagedCopyActive = false;
    m_lastStagedSubtitleText.clear();
    m_lastStagedUtteranceId.clear();
    m_lastStagedPatchKind.clear();
    m_lastStagedRevision = 0;
    if (m_label != nullptr)
    {
        m_label->setText(QStringLiteral("Diagnostic shadow overlay - non-production"));
    }
    if (m_badge != nullptr)
    {
        m_badge->setText(QStringLiteral("mock data only"));
    }
}

QString OverlaySubtitleWidgetShell::lastStagedSubtitleText() const
{
    return m_lastStagedSubtitleText;
}

QString OverlaySubtitleWidgetShell::lastStagedUtteranceId() const
{
    return m_lastStagedUtteranceId;
}

int OverlaySubtitleWidgetShell::lastStagedRevision() const
{
    return m_lastStagedRevision;
}

QString OverlaySubtitleWidgetShell::lastStagedPatchKind() const
{
    return m_lastStagedPatchKind;
}

int OverlaySubtitleWidgetShell::stagedCopyRenderCount() const
{
    return m_stagedCopyRenderCount;
}

bool OverlaySubtitleWidgetShell::stagedCopyActive() const
{
    return m_stagedCopyActive;
}

bool OverlaySubtitleWidgetShell::deliverDiagnosticShadowSubtitleCopy(const OverlayStagedCommittedSubtitleCopy &subtitle)
{
    return setStagedCommittedSubtitleCopy(subtitle);
}

void OverlaySubtitleWidgetShell::clearDiagnosticShadowSubtitleCopy()
{
    clearStagedCommittedSubtitleCopy();
}

QString OverlaySubtitleWidgetShell::lastShadowSubtitleText() const
{
    return lastStagedSubtitleText();
}

QString OverlaySubtitleWidgetShell::lastShadowUtteranceId() const
{
    return lastStagedUtteranceId();
}

int OverlaySubtitleWidgetShell::lastShadowRevision() const
{
    return lastStagedRevision();
}

QString OverlaySubtitleWidgetShell::lastShadowPatchKind() const
{
    return lastStagedPatchKind();
}

int OverlaySubtitleWidgetShell::shadowSubtitleRenderCount() const
{
    return stagedCopyRenderCount();
}

bool OverlaySubtitleWidgetShell::shadowSubtitleActive() const
{
    return stagedCopyActive();
}

bool OverlaySubtitleWidgetShell::receivedRealSubtitleEvents() const
{
    return m_receivedRealSubtitleEvents;
}

bool OverlaySubtitleWidgetShell::handledProgressivePatchMetadata() const
{
    return m_handledProgressivePatchMetadata;
}

bool OverlaySubtitleWidgetShell::inputTransparent() const
{
    return testAttribute(Qt::WA_TransparentForMouseEvents);
}

bool OverlaySubtitleWidgetShell::noFocusPolicy() const
{
    return focusPolicy() == Qt::NoFocus && (windowFlags() & Qt::WindowDoesNotAcceptFocus);
}

bool OverlaySubtitleWidgetShell::nonInteractivePolicy() const
{
    return !isInteractive();
}
