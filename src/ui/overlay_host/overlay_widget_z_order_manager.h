#pragma once

#include "ui/overlay_host/overlay_widget.h"

#include <QVector>

class OverlayWidgetZOrderManager final
{
public:
    QVector<IOverlayWidget *> orderedBackToFront(const QVector<IOverlayWidget *> &widgets) const;
    bool subtitleOutranksFeedAndQuest() const;
    bool questCanCoverSubtitleByDefault() const;
    bool validateDefaultPolicy() const;
};

