#pragma once

#include "feed/game_memory_retrieval_policy_model.h"

#include <QString>
#include <QVector>

struct GameMemoryPromptPayloadOptions
{
    bool enabled = false;

    int maxRecords = 3;
    int maxSourcePhraseChars = 80;
    int maxCorrectedTextChars = 100;
    int maxTotalChars = 600;
    int maxPromptTokens = 160;

    bool allowPayloadText = false;
    bool diagnosticsEnabled = true;
};

struct GameMemoryPromptPayloadEntry
{
    QString memoryRecordId;
    QString phraseIdentityId;
    QString gameId;
    QString profileId;
    QString sourceLanguage;
    QString targetLanguage;

    QString sanitizedSource;
    QString sanitizedPreferredTranslation;

    int sourceLength = 0;
    int preferredTranslationLength = 0;
    int rank = 0;

    bool promptReady = false;
    QString reason;
};

struct GameMemoryPromptPayloadBlockedEntry
{
    QString memoryRecordId;
    QString phraseIdentityId;
    QString reason;
};

struct GameMemoryPromptPayloadResult
{
    bool enabled = false;
    bool produced = false;
    QString reason;

    int selectedInputCount = 0;
    int emittedCount = 0;
    int skippedCount = 0;
    int budgetBlockedCount = 0;
    int sanitizedEmptyCount = 0;
    int promptReadyCount = 0;
    int totalChars = 0;

    QString payloadText;

    QVector<GameMemoryPromptPayloadEntry> entries;
    QVector<GameMemoryPromptPayloadBlockedEntry> blocked;
    bool diagnosticsEnabled = true;
};

class GameMemoryPromptPayloadModel final
{
public:
    GameMemoryPromptPayloadResult buildPayload(
        const GameMemoryRetrievalResult &retrieval,
        const GameMemoryPromptPayloadOptions &options) const;
};
