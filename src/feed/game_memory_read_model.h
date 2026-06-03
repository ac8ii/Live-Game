#pragma once

#include "feed/game_memory_model.h"

#include <QString>
#include <QVector>

struct GameMemoryAuditEntry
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
    int ingestionVersion = 1;

    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    qint64 revokedAtMs = 0;
    qint64 invalidatedAtMs = 0;
    qint64 tombstonedAtMs = 0;

    bool hasFullText = false;
    int sourceTextLength = 0;
    int correctedTextLength = 0;
    bool runtimeConsumable = false;
    QString runtimeBlockedReason = QStringLiteral("runtime_consumption_not_enabled");
};

struct GameMemoryReadbackResult
{
    bool enabled = false;
    bool published = false;
    QString reason;
    int recordCount = 0;
    int activeCount = 0;
    int revokedCount = 0;
    int invalidatedCount = 0;
    int blockedCount = 0;
    int tombstonedCount = 0;
    QVector<GameMemoryAuditEntry> entries;
};

class GameMemoryReadModel final
{
public:
    explicit GameMemoryReadModel(const GameMemoryModel *model = nullptr);

    void setModel(const GameMemoryModel *model);

    GameMemoryReadbackResult snapshot(bool enabled, int limit = 0) const;

private:
    const GameMemoryModel *m_model = nullptr;
};
