#include "feed/game_memory_retrieval_policy_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QHash>
#include <QJsonObject>
#include <QSet>

#include <algorithm>

namespace
{
constexpr int kDefaultMaxRecords = 3;
constexpr int kDefaultMaxCharsPerRecord = 180;
constexpr int kDefaultMaxTotalChars = 600;
constexpr int kDefaultMaxSourcePhraseChars = 80;
constexpr int kDefaultMaxCorrectedTextChars = 100;

struct EffectiveBudget
{
    int maxRecords = kDefaultMaxRecords;
    int maxCharsPerRecord = kDefaultMaxCharsPerRecord;
    int maxTotalChars = kDefaultMaxTotalChars;
    int maxSourcePhraseChars = kDefaultMaxSourcePhraseChars;
    int maxCorrectedTextChars = kDefaultMaxCorrectedTextChars;
};

struct Candidate
{
    GameMemoryRecord record;
    GameMemoryRuntimeEligibility eligibility;
    int score = 0;
    QStringList rankReasons;
    bool exactPhraseMatch = false;
    bool profileMatch = false;
};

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

bool profileMatches(const GameMemoryRecord &record, const GameMemoryRetrievalRequest &request)
{
    return sameNormalized(record.profileId, request.profileId)
        || sameNormalized(record.profileKey, request.profileKey);
}

int positiveOrDefault(const int value, const int defaultValue)
{
    return value > 0 ? value : defaultValue;
}

EffectiveBudget effectiveBudgetFor(const GameMemoryRetrievalRequest &request)
{
    EffectiveBudget budget;
    budget.maxRecords = positiveOrDefault(request.maxRecords, kDefaultMaxRecords);
    budget.maxCharsPerRecord =
        positiveOrDefault(request.maxCharsPerRecord, kDefaultMaxCharsPerRecord);
    budget.maxTotalChars = positiveOrDefault(request.maxTotalChars, kDefaultMaxTotalChars);
    budget.maxSourcePhraseChars =
        positiveOrDefault(request.maxSourcePhraseChars, kDefaultMaxSourcePhraseChars);
    budget.maxCorrectedTextChars =
        positiveOrDefault(request.maxCorrectedTextChars, kDefaultMaxCorrectedTextChars);
    return budget;
}

QString boundedProbeText(const QString &text, const int limit)
{
    const QString normalizedText = text.trimmed();
    if (normalizedText.size() <= limit)
    {
        return normalizedText;
    }
    return normalizedText.left(qMax(0, limit));
}

QString recordKey(const GameMemoryRecord &record)
{
    if (!record.memoryRecordId.trimmed().isEmpty())
    {
        return normalized(record.memoryRecordId);
    }
    if (!record.candidateId.trimmed().isEmpty())
    {
        return QStringLiteral("candidate:%1").arg(normalized(record.candidateId));
    }
    return QString();
}

QString eligibilityKey(const GameMemoryRuntimeEligibility &eligibility)
{
    if (!eligibility.memoryRecordId.trimmed().isEmpty())
    {
        return normalized(eligibility.memoryRecordId);
    }
    if (!eligibility.candidateId.trimmed().isEmpty())
    {
        return QStringLiteral("candidate:%1").arg(normalized(eligibility.candidateId));
    }
    return QString();
}

QHash<QString, GameMemoryRuntimeEligibility> eligibilityByRecordKey(
    const QVector<GameMemoryRuntimeEligibility> &eligibility)
{
    QHash<QString, GameMemoryRuntimeEligibility> byKey;
    for (const GameMemoryRuntimeEligibility &entry : eligibility)
    {
        const QString key = eligibilityKey(entry);
        if (!key.isEmpty())
        {
            byKey.insert(key, entry);
        }
    }
    return byKey;
}

void logRetrievalEvent(const QString &eventName,
                       const GameMemoryRetrievalResult &result,
                       const GameMemoryRetrievalRequest &request,
                       const GameMemoryRetrievalBlockedEntry *blockedEntry = nullptr)
{
    if (!request.diagnosticsEnabled)
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), result.enabled);
    fields.insert(QStringLiteral("published"), result.published);
    fields.insert(QStringLiteral("reason"), blockedEntry == nullptr ? result.reason : blockedEntry->reason);
    fields.insert(QStringLiteral("consideredCount"), result.consideredCount);
    fields.insert(QStringLiteral("eligibleInputCount"), result.eligibleInputCount);
    fields.insert(QStringLiteral("selectedCount"), result.selectedCount);
    fields.insert(QStringLiteral("blockedCount"), result.blockedCount);
    fields.insert(QStringLiteral("duplicateBlockedCount"), result.duplicateBlockedCount);
    fields.insert(QStringLiteral("staleBlockedCount"), result.staleBlockedCount);
    fields.insert(QStringLiteral("conflictBlockedCount"), result.conflictBlockedCount);
    fields.insert(QStringLiteral("budgetBlockedCount"), result.budgetBlockedCount);
    fields.insert(QStringLiteral("gameId"), request.gameId);
    fields.insert(QStringLiteral("profileId"), request.profileId);
    fields.insert(QStringLiteral("sourceLanguage"), request.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), request.targetLanguage);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (blockedEntry != nullptr)
    {
        fields.insert(QStringLiteral("memoryRecordId"), blockedEntry->memoryRecordId);
        fields.insert(QStringLiteral("phraseIdentityId"), blockedEntry->phraseIdentityId);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 published=%3 reason=%4 consideredCount=%5 eligibleInputCount=%6 selectedCount=%7 blockedCount=%8 duplicateBlockedCount=%9 staleBlockedCount=%10 conflictBlockedCount=%11 budgetBlockedCount=%12 gameId=%13 profileId=%14 sourceLanguage=%15 targetLanguage=%16 fullTextLogged=false")
        .arg(eventName,
             result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
             result.published ? QStringLiteral("true") : QStringLiteral("false"),
             (blockedEntry == nullptr ? result.reason : blockedEntry->reason).isEmpty()
                 ? QStringLiteral("-")
                 : (blockedEntry == nullptr ? result.reason : blockedEntry->reason),
             QString::number(result.consideredCount),
             QString::number(result.eligibleInputCount),
             QString::number(result.selectedCount),
             QString::number(result.blockedCount),
             QString::number(result.duplicateBlockedCount),
             QString::number(result.staleBlockedCount),
             QString::number(result.conflictBlockedCount),
             QString::number(result.budgetBlockedCount),
             request.gameId.isEmpty() ? QStringLiteral("-") : request.gameId,
             request.profileId.isEmpty() ? QStringLiteral("-") : request.profileId,
             request.sourceLanguage.isEmpty() ? QStringLiteral("-") : request.sourceLanguage,
             request.targetLanguage.isEmpty() ? QStringLiteral("-") : request.targetLanguage);
    if (blockedEntry != nullptr)
    {
        message += QStringLiteral(" memoryRecordId=%1 phraseIdentityId=%2")
            .arg(blockedEntry->memoryRecordId.isEmpty() ? QStringLiteral("-") : blockedEntry->memoryRecordId,
                 blockedEntry->phraseIdentityId.isEmpty() ? QStringLiteral("-") : blockedEntry->phraseIdentityId);
    }
    logInfo(QStringLiteral("GameMemoryRetrieval"), message);
}

