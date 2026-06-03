#pragma once

#include "core/dialogue_display_commit_gate.h"
#include "streaming/StreamingTypes.hpp"
#include "ui/overlay_host/overlay_widget.h"

#include <QHash>
#include <QLabel>
#include <QWidget>

class ProductionSubtitleWidget final : public QWidget, public IOverlayWidget
{
public:
    explicit ProductionSubtitleWidget(QString widgetId, QWidget *parent = nullptr);
    ~ProductionSubtitleWidget() override = default;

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

    bool renderCommittedSubtitle(const DialogueDisplayCandidate &candidate);
    bool renderStreamingSubtitle(const StreamingOverlayLine &line);
    void clearSubtitle();

    int renderedCount() const;
    int updatedCount() const;
    int duplicateSuppressedCount() const;
    int fallbackRequiredCount() const;
    bool inputTransparent() const;
    bool noFocusPolicy() const;
    bool nonInteractivePolicy() const;

private:
    QString displayTextForCandidate(const DialogueDisplayCandidate &candidate) const;
    bool setSubtitleText(const QString &unitId, const QString &text, bool final);

    QString m_widgetId;
    OverlayWidgetGeometryPreference m_geometryPreference;
    QLabel *m_label = nullptr;
    QLabel *m_badge = nullptr;
    bool m_initialized = false;
    bool m_visible = false;
    QString m_activeUnitId;
    QString m_activeText;
    QHash<QString, QString> m_textByUnitId;
    int m_renderedCount = 0;
    int m_updatedCount = 0;
    int m_duplicateSuppressedCount = 0;
    int m_fallbackRequiredCount = 0;
};

class ProductionSubtitleWidgetPublisher final : public CommittedSubtitlePublisher
{
public:
    ProductionSubtitleWidgetPublisher(ProductionSubtitleWidget *widget,
                                      CommittedSubtitlePublisher *fallbackPublisher);

    void publishCommittedSubtitle(const DialogueDisplayCandidate &candidate) override;

    bool publishStreamingSubtitle(const StreamingOverlayLine &line);
    void setWidget(ProductionSubtitleWidget *widget);
    void setFallbackPublisher(CommittedSubtitlePublisher *fallbackPublisher);
    void setActive(bool active);
    bool active() const;

    int widgetPublishCount() const;
    int fallbackPublishCount() const;
    int droppedCount() const;
    int duplicateProductionSubtitleCount() const;

private:
    void fallback(const DialogueDisplayCandidate &candidate);

    ProductionSubtitleWidget *m_widget = nullptr;
    CommittedSubtitlePublisher *m_fallbackPublisher = nullptr;
    bool m_active = false;
    int m_widgetPublishCount = 0;
    int m_fallbackPublishCount = 0;
    int m_droppedCount = 0;
    int m_duplicateProductionSubtitleCount = 0;
};
