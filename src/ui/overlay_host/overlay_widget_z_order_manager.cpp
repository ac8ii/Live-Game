#include "ui/overlay_host/overlay_widget_z_order_manager.h"

#include <algorithm>

QVector<IOverlayWidget *> OverlayWidgetZOrderManager::orderedBackToFront(const QVector<IOverlayWidget *> &widgets) const
{
    QVector<IOverlayWidget *> ordered = widgets;
    std::stable_sort(ordered.begin(), ordered.end(), [](const IOverlayWidget *left, const IOverlayWidget *right) {
        const int leftLayer = left != nullptr ? static_cast<int>(left->zOrderLayer()) : -1;
        const int rightLayer = right != nullptr ? static_cast<int>(right->zOrderLayer()) : -1;
        return leftLayer < rightLayer;
    });
    return ordered;
}

bool OverlayWidgetZOrderManager::subtitleOutranksFeedAndQuest() const
{
    return static_cast<int>(OverlayWidgetLayer::Subtitle) > static_cast<int>(OverlayWidgetLayer::FeedMini)
        && static_cast<int>(OverlayWidgetLayer::Subtitle) > static_cast<int>(OverlayWidgetLayer::QuestAssist);
}

bool OverlayWidgetZOrderManager::questCanCoverSubtitleByDefault() const
{
    return static_cast<int>(OverlayWidgetLayer::QuestAssist) > static_cast<int>(OverlayWidgetLayer::Subtitle);
}

bool OverlayWidgetZOrderManager::validateDefaultPolicy() const
{
    return subtitleOutranksFeedAndQuest() && !questCanCoverSubtitleByDefault();
}