void addBlocked(GameMemoryRetrievalResult *result,
                const GameMemoryRecord &record,
                const QString &reason,
                const GameMemoryRetrievalRequest &request)
{
    if (result == nullptr)
    {
        return;
    }
    GameMemoryRetrievalBlockedEntry blocked;
    blocked.memoryRecordId = record.memoryRecordId;
    blocked.phraseIdentityId = record.phraseIdentityId;
    blocked.reason = reason;
    result->blocked.append(blocked);
    result->blockedCount = result->blocked.size();
    if (reason.startsWith(QStringLiteral("duplicate_")))
    {
        ++result->duplicateBlockedCount;
    }
    if (reason.startsWith(QStringLiteral("stale/")))
    {
        ++result->staleBlockedCount;
    }
    if (reason == QStringLiteral("conflict_blocks_memory"))
    {
        ++result->conflictBlockedCount;
    }
    if (reason.contains(QStringLiteral("budget")) || reason.endsWith(QStringLiteral("_too_long")))
    {
        ++result->budgetBlockedCount;
    }
    logRetrievalEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RETRIEVAL_BLOCKED"),
                      *result,
                      request,
                      &result->blocked.last());
}

QString staleReasonFor(const GameMemoryRecord &record)
{
    const QString state = normalized(record.memoryState);
    const QString privacy = normalized(record.privacyState);
    if (state == QStringLiteral("tombstoned") || record.tombstonedAtMs > 0)
    {
        return QStringLiteral("stale/tombstoned");
    }
    if (state == QStringLiteral("invalidated") || record.invalidatedAtMs > 0)
    {
        return QStringLiteral("stale/invalidated");
    }
    if (state == QStringLiteral("revoked") || record.revokedAtMs > 0)
    {
        return QStringLiteral("stale/revoked");
    }
    if (state != QStringLiteral("active"))
    {
        return QStringLiteral("stale/state_not_active");
    }
    if (privacy != QStringLiteral("active"))
    {
        return QStringLiteral("stale/privacy_not_active");
    }
    return {};
}

