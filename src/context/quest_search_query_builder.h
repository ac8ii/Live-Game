#pragma once

#include <QString>

struct QuestSearchQueryInput
{
    QString gameId;
    QString gameTitle;
    QString questTitle;
    QString fallbackQuestTitle;
    QString ocrObjectiveText;
    QString ocrObjectiveTitle;
    QString searchPhraseEnglish;
};

class QuestSearchQueryBuilder final
{
public:
    static QString canonicalGameTitle(const QString &gameId, const QString &fallbackTitle);
    static QString bestQuestPhrase(const QuestSearchQueryInput &input);
    static QString buildYouTubeSearchQuery(const QuestSearchQueryInput &input);
};
