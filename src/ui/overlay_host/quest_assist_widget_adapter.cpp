#include "ui/overlay_host/quest_assist_widget_adapter.h"

#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

#include <QJsonObject>

namespace
{

QString firstDisplayText(const std::initializer_list<QString> values)
{
    for (const QString &value : values)
    {
        const QString normalized = Utility::normalizeDisplayText(value);
        if (!normalized.isEmpty())
        {
            return normalized;
        }
    }
    return {};
}

QString statusName(const QuestAssistCardStatus status)
{
    switch (status)
    {
    case QuestAssistCardStatus::Hidden:
        return QStringLiteral("hidden");
    case QuestAssistCardStatus::Empty:
        return QStringLiteral("empty");
    case QuestAssistCardStatus::Loading:
        return QStringLiteral("loading");
    case QuestAssistCardStatus::Ready:
        return QStringLiteral("ready");
    case QuestAssistCardStatus::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("empty");
}

QString freshnessFor(const QDateTime &lastUpdatedAt)
{
    if (!lastUpdatedAt.isValid())
    {
        return QStringLiteral("unknown");
    }
    const qint64 ageMs = lastUpdatedAt.msecsTo(QDateTime::currentDateTimeUtc());
    if (ageMs < 0)
    {
        return QStringLiteral("future");
    }
    if (ageMs <= 15 * 60 * 1000)
    {
        return QStringLiteral("fresh");
    }
    return QStringLiteral("stale");
}

bool hasDisplayContent(const QuestAssistWidgetAdapterSnapshot &snapshot)
{
    return !snapshot.title.isEmpty()
        || !snapshot.objective.isEmpty()
        || !snapshot.nextStep.isEmpty()
        || !snapshot.statusText.isEmpty();
}

} // namespace

QuestAssistWidgetAdapter::QuestAssistWidgetAdapter()
{
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_QUEST_ADAPTER_CREATED"), QJsonObject{});
}

QuestAssistWidgetAdapterSnapshot QuestAssistWidgetAdapter::snapshotFromState(const QuestAssistCardState &state) const
{
    QuestAssistWidgetAdapterSnapshot snapshot;
    snapshot.title = firstDisplayText({state.title,
                                       state.translatedMissionText,
                                       state.originalQuestTitle,
                                       state.rawMissionText});
    snapshot.objective = firstDisplayText({state.objective,
                                           state.translatedObjectiveText,
                                           state.destinationOrTarget,
                                           state.visibleSourceSummary});
    snapshot.nextStep = firstDisplayText({state.nextStep, state.hint});
    snapshot.statusText = firstDisplayText({state.statusText, state.confidence});
    snapshot.lastUpdatedAt = state.lastUpdatedAt;
    snapshot.freshness = freshnessFor(state.lastUpdatedAt);
    snapshot.status = state.status;
    snapshot.visible = state.visible;
    snapshot.stateAvailable = hasDisplayContent(snapshot)
        || state.status == QuestAssistCardStatus::Loading
        || state.status == QuestAssistCardStatus::Error;

    PipelineDiagnostics::logEvent(snapshot.stateAvailable
                                      ? QStringLiteral("OWS_QUEST_ADAPTER_STATE_AVAILABLE")
                                      : QStringLiteral("OWS_QUEST_ADAPTER_STATE_EMPTY"),
                                  QJsonObject{{QStringLiteral("status"), statusName(state.status)},
                                              {QStringLiteral("visible"), state.visible},
                                              {QStringLiteral("freshness"), snapshot.freshness},
                                              {QStringLiteral("has_title"), !snapshot.title.isEmpty()},
                                              {QStringLiteral("has_objective"), !snapshot.objective.isEmpty()},
                                              {QStringLiteral("has_next_step"), !snapshot.nextStep.isEmpty()}});
    return snapshot;
}