QString budgetBlockReasonFor(const GameMemoryRecord &record, const EffectiveBudget &budget)
{
    const int sourceLength = record.sourceText.size();
    const int correctedLength = record.correctedTranslatedText.size();
    if (sourceLength > budget.maxSourcePhraseChars)
    {
        return QStringLiteral("source_text_too_long");
    }
    if (correctedLength > budget.maxCorrectedTextChars)
    {
        return QStringLiteral("corrected_text_too_long");
    }
    if ((sourceLength + correctedLength) > budget.maxCharsPerRecord)
    {
        return QStringLiteral("record_text_budget_exceeded");
    }
    return {};
}

bool compareCandidates(const Candidate &left, const Candidate &right)
{
    if (left.score != right.score)
    {
        return left.score > right.score;
    }
    if (left.exactPhraseMatch != right.exactPhraseMatch)
    {
        return left.exactPhraseMatch && !right.exactPhraseMatch;
    }
    if (left.profileMatch != right.profileMatch)
    {
        return left.profileMatch && !right.profileMatch;
    }
    if (left.record.updatedAtMs != right.record.updatedAtMs)
    {
        return left.record.updatedAtMs > right.record.updatedAtMs;
    }
    if (left.record.createdAtMs != right.record.createdAtMs)
    {
        return left.record.createdAtMs > right.record.createdAtMs;
    }
    return left.record.memoryRecordId.compare(right.record.memoryRecordId, Qt::CaseInsensitive) < 0;
}

Candidate makeCandidate(const GameMemoryRecord &record,
                        const GameMemoryRuntimeEligibility &eligibility,
                        const GameMemoryRetrievalRequest &request)
{
    Candidate candidate;
    candidate.record = record;
    candidate.eligibility = eligibility;
    candidate.exactPhraseMatch = sameNormalized(record.phraseIdentityId, request.phraseIdentityId);
    candidate.profileMatch = profileMatches(record, request);
    if (candidate.exactPhraseMatch)
    {
        candidate.score += 100;
        candidate.rankReasons.append(QStringLiteral("exact_phrase_identity_match"));
    }
    if (sameNormalized(record.sourceHash, request.sourceHash))
    {
        candidate.score += 40;
        candidate.rankReasons.append(QStringLiteral("source_hash_match"));
    }
    if (candidate.profileMatch)
    {
        candidate.score += 30;
        candidate.rankReasons.append(QStringLiteral("profile_match"));
    }
    if (sameNormalized(record.gameId, request.gameId))
    {
        candidate.score += 20;
        candidate.rankReasons.append(QStringLiteral("game_match"));
    }
    if (sameNormalized(record.targetLanguage, request.targetLanguage))
    {
        candidate.score += 10;
        candidate.rankReasons.append(QStringLiteral("target_language_match"));
    }
    if (sameNormalized(record.sourceLanguage, request.sourceLanguage))
    {
        candidate.score += 5;
        candidate.rankReasons.append(QStringLiteral("source_language_match"));
    }
    if (candidate.rankReasons.isEmpty())
    {
        candidate.rankReasons.append(QStringLiteral("eligible_generic_match"));
    }
    return candidate;
}

