#pragma once

#include "feed/translation_feed_entry.h"
#include "ui/overlay_host/overlay_widget.h"

#include <QLabel>
#include <QVector>
#include <QWidget>

class TranslationFeedMiniWidget final : public QWidget, public IOverlayWidget
{
public:
    explicit TranslationFeedMiniWidget(QString widgetId, QWidget *parent = nullptr);
    ~TranslationFeedMiniWidget() override = default;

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

    void setEntries(const QVector<TranslationFeedEntry> &entries);
    int updateCount() const;

private:
    static QString compact(const QString &text, int maxChars);

    QString m_widgetId;
    OverlayWidgetGeometryPreference m_geometryPreference;
    QLabel *m_label = nullptr;
    bool m_initialized = false;
    bool m_visible = false;
    int m_updateCount = 0;
};
