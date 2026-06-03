#pragma once

#include "ui/quest_assist_card_state.h"

#include <QDateTime>
#include <QString>

struct QuestAssistWidgetAdapterSnapshot
{
    QString title;
    QString objective;
    QString nextStep;
    QString statusText;
    QString freshness;
    QDateTime lastUpdatedAt;
    QuestAssistCardStatus status = QuestAssistCardStatus::Empty;
    bool visible = false;
    bool stateAvailable = false;
};

class QuestAssistWidgetAdapter final
{
public:
    QuestAssistWidgetAdapter();

    QuestAssistWidgetAdapterSnapshot snapshotFromState(const QuestAssistCardState &state) const;
};