GameMemoryRetrievalSelectedEntry selectedEntryFor(const Candidate &candidate,
                                                  const int rank,
                                                  const GameMemoryRetrievalRequest &request,
                                                  const EffectiveBudget &budget)
{
    const GameMemoryRecord &record = candidate.record;
    GameMemoryRetrievalSelectedEntry entry;
    entry.memoryRecordId = record.memoryRecordId;
    entry.candidateId = record.candidateId;
    entry.approvalId = record.approvalId;
    entry.correctionId = record.correctionId;
    entry.phraseIdentityId = record.phraseIdentityId;
    entry.phraseScopeKeyHash = record.phraseScopeKeyHash;
    entry.gameId = record.gameId;
    entry.profileId = record.profileId;
    entry.profileKey = record.profileKey;
    entry.sourceLanguage = record.sourceLanguage;
    entry.targetLanguage = record.targetLanguage;
    entry.sourceHash = record.sourceHash;
    entry.correctedTranslationHash = record.correctedTranslationHash;
    entry.originalTranslationHash = record.originalTranslationHash;
    entry.memoryType = record.memoryType;
    entry.memoryState = record.memoryState;
    entry.privacyState = record.privacyState;
    entry.rank = rank;
    entry.score = candidate.score;
    entry.rankReasons = candidate.rankReasons;
    entry.sourceTextLength = record.sourceText.size();
    entry.correctedTextLength = record.correctedTranslatedText.size();
    if (request.allowProbeText)
    {
        entry.probeSourceText = boundedProbeText(record.sourceText, budget.maxSourcePhraseChars);
        entry.probeCorrectedTranslatedText =
            boundedProbeText(record.correctedTranslatedText, budget.maxCorrectedTextChars);
        entry.probeTextIncluded = true;
    }
    entry.promptReady = false;
    return entry;
}
}

