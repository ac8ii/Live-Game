#include "feed/game_memory_runtime_pipeline_provider.h"

#include "feed/game_memory_model.h"
#include "feed/game_memory_store.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMutexLocker>
#include <QSet>

#include <algorithm>

namespace
{
bool requestStopsBeforeMemory(const GameMemoryRuntimePipelineRequest &request)
{
    return !request.enabled
        || !request.translationFeedEnabled
        || !request.userCorrectionsEnabled
        || !request.gameMemoryEnabled
        || !request.promptContextEnabled;
}

GameMemoryRuntimePipelineProvider::StoreFingerprint fingerprintFor(const GameMemoryStore &store)
{
    const QFileInfo info(store.path());
    GameMemoryRuntimePipelineProvider::StoreFingerprint fingerprint;
    fingerprint.path = store.path();
    fingerprint.exists = info.exists();
    fingerprint.size = fingerprint.exists ? info.size() : -1;
    fingerprint.lastModifiedMs =
        fingerprint.exists ? info.lastModified().toMSecsSinceEpoch() : -1;
    return fingerprint;
}

bool sameFingerprint(const GameMemoryRuntimePipelineProvider::StoreFingerprint &left,
                     const GameMemoryRuntimePipelineProvider::StoreFingerprint &right)
{
    return left.path == right.path
        && left.exists == right.exists
        && left.size == right.size
        && left.lastModifiedMs == right.lastModifiedMs;
}

QString normalized(const QString &value)
{
    return value.trimmed().toCaseFolded();
}

bool sameNormalized(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.trimmed().compare(right.trimmed(), Qt::CaseInsensitive) == 0;
}

bool sameOptionalSourceLanguage(const QString &recordLanguage, const QString &requestLanguage)
{
    return requestLanguage.trimmed().isEmpty() || sameNormalized(recordLanguage, requestLanguage);
}

bool profileMatches(const GameMemoryRecord &record, const GameMemoryRuntimePipelineRequest &request)
{
    return sameNormalized(record.profileId, request.profileId)
        || sameNormalized(record.profileKey, request.profileKey);
}

bool recordCanReachRuntimeRetrieval(const GameMemoryRecord &record,
                                    const GameMemoryRuntimePipelineRequest &request)
{
    const QString state = normalized(record.memoryState);
    const QString privacy = normalized(record.privacyState);
    if (normalized(record.memoryType) != QStringLiteral("correction_phrase_translation"))
    {
        return false;
    }
    if (state != QStringLiteral("active")
        || record.revokedAtMs > 0
        || record.invalidatedAtMs > 0
        || record.tombstonedAtMs > 0)
    {
        return false;
    }
    if (privacy != QStringLiteral("active"))
    {
        return false;
    }
    if (!sameNormalized(record.gameId, request.gameId))
    {
        return false;
    }
    if (!sameNormalized(record.targetLanguage, request.targetLanguage))
    {
        return false;
    }
    if (!sameOptionalSourceLanguage(record.sourceLanguage, request.sourceLanguage))
    {
        return false;
    }
    if (request.profileRequired && !profileMatches(record, request))
    {
        return false;
    }
    if (record.sourceText.trimmed().isEmpty()
        || record.correctedTranslatedText.trimmed().isEmpty())
    {
        return false;
    }
    return true;
}

QString scopeKey(const QString &gameId, const QString &targetLanguage)
{
    return QStringLiteral("%1|%2").arg(normalized(gameId), normalized(targetLanguage));
}

QString sourceScopeKey(const QString &gameId,
                       const QString &targetLanguage,
                       const QString &sourceLanguage)
{
    return QStringLiteral("%1|%2").arg(scopeKey(gameId, targetLanguage), normalized(sourceLanguage));
}

bool recordCanEnterRuntimeIndex(const GameMemoryRecord &record)
{
    const QString state = normalized(record.memoryState);
    const QString privacy = normalized(record.privacyState);
    return normalized(record.memoryType) == QStringLiteral("correction_phrase_translation")
        && state == QStringLiteral("active")
        && record.revokedAtMs <= 0
        && record.invalidatedAtMs <= 0
        && record.tombstonedAtMs <= 0
        && privacy == QStringLiteral("active")
        && !record.gameId.trimmed().isEmpty()
        && !record.targetLanguage.trimmed().isEmpty()
        && !record.sourceLanguage.trimmed().isEmpty()
        && !record.sourceText.trimmed().isEmpty()
        && !record.correctedTranslatedText.trimmed().isEmpty();
}

GameMemoryRuntimePipelineProvider::RuntimeIndex buildRuntimeIndex(
    const QVector<GameMemoryRecord> &records)
{
    QElapsedTimer timer;
    timer.start();

    GameMemoryRuntimePipelineProvider::RuntimeIndex index;
    for (const GameMemoryRecord &record : records)
    {
        if (!recordCanEnterRuntimeIndex(record))
        {
            continue;
        }

        index.byGameTarget[scopeKey(record.gameId, record.targetLanguage)].append(record);
        index.byGameTargetSource[sourceScopeKey(record.gameId,
                                               record.targetLanguage,
                                               record.sourceLanguage)].append(record);
        ++index.indexedRecordCount;
    }

    index.buildMs = static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
    return index;
}

int positiveOrDefault(const int value, const int defaultValue)
{
    return value > 0 ? value : defaultValue;
}

int preselectionLimitFor(const GameMemoryRuntimePipelineRequest &request,
                         const bool strongMatchesAvailable)
{
    const int maxRecords = positiveOrDefault(request.maxRecords, 3);
    if (strongMatchesAvailable)
    {
        return qMax(maxRecords, maxRecords * 2);
    }
    return qMax(8, maxRecords * 4);
}

int candidateScore(const GameMemoryRecord &record,
                   const GameMemoryRuntimePipelineRequest &request)
{
    int score = 0;
    if (sameNormalized(record.phraseIdentityId, request.phraseIdentityId))
    {
        score += 100;
    }
    const QString requestSourceHash = request.sourceHash.trimmed().isEmpty()
        ? request.currentSourceTextHash
        : request.sourceHash;
    if (sameNormalized(record.sourceHash, requestSourceHash))
    {
        score += 40;
    }
    if (profileMatches(record, request))
    {
        score += 30;
    }
    if (sameNormalized(record.gameId, request.gameId))
    {
        score += 20;
    }
    if (sameNormalized(record.targetLanguage, request.targetLanguage))
    {
        score += 10;
    }
    if (sameNormalized(record.sourceLanguage, request.sourceLanguage))
    {
        score += 5;
    }
    return score;
}

bool candidateLess(const GameMemoryRecord &left,
                   const GameMemoryRecord &right,
                   const GameMemoryRuntimePipelineRequest &request)
{
    const int leftScore = candidateScore(left, request);
    const int rightScore = candidateScore(right, request);
    if (leftScore != rightScore)
    {
        return leftScore > rightScore;
    }
    const bool leftPhraseMatch = sameNormalized(left.phraseIdentityId, request.phraseIdentityId);
    const bool rightPhraseMatch = sameNormalized(right.phraseIdentityId, request.phraseIdentityId);
    if (leftPhraseMatch != rightPhraseMatch)
    {
        return leftPhraseMatch && !rightPhraseMatch;
    }
    const bool leftProfileMatch = profileMatches(left, request);
    const bool rightProfileMatch = profileMatches(right, request);
    if (leftProfileMatch != rightProfileMatch)
    {
        return leftProfileMatch && !rightProfileMatch;
    }
    if (left.updatedAtMs != right.updatedAtMs)
    {
        return left.updatedAtMs > right.updatedAtMs;
    }
    if (left.createdAtMs != right.createdAtMs)
    {
        return left.createdAtMs > right.createdAtMs;
    }
    return left.memoryRecordId.compare(right.memoryRecordId, Qt::CaseInsensitive) < 0;
}

QString requestSourceHashFor(const GameMemoryRuntimePipelineRequest &request)
{
    return request.sourceHash.trimmed().isEmpty()
        ? request.currentSourceTextHash
        : request.sourceHash;
}

bool requestHasStrongRankingKey(const GameMemoryRuntimePipelineRequest &request)
{
    return !request.phraseIdentityId.trimmed().isEmpty()
        || !requestSourceHashFor(request).trimmed().isEmpty();
}

bool recordMatchesStrongRankingKey(const GameMemoryRecord &record,
                                   const GameMemoryRuntimePipelineRequest &request)
{
    return sameNormalized(record.phraseIdentityId, request.phraseIdentityId)
        || sameNormalized(record.sourceHash, requestSourceHashFor(request));
}

QVector<GameMemoryRecord> indexedRecordsForRequest(
    const GameMemoryRuntimePipelineProvider::RuntimeIndex &index,
    const GameMemoryRuntimePipelineRequest &request,
    GameMemoryRuntimePipelineProvider::IndexStats *stats)
{
    QElapsedTimer timer;
    timer.start();

    const QVector<GameMemoryRecord> *bucket = nullptr;
    if (request.sourceLanguage.trimmed().isEmpty())
    {
        const auto it = index.byGameTarget.constFind(scopeKey(request.gameId, request.targetLanguage));
        if (it != index.byGameTarget.cend())
        {
            bucket = &it.value();
        }
    }
    else
    {
        const auto it =
            index.byGameTargetSource.constFind(sourceScopeKey(request.gameId,
                                                              request.targetLanguage,
                                                              request.sourceLanguage));
        if (it != index.byGameTargetSource.cend())
        {
            bucket = &it.value();
        }
    }
    if (stats != nullptr)
    {
        stats->bucketCandidateCount = bucket == nullptr ? 0 : bucket->size();
    }
    if (bucket == nullptr || bucket->isEmpty())
    {
        if (stats != nullptr)
        {
            stats->scopedRecordCount = 0;
            stats->indexLookupMs = static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
        }
        return {};
    }

    const bool hasStrongRankingKey = requestHasStrongRankingKey(request);
    QVector<GameMemoryRecord> strongMatches;
    QVector<GameMemoryRecord> filtered;
    strongMatches.reserve(qMin(bucket->size(), positiveOrDefault(request.maxRecords, 3) * 2));
    filtered.reserve(bucket->size());
    for (const GameMemoryRecord &record : std::as_const(*bucket))
    {
        if (recordCanReachRuntimeRetrieval(record, request))
        {
            if (hasStrongRankingKey && recordMatchesStrongRankingKey(record, request))
            {
                strongMatches.append(record);
            }
            else
            {
                filtered.append(record);
            }
        }
    }

    const bool strongMatchesAvailable = !strongMatches.isEmpty();
    QVector<GameMemoryRecord> selected;
    QVector<GameMemoryRecord> &primary = strongMatchesAvailable ? strongMatches : filtered;
    std::stable_sort(primary.begin(),
                     primary.end(),
                     [&](const GameMemoryRecord &left, const GameMemoryRecord &right) {
                         return candidateLess(left, right, request);
                     });

    const int limit = preselectionLimitFor(request, strongMatchesAvailable);
    if (primary.size() > limit)
    {
        primary.resize(limit);
    }
    selected = primary;
    if (strongMatchesAvailable && selected.size() < limit && !filtered.isEmpty())
    {
        std::stable_sort(filtered.begin(),
                         filtered.end(),
                         [&](const GameMemoryRecord &left, const GameMemoryRecord &right) {
                             return candidateLess(left, right, request);
                         });
        const int needed = limit - selected.size();
        for (int filteredIndex = 0; filteredIndex < filtered.size() && filteredIndex < needed; ++filteredIndex)
        {
            selected.append(filtered.at(filteredIndex));
        }
    }

    if (stats != nullptr)
    {
        stats->scopedRecordCount = selected.size();
        stats->indexLookupMs = static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
    }
    return selected;
}

GameMemoryModel scopedModelForRequest(const QVector<GameMemoryRecord> &records)
{
    GameMemoryModel scopedModel;
    for (const GameMemoryRecord &record : records)
    {
        scopedModel.importRecordFromStore(record);
    }
    return scopedModel;
}
}

