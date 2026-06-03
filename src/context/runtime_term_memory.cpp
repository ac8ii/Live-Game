 #include "context/runtime_term_memory.h"

#include <QRegularExpression>
#include <QStringList>

namespace
{

QStringList uniqueSortedTerms(QStringList terms)
{
    for (QString &term : terms)
    {
        term = term.trimmed();
    }

    terms.removeAll(QString());
    terms.removeDuplicates();
    terms.sort(Qt::CaseInsensitive);
    return terms;
}

}

void RuntimeTermMemory::clear()
{
    m_buckets.clear();
}

void RuntimeTermMemory::observeProtectedTerms(const QString &gameId,
                                              const QStringList &terms,
                                              const double confidence,
                                              const bool aiInferred,
                                              const int sightings)
{
    storeTerms(gameId, terms, RuntimeTermCategory::ProtectedTerm, confidence, aiInferred, sightings);
}

void RuntimeTermMemory::observePreserveTerms(const QString &gameId,
                                             const QStringList &terms,
                                             const double confidence,
                                             const bool aiInferred,
                                             const int sightings)
{
    storeTerms(gameId, terms, RuntimeTermCategory::PreserveTerm, confidence, aiInferred, sightings);
}

void RuntimeTermMemory::observeAllowedLatinTerms(const QString &gameId,
                                                 const QStringList &terms,
                                                 const double confidence,
                                                 const bool aiInferred,
                                                 const int sightings)
{
    storeTerms(gameId, terms, RuntimeTermCategory::AllowedLatinTerm, confidence, aiInferred, sightings);
}

void RuntimeTermMemory::noteUnknownTermOccurrence(const QString &gameId, const QString &term)
{
    const QString normalizedGameId = gameId.trimmed();
    const QString key = normalizedKey(term);
    if (normalizedGameId.isEmpty() || key.isEmpty())
    {
        return;
    }

    GameBucket &bucket = m_buckets[normalizedGameId];
    bucket.unknownCounts.insert(key, bucket.unknownCounts.value(key) + 1);

    while (bucket.unknownCounts.size() > MaxUnknownTermsPerGame)
    {
        bucket.unknownCounts.erase(bucket.unknownCounts.begin());
    }
}

int RuntimeTermMemory::unknownTermSightings(const QString &gameId, const QString &term) const
{
    const QString normalizedGameId = gameId.trimmed();
    const QString key = normalizedKey(term);
    if (normalizedGameId.isEmpty() || key.isEmpty())
    {
        return 0;
    }

    const auto bucket = m_buckets.constFind(normalizedGameId);
    if (bucket == m_buckets.cend())
    {
        return 0;
    }

    return bucket->unknownCounts.value(key);
}

RuntimeTermSnapshot RuntimeTermMemory::snapshotForGame(const QString &gameId) const
{
    RuntimeTermSnapshot snapshot;
    const QString normalizedGameId = gameId.trimmed();
    if (normalizedGameId.isEmpty())
    {
        return snapshot;
    }

    const auto bucketIt = m_buckets.constFind(normalizedGameId);
    if (bucketIt == m_buckets.cend())
    {
        return snapshot;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const RuntimeTermRecord &record : bucketIt->records)
    {
        if (record.lastSeen.msecsTo(now) > RecordTtlMs || !isTrusted(record))
        {
            continue;
        }

        switch (record.category)
        {
        case RuntimeTermCategory::ProtectedTerm:
            snapshot.protectedTerms.append(record.term);
            break;
        case RuntimeTermCategory::PreserveTerm:
            snapshot.preserveTerms.append(record.term);
            break;
        case RuntimeTermCategory::AllowedLatinTerm:
            snapshot.allowedLatinTerms.append(record.term);
            break;
        }
    }

    snapshot.protectedTerms = uniqueSortedTerms(snapshot.protectedTerms);
    snapshot.preserveTerms = uniqueSortedTerms(snapshot.preserveTerms);
    snapshot.allowedLatinTerms = uniqueSortedTerms(snapshot.allowedLatinTerms);
    snapshot.totalRecords = bucketIt->records.size();
    return snapshot;
}

void RuntimeTermMemory::storeTerms(const QString &gameId,
                                   const QStringList &terms,
                                   const RuntimeTermCategory category,
                                   const double confidence,
                                   const bool aiInferred,
                                   const int sightings)
{
    const QString normalizedGameId = gameId.trimmed();
    if (normalizedGameId.isEmpty())
    {
        return;
    }

    GameBucket &bucket = m_buckets[normalizedGameId];
    const QDateTime now = QDateTime::currentDateTimeUtc();

    for (const QString &term : uniqueSortedTerms(terms))
    {
        const QString key = normalizedKey(term);
        if (key.isEmpty())
        {
            continue;
        }

        RuntimeTermRecord &record = bucket.records[key];
        if (record.term.isEmpty())
        {
            record.term = term.trimmed();
            record.category = category;
            record.firstSeen = now;
            record.aiInferred = aiInferred;
        }

        record.category = category;
        record.confidence = qMax(record.confidence, confidence);
        record.aiInferred = record.sightings == 0 ? aiInferred : (record.aiInferred && aiInferred);
        record.sightings = qMax(record.sightings + qMax(1, sightings), qMax(1, sightings));
        record.lastSeen = now;
    }

    pruneBucket(&bucket);
}

void RuntimeTermMemory::pruneBucket(GameBucket *bucket)
{
    if (bucket == nullptr)
    {
        return;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = bucket->records.begin(); it != bucket->records.end();)
    {
        if (it->lastSeen.msecsTo(now) > RecordTtlMs)
        {
            it = bucket->records.erase(it);
        }
        else
        {
            ++it;
        }
    }

    while (bucket->records.size() > MaxRecordsPerGame)
    {
        auto lowest = bucket->records.begin();
        for (auto it = bucket->records.begin(); it != bucket->records.end(); ++it)
        {
            if (it->lastSeen < lowest->lastSeen
                || (it->lastSeen == lowest->lastSeen && it->confidence < lowest->confidence))
            {
                lowest = it;
            }
        }

        bucket->records.erase(lowest);
    }
}

QString RuntimeTermMemory::normalizedKey(const QString &term)
{
    QString key = term.toCaseFolded();
    key.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return key.simplified();
}

bool RuntimeTermMemory::isTrusted(const RuntimeTermRecord &record)
{
    if (record.term.trimmed().isEmpty())
    {
        return false;
    }

    if (!record.aiInferred)
    {
        return record.confidence >= 0.60;
    }

    return record.confidence >= 0.82 && record.sightings >= 2;
}
