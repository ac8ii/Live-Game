#pragma once

#include "feed/game_memory_record.h"

#include <QVector>

class GameMemoryStore;
struct GameMemoryStoreResult;

struct GameMemoryModelResult
{
    bool accepted = false;
    bool rejected = false;
    QString memoryRecordId;
    QString reason;
};

class GameMemoryModel final
{
public:
    GameMemoryModelResult addRecord(GameMemoryRecord record, bool enabled);
    GameMemoryModelResult revokeRecord(const QString &memoryRecordId,
                                       const QString &reason,
                                       bool enabled);
    GameMemoryModelResult invalidateRecord(const QString &memoryRecordId,
                                           const QString &reason,
                                           bool enabled);
    GameMemoryModelResult tombstoneRecord(const QString &memoryRecordId,
                                          const QString &reason,
                                          bool clearFullText,
                                          bool enabled);
    GameMemoryModelResult importRecordFromStore(GameMemoryRecord record);

    GameMemoryStoreResult loadFromStore(const GameMemoryStore &store, bool enabled);
    GameMemoryStoreResult saveToStore(const GameMemoryStore &store, bool enabled) const;

    QVector<GameMemoryRecord> records() const;
    GameMemoryRecord recordForId(const QString &memoryRecordId) const;
    GameMemoryRecord recordForCandidateId(const QString &candidateId) const;
    GameMemoryRecord recordForPhraseIdentityId(const QString &phraseIdentityId) const;
    int size() const;
    bool isEmpty() const;
    void clear();

    static bool isValidMemoryState(const QString &state);
    static bool isValidMemoryType(const QString &memoryType);
    static bool isValidPersistedRecord(const GameMemoryRecord &record, QString *error = nullptr);

private:
    QString validateRecord(const GameMemoryRecord &record, bool enabled, bool persisted) const;
    void normalizeRecord(GameMemoryRecord *record) const;
    int findRecordIndex(const GameMemoryRecord &record) const;
    int findRecordIndexById(const QString &memoryRecordId) const;
    QString makeMemoryRecordId(const GameMemoryRecord &record) const;
    GameMemoryModelResult updateRecordState(const QString &memoryRecordId,
                                            const QString &state,
                                            const QString &eventName,
                                            const QString &reason,
                                            bool clearFullText,
                                            bool enabled);
    void emitDiagnostic(const QString &eventName,
                        const GameMemoryRecord &record,
                        const GameMemoryModelResult &result,
                        bool enabled,
                        const QString &reason) const;
    void emitSummary() const;

    QVector<GameMemoryRecord> m_records;
};
