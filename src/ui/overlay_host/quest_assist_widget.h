#pragma once

#include "ui/overlay_host/overlay_widget.h"
#include "ui/overlay_host/quest_assist_widget_adapter.h"
#include "ui/quest_assist_card_state.h"

#include <QLabel>
#include <QWidget>

class QuestAssistWidget final : public QWidget, public IOverlayWidget
{
public:
    explicit QuestAssistWidget(QString widgetId, QWidget *parent = nullptr);
    ~QuestAssistWidget() override = default;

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

    void setState(const QuestAssistCardState &state);
    void setAdapterSnapshot(const QuestAssistWidgetAdapterSnapshot &snapshot);
    void setEmptyState();
    int updateCount() const;
    QString currentTextForDiagnostics() const;

private:
    QString m_widgetId;
    OverlayWidgetGeometryPreference m_geometryPreference;
    QLabel *m_label = nullptr;
    QuestAssistWidgetAdapter m_adapter;
    bool m_initialized = false;
    bool m_visible = false;
    int m_updateCount = 0;
};
