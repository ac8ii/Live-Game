#pragma once

#include "feed/game_memory_record.h"
#include "feed/game_memory_runtime_eligibility_model.h"

#include <QString>
#include <QStringList>
#include <QVector>

struct GameMemoryRetrievalRequest
{
    bool enabled = false;

    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;

    QString phraseIdentityId;
    QString sourceHash;

    int maxRecords = 3;
    int maxCharsPerRecord = 180;
    int maxTotalChars = 600;
    int maxSourcePhraseChars = 80;
    int maxCorrectedTextChars = 100;

    bool profileRequired = false;
    bool allowProbeText = false;
    bool diagnosticsEnabled = true;
};

struct GameMemoryRetrievalSelectedEntry
{
    QString memoryRecordId;
    QString candidateId;
    QString approvalId;
    QString correctionId;
    QString phraseIdentityId;
    QString phraseScopeKeyHash;

    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;

    QString sourceHash;
    QString correctedTranslationHash;
    QString originalTranslationHash;

    QString memoryType;
    QString memoryState;
    QString privacyState;

    int rank = 0;
    int score = 0;
    QStringList rankReasons;

    int sourceTextLength = 0;
    int correctedTextLength = 0;

    QString probeSourceText;
    QString probeCorrectedTranslatedText;

    bool probeTextIncluded = false;
    bool promptReady = false;
};

struct GameMemoryRetrievalBlockedEntry
{
    QString memoryRecordId;
    QString phraseIdentityId;
    QString reason;
};

struct GameMemoryRetrievalResult
{
    bool enabled = false;
    bool published = false;
    QString reason;

    int consideredCount = 0;
    int eligibleInputCount = 0;
    int selectedCount = 0;
    int blockedCount = 0;
    int duplicateBlockedCount = 0;
    int staleBlockedCount = 0;
    int conflictBlockedCount = 0;
    int budgetBlockedCount = 0;

    QVector<GameMemoryRetrievalSelectedEntry> selected;
    QVector<GameMemoryRetrievalBlockedEntry> blocked;
    bool diagnosticsEnabled = true;
};

class GameMemoryRetrievalPolicyModel final
{
public:
    GameMemoryRetrievalResult retrieve(
        const QVector<GameMemoryRecord> &records,
        const QVector<GameMemoryRuntimeEligibility> &eligibility,
        const GameMemoryRetrievalRequest &request) const;
};
