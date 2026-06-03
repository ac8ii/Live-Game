#pragma once

#include "feed/game_memory_model.h"

#include <QString>

struct GameMemoryStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int schemaVersion = 1;
    int recordCount = 0;
    qint64 bytes = 0;
};

class GameMemoryStore final
{
public:
    static constexpr int kSchemaVersion = 1;

    explicit GameMemoryStore(QString path = QString());

    QString path() const;
    GameMemoryStoreResult save(const GameMemoryModel &model, bool enabled) const;
    GameMemoryStoreResult load(GameMemoryModel *model, bool enabled) const;

    static QString defaultStorePath();

private:
    QString m_path;
};