GameMemoryRetrievalResult GameMemoryRetrievalPolicyModel::retrieve(
    const QVector<GameMemoryRecord> &records,
    const QVector<GameMemoryRuntimeEligibility> &eligibility,
    const GameMemoryRetrievalRequest &request) const
{
    GameMemoryRetrievalResult result;
    result.enabled = request.enabled;
    result.diagnosticsEnabled = request.diagnosticsEnabled;
    result.consideredCount = records.size();
    for (const GameMemoryRuntimeEligibility &entry : eligibility)
    {
        if (entry.eligible)
        {
            ++result.eligibleInputCount;
        }
    }

    if (!request.enabled)
    {
        result.reason = QStringLiteral("runtime_memory_disabled");
        logRetrievalEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RETRIEVAL_SKIPPED"),
                          result,
                          request);
        logRetrievalEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RETRIEVAL_SUMMARY"),
                          result,
                          request);
        return result;
    }

    const EffectiveBudget budget = effectiveBudgetFor(request);
    const QHash<QString, GameMemoryRuntimeEligibility> eligibilityByKey =
        eligibilityByRecordKey(eligibility);
    QVector<Candidate> candidates;
    candidates.reserve(records.size());

    for (const GameMemoryRecord &record : records)
    {
        const QString key = recordKey(record);
        if (key.isEmpty() || !eligibilityByKey.contains(key))
        {
            addBlocked(&result, record, QStringLiteral("missing_eligibility"), request);
            continue;
        }

        const GameMemoryRuntimeEligibility eligibilityEntry = eligibilityByKey.value(key);
        if (eligibilityEntry.reason == QStringLiteral("conflict_blocks_memory"))
        {
            addBlocked(&result, record, QStringLiteral("conflict_blocks_memory"), request);
            continue;
        }
        const QString staleReason = staleReasonFor(record);
        if (!staleReason.isEmpty())
        {
            addBlocked(&result, record, staleReason, request);
            continue;
        }
        if (!eligibilityEntry.eligible)
        {
            addBlocked(&result,
                       record,
                       eligibilityEntry.reason.trimmed().isEmpty()
                           ? QStringLiteral("not_eligible")
                           : eligibilityEntry.reason.trimmed(),
                       request);
            continue;
        }
        if (eligibilityEntry.runtimeConsumable)
        {
            addBlocked(&result, record, QStringLiteral("runtime_consumable_unexpected"), request);
            continue;
        }
        if (normalized(record.memoryType) != QStringLiteral("correction_phrase_translation"))
        {
            addBlocked(&result, record, QStringLiteral("unsupported_memory_type"), request);
            continue;
        }
        if (!sameNormalized(record.gameId, request.gameId))
        {
            addBlocked(&result, record, QStringLiteral("game_scope_mismatch"), request);
            continue;
        }
        if (!sameNormalized(record.targetLanguage, request.targetLanguage))
        {
            addBlocked(&result, record, QStringLiteral("target_language_mismatch"), request);
            continue;
        }
        if (!sameOptionalSourceLanguage(record.sourceLanguage, request.sourceLanguage))
        {
            addBlocked(&result, record, QStringLiteral("source_language_mismatch"), request);
            continue;
        }
        if (request.profileRequired && !profileMatches(record, request))
        {
            addBlocked(&result, record, QStringLiteral("profile_scope_mismatch"), request);
            continue;
        }
        if (record.sourceText.trimmed().isEmpty()
            || record.correctedTranslatedText.trimmed().isEmpty())
        {
            addBlocked(&result, record, QStringLiteral("full_text_cleared"), request);
            continue;
        }
        const QString budgetBlockReason = budgetBlockReasonFor(record, budget);
        if (!budgetBlockReason.isEmpty())
        {
            addBlocked(&result, record, budgetBlockReason, request);
            continue;
        }

        candidates.append(makeCandidate(record, eligibilityEntry, request));
    }

    std::sort(candidates.begin(), candidates.end(), compareCandidates);

    QSet<QString> selectedPhraseIds;
    int totalChars = 0;
    for (const Candidate &candidate : std::as_const(candidates))
    {
        if (result.selected.size() >= budget.maxRecords)
        {
            addBlocked(&result, candidate.record, QStringLiteral("max_records_budget_exceeded"), request);
            continue;
        }

        const QString phraseKey = normalized(candidate.record.phraseIdentityId);
        if (!phraseKey.isEmpty() && selectedPhraseIds.contains(phraseKey))
        {
            addBlocked(&result, candidate.record, QStringLiteral("duplicate_phrase_identity"), request);
            continue;
        }

        const int entryChars =
            candidate.record.sourceText.size() + candidate.record.correctedTranslatedText.size();
        if ((totalChars + entryChars) > budget.maxTotalChars)
        {
            addBlocked(&result, candidate.record, QStringLiteral("total_text_budget_exceeded"), request);
            continue;
        }

        selectedPhraseIds.insert(phraseKey);
        totalChars += entryChars;
        result.selected.append(selectedEntryFor(candidate,
                                                result.selected.size() + 1,
                                                request,
                                                budget));
    }

    result.selectedCount = result.selected.size();
    result.blockedCount = result.blocked.size();
    result.published = true;
    if (result.selectedCount > 0)
    {
        result.reason = QStringLiteral("retrieval_policy_published");
    }
    else if (result.budgetBlockedCount > 0)
    {
        result.reason = QStringLiteral("no_records_within_budget");
    }
    else
    {
        result.reason = QStringLiteral("no_matching_memory");
    }

    logRetrievalEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RETRIEVAL_PUBLISHED"),
                      result,
                      request);
    logRetrievalEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RETRIEVAL_SUMMARY"),
                      result,
                      request);
    return result;
}
