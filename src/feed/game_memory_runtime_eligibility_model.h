#pragma once

#include "feed/game_memory_read_model.h"

#include <QString>
#include <QVector>

struct GameMemoryRuntimeScope
{
    bool enabled = false;
    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;
    bool profileRequired = false;
    bool diagnosticsEnabled = true;
    QString candidateState;
    QString approvalState;
    QString correctionStatus;
    QString correctionPrivacyState;
    bool phraseIdentityKnown = false;
    bool phraseIdentityValid = false;
    bool scopeGateKnown = false;
    bool scopeGatePassed = false;
    bool conflictBlocked = false;
};

struct GameMemoryRuntimeEligibility
{
    bool enabled = false;
    bool eligible = false;
    bool blocked = true;
    QString reason;

    QString memoryRecordId;
    QString candidateId;
    QString approvalId;
    QString correctionId;
    QString phraseIdentityId;
    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;

    QString memoryState;
    QString privacyState;
    QString memoryType;
    int ingestionVersion = 1;

    bool hasFullText = false;
    int sourceTextLength = 0;
    int correctedTextLength = 0;

    bool gameScopeMatched = false;
    bool profileScopeMatched = false;
    bool languageScopeMatched = false;
    bool privacyPassed = false;
    bool statePassed = false;
    bool relatedStatePassed = true;
    bool phraseIdentityPassed = true;
    bool scopeGatePassed = true;
    bool conflictFree = true;
    bool promptPolicyDefined = false;
    bool runtimeConsumable = false;
    bool diagnosticsEnabled = true;
};

struct GameMemoryRuntimeEligibilitySnapshot
{
    bool enabled = false;
    bool published = false;
    QString reason;
    int recordCount = 0;
    int eligibleCount = 0;
    int blockedCount = 0;
    bool diagnosticsEnabled = true;
    QVector<GameMemoryRuntimeEligibility> entries;
};

class GameMemoryRuntimeEligibilityModel final
{
public:
    GameMemoryRuntimeEligibility evaluateRecord(
        const GameMemoryRecord &record,
        const GameMemoryRuntimeScope &scope) const;

    GameMemoryRuntimeEligibilitySnapshot evaluateSnapshot(
        const GameMemoryReadbackResult &readback,
        const GameMemoryRuntimeScope &scope) const;
};
