#pragma once

#include <QDateTime>
#include <QString>

struct QuestAssistMission
{
    QString originalTitle;
    QString originalObjective;
    QString translatedTitle;
    QString translatedObjective;
    QString nextStep;
    QString hint;
    QString source;
    QString missionHash;
    QDateTime timestamp;
    double confidence = 0.0;
    bool isFromCache = false;
    bool isFresh = false;
    bool isExpensiveRead = false;
};

enum class QuestAssistCardStatus
{
    Hidden,
    Empty,
    Loading,
    Ready,
    Error
};

struct QuestAssistCardState
{
    QString originalQuestTitle;
    QString rawMissionText;
    QString normalizedMissionText;
    QString translatedMissionText;
    QString translatedObjectiveText;
    QString destinationOrTarget;
    QString visibleSourceSummary;
    QString confidence;
    QString statusText;
    QString missionHash;
    QString questSignature;
    QString questStableSignature;
    QString activeGameId;
    QString activeGameTitle;
    QString requestId;
    QString title;
    QString objective;
    QString nextStep;
    QString hint;
    QString sourceLabel;
    QString noResultGameId;
    QString noResultMissionHash;
    QString noResultReason;
    QDateTime lastUpdatedAt;
    qint64 noResultCooldownUntilMs = 0;
    QuestAssistCardStatus status = QuestAssistCardStatus::Empty;
    bool visible = false;
};
