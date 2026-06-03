#pragma once

#include "feed/game_memory_runtime_pipeline.h"

#include <QHash>
#include <QMutex>
#include <QString>
#include <QVector>

class GameMemoryRuntimePipelineProvider final
{
public:
    struct StoreFingerprint
    {
        QString path;
        bool exists = false;
        qint64 size = -1;
        qint64 lastModifiedMs = -1;
    };

    struct IndexStats
    {
        bool cacheHit = false;
        bool indexAvailable = false;
        int cachedRecordCount = 0;
        int indexedRecordCount = 0;
        int bucketCandidateCount = 0;
        int scopedRecordCount = 0;
        double indexBuildMs = 0.0;
        double indexLookupMs = 0.0;
    };

    struct RuntimeIndex
    {
        QHash<QString, QVector<GameMemoryRecord>> byGameTarget;
        QHash<QString, QVector<GameMemoryRecord>> byGameTargetSource;
        int indexedRecordCount = 0;
        double buildMs = 0.0;
    };

    explicit GameMemoryRuntimePipelineProvider(QString storePath = QString());

    QString storePath() const;
    void setStorePath(const QString &storePath);

    GameMemoryRuntimePipelineResult buildPayload(
        const GameMemoryRuntimePipelineRequest &request) const;
    IndexStats lastIndexStats() const;

private:
    void invalidateCache();

    QString m_storePath;
    mutable QMutex m_cacheMutex;
    mutable bool m_cacheValid = false;
    mutable StoreFingerprint m_cachedFingerprint;
    mutable GameMemoryModel m_cachedModel;
    mutable RuntimeIndex m_cachedIndex;
    mutable IndexStats m_lastIndexStats;
};
