#pragma once

#include "feed/game_memory_model.h"

#include <QString>

struct GameMemoryRuntimePipelineRequest
{
    bool enabled = false;
    bool translationFeedEnabled = false;
    bool userCorrectionsEnabled = false;
    bool gameMemoryEnabled = false;
    bool promptContextEnabled = false;

    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;

    QString currentSourceTextHash;
    QString phraseIdentityId;
    QString sourceHash;

    bool profileRequired = false;
    bool diagnosticsEnabled = true;

    int maxRecords = 3;
    int maxCharsPerRecord = 180;
    int maxTotalChars = 600;
    int maxSourcePhraseChars = 80;
    int maxCorrectedTextChars = 100;
    int maxPromptTokens = 160;
};

struct GameMemoryRuntimePipelineResult
{
    bool enabled = false;
    bool payloadProduced = false;
    QString payloadText;
    int emittedCount = 0;
    QString reason;
    int readbackCount = 0;
    int eligibleCount = 0;
    int selectedCount = 0;
    int blockedCount = 0;
};

class GameMemoryRuntimePipeline final
{
public:
    GameMemoryRuntimePipelineResult buildPayload(
        const GameMemoryModel *memoryModel,
        const GameMemoryRuntimePipelineRequest &request) const;
};
