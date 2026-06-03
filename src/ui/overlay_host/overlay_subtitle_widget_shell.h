#pragma once

#include "ui/overlay_host/overlay_widget.h"

#include <QWidget>

class QLabel;

struct OverlayMockCommittedSubtitle
{
    QString text;
    QString sourceText;
    QString utteranceId;
    int revision = 0;
    bool final = true;
    int displayDurationMs = 0;
    QString mockPatchKind;
    bool diagnosticOnly = true;
};

struct OverlayStagedCommittedSubtitleCopy
{
    QString text;
    QString sourceText;
    QString utteranceId;
    int revision = 0;
    bool final = true;
    int displayDurationMs = 0;
    QString copiedPatchKind;
    QString diagnosticSourceMarker = QStringLiteral("staged_committed_copy");
    qint64 copiedFromCommitTimestampMs = 0;
    bool diagnosticOnly = true;
    bool immutableCopyOnly = true;
};

class OverlaySubtitleWidgetShell final : public QWidget, public IOverlayWidget
{
    Q_OBJECT

public:
    explicit OverlaySubtitleWidgetShell(QString widgetId, QWidget *parent = nullptr);
    ~OverlaySubtitleWidgetShell() override = default;

    QString widgetId() const override;
    OverlayWidgetType widgetType() const override;
    OverlayWidgetLayer zOrderLayer() const override;
    OverlayWidgetGeometryPreference geometryPreference() const override;

    bool initialize() override;
    void shutdown() override;
    void updateGeometry(const QRect &geometry) override;
    void setVisible(bool visible) override;
    bool isVisible() const override;
    bool isInteractive() const override;
    bool isClickThrough() const override;

    void setDiagnosticText(const QString &text);
    QString diagnosticText() const;
    bool setMockCommittedSubtitle(const OverlayMockCommittedSubtitle &subtitle);
    void clearMockCommittedSubtitle();
    QString lastMockSubtitleText() const;
    int mockSubtitleRenderCount() const;
    bool mockSubtitleActive() const;
    bool setStagedCommittedSubtitleCopy(const OverlayStagedCommittedSubtitleCopy &subtitle);
    void clearStagedCommittedSubtitleCopy();
    QString lastStagedSubtitleText() const;
    QString lastStagedUtteranceId() const;
    int lastStagedRevision() const;
    QString lastStagedPatchKind() const;
    int stagedCopyRenderCount() const;
    bool stagedCopyActive() const;
    bool deliverDiagnosticShadowSubtitleCopy(const OverlayStagedCommittedSubtitleCopy &subtitle);
    void clearDiagnosticShadowSubtitleCopy();
    QString lastShadowSubtitleText() const;
    QString lastShadowUtteranceId() const;
    int lastShadowRevision() const;
    QString lastShadowPatchKind() const;
    int shadowSubtitleRenderCount() const;
    bool shadowSubtitleActive() const;
    bool receivedRealSubtitleEvents() const;
    bool handledProgressivePatchMetadata() const;
    bool inputTransparent() const;
    bool noFocusPolicy() const;
    bool nonInteractivePolicy() const;

private:
    QString m_widgetId;
    OverlayWidgetGeometryPreference m_geometryPreference;
    QLabel *m_label = nullptr;
    QLabel *m_badge = nullptr;
    bool m_initialized = false;
    bool m_visible = false;
    bool m_receivedRealSubtitleEvents = false;
    bool m_handledProgressivePatchMetadata = false;
    QString m_lastMockSubtitleText;
    int m_mockSubtitleRenderCount = 0;
    bool m_mockSubtitleActive = false;
    QString m_lastStagedSubtitleText;
    QString m_lastStagedUtteranceId;
    QString m_lastStagedPatchKind;
    int m_lastStagedRevision = 0;
    int m_stagedCopyRenderCount = 0;
    bool m_stagedCopyActive = false;
};
