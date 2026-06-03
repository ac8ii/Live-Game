#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>

enum class RuntimeTermCategory
{
    ProtectedTerm,
    PreserveTerm,
    AllowedLatinTerm
};

struct RuntimeTermRecord
{
    QString term;
    RuntimeTermCategory category = RuntimeTermCategory::ProtectedTerm;
    double confidence = 0.0;
    bool aiInferred = false;
    int sightings = 0;
    QDateTime firstSeen;
    QDateTime lastSeen;
};

struct RuntimeTermSnapshot
{
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
    int totalRecords = 0;
};

class RuntimeTermMemory final
{
public:
    void clear();
    void observeProtectedTerms(const QString &gameId,
                               const QStringList &terms,
                               double confidence = 1.0,
                               bool aiInferred = false,
                               int sightings = 1);
    void observePreserveTerms(const QString &gameId,
                              const QStringList &terms,
                              double confidence = 1.0,
                              bool aiInferred = false,
                              int sightings = 1);
    void observeAllowedLatinTerms(const QString &gameId,
                                  const QStringList &terms,
                                  double confidence = 1.0,
                                  bool aiInferred = false,
                                  int sightings = 1);
    void noteUnknownTermOccurrence(const QString &gameId, const QString &term);
    int unknownTermSightings(const QString &gameId, const QString &term) const;
    RuntimeTermSnapshot snapshotForGame(const QString &gameId) const;

private:
    struct GameBucket
    {
        QHash<QString, RuntimeTermRecord> records;
        QHash<QString, int> unknownCounts;
    };

    void storeTerms(const QString &gameId,
                    const QStringList &terms,
                    RuntimeTermCategory category,
                    double confidence,
                    bool aiInferred,
                    int sightings);
    void pruneBucket(GameBucket *bucket);
    static QString normalizedKey(const QString &term);
    static bool isTrusted(const RuntimeTermRecord &record);

    QHash<QString, GameBucket> m_buckets;
    static constexpr int MaxRecordsPerGame = 96;
    static constexpr int MaxUnknownTermsPerGame = 96;
    static constexpr qint64 RecordTtlMs = 6LL * 60LL * 60LL * 1000LL;
};