GameMemoryRuntimePipelineProvider::GameMemoryRuntimePipelineProvider(QString storePath)
    : m_storePath(storePath.trimmed())
{
}

QString GameMemoryRuntimePipelineProvider::storePath() const
{
    return m_storePath;
}

void GameMemoryRuntimePipelineProvider::setStorePath(const QString &storePath)
{
    const QString normalized = storePath.trimmed();
    if (m_storePath == normalized)
    {
        return;
    }
    m_storePath = normalized;
    invalidateCache();
}

void GameMemoryRuntimePipelineProvider::invalidateCache()
{
    QMutexLocker locker(&m_cacheMutex);
    m_cacheValid = false;
    m_cachedFingerprint = {};
    m_cachedModel = {};
    m_cachedIndex = {};
    m_lastIndexStats = {};
}

GameMemoryRuntimePipelineResult GameMemoryRuntimePipelineProvider::buildPayload(
    const GameMemoryRuntimePipelineRequest &request) const
{
    GameMemoryRuntimePipelineResult result;
    result.enabled = request.enabled;

    if (requestStopsBeforeMemory(request))
    {
        return GameMemoryRuntimePipeline().buildPayload(nullptr, request);
    }

    const GameMemoryStore store(m_storePath);
    const StoreFingerprint fingerprint = fingerprintFor(store);

    IndexStats stats;
    QVector<GameMemoryRecord> scopedRecords;
    {
        QMutexLocker locker(&m_cacheMutex);
        stats.cacheHit = m_cacheValid && sameFingerprint(m_cachedFingerprint, fingerprint);
        if (!m_cacheValid || !sameFingerprint(m_cachedFingerprint, fingerprint))
        {
            GameMemoryModel loadedModel;
            const GameMemoryStoreResult loadResult = loadedModel.loadFromStore(store, request.gameMemoryEnabled);
            if (!loadResult.success)
            {
                m_cacheValid = false;
                m_cachedFingerprint = {};
                m_cachedModel = {};
                m_cachedIndex = {};
                m_lastIndexStats = {};
                result.reason = QStringLiteral("memory_store_load_failed:%1").arg(loadResult.reason);
                return result;
            }

            m_cachedModel = loadedModel;
            m_cachedIndex = buildRuntimeIndex(m_cachedModel.records());
            m_cachedFingerprint = fingerprint;
            m_cacheValid = true;
        }
        stats.indexAvailable = m_cacheValid;
        stats.cachedRecordCount = m_cachedModel.size();
        stats.indexedRecordCount = m_cachedIndex.indexedRecordCount;
        stats.indexBuildMs = m_cachedIndex.buildMs;
        scopedRecords = indexedRecordsForRequest(m_cachedIndex, request, &stats);
    }

    GameMemoryModel scopedModel = scopedModelForRequest(scopedRecords);
    GameMemoryRuntimePipelineResult pipelineResult =
        GameMemoryRuntimePipeline().buildPayload(&scopedModel, request);

    {
        QMutexLocker locker(&m_cacheMutex);
        m_lastIndexStats = stats;
    }
    return pipelineResult;
}

GameMemoryRuntimePipelineProvider::IndexStats
GameMemoryRuntimePipelineProvider::lastIndexStats() const
{
    QMutexLocker locker(&m_cacheMutex);
    return m_lastIndexStats;
}
