#include "feed/translation_feed_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonObject>
#include <QtGlobal>

namespace
{
QString trimmedLower(const QString &value)
{
    return value.trimmed().toLower();
}

bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString eventNameForKind(const TranslationFeedModel::ChangeKind kind)
{
    switch (kind)
    {
    case TranslationFeedModel::ChangeKind::Appended:
        return QStringLiteral("LIVEGAME_PHASE2_FEED_ENTRY_APPENDED");
    case TranslationFeedModel::ChangeKind::Updated:
        return QStringLiteral("LIVEGAME_PHASE2_FEED_ENTRY_UPDATED");
    case TranslationFeedModel::ChangeKind::Rejected:
        return QStringLiteral("LIVEGAME_PHASE2_FEED_ENTRY_REJECTED");
    case TranslationFeedModel::ChangeKind::Evicted:
        return QStringLiteral("LIVEGAME_PHASE2_FEED_CAPACITY_EVICTED");
    }
    return QStringLiteral("LIVEGAME_PHASE2_FEED_ENTRY_REJECTED");
}
}

TranslationFeedModel::TranslationFeedModel(QObject *parent)
    : QObject(parent)
{
}

TranslationFeedModel::AppendResult TranslationFeedModel::appendOrUpdate(TranslationFeedEntry entry,
                                                                         const bool flagEnabled)
{
    AppendResult result;
    normalizeEntry(&entry);

    if (!flagEnabled)
    {
        result.rejected = true;
        result.reason = QStringLiteral("feature_flag_disabled");
        emitDiagnostic(ChangeKind::Rejected, entry, result, flagEnabled, result.reason);
        return result;
    }

    if (entry.translatedText.trimmed().isEmpty())
    {
        result.rejected = true;
        result.reason = QStringLiteral("empty_translated_text");
        emitDiagnostic(ChangeKind::Rejected, entry, result, flagEnabled, result.reason);
        return result;
    }

    const int updateIndex = findUpdateIndex(entry);
    if (updateIndex >= 0)
    {
        TranslationFeedEntry updated = entry;
        preserveUserState(&updated, m_entries.at(updateIndex));
        if (updated.feedEntryId.trimmed().isEmpty())
        {
            updated.feedEntryId = m_entries.at(updateIndex).feedEntryId;
        }
        m_entries[updateIndex] = updated;
        result.accepted = true;
        result.updated = true;
        result.index = updateIndex;
        result.feedEntryId = updated.feedEntryId;
        result.reason = QStringLiteral("updated_existing_identity");
        emitDiagnostic(ChangeKind::Updated, updated, result, flagEnabled, result.reason);
        return result;
    }

    if (!hasCapacityForAppend())
    {
        result.rejected = true;
        result.reason = QStringLiteral("capacity_all_pinned");
        emitDiagnostic(ChangeKind::Rejected, entry, result, flagEnabled, result.reason);
        return result;
    }

    entry.feedEntryId = makeFeedEntryId(entry);
    m_entries.append(entry);
    result.accepted = true;
    result.appended = true;
    result.index = m_entries.size() - 1;
    result.feedEntryId = entry.feedEntryId;
    result.reason = QStringLiteral("appended_new_identity");
    emitDiagnostic(ChangeKind::Appended, entry, result, flagEnabled, result.reason);

    while (m_entries.size() > m_maxEntries)
    {
        const int evictIndex = findOldestUnpinnedIndex();
        if (evictIndex < 0)
        {
            break;
        }
        const TranslationFeedEntry evicted = m_entries.takeAt(evictIndex);
        ++result.evictedCount;
        AppendResult evictResult;
        evictResult.accepted = true;
        evictResult.index = evictIndex;
        evictResult.feedEntryId = evicted.feedEntryId;
        evictResult.reason = QStringLiteral("capacity_oldest_unpinned");
        emitDiagnostic(ChangeKind::Evicted, evicted, evictResult, flagEnabled, evictResult.reason);
    }

    return result;
}

void TranslationFeedModel::clearSession()
{
    auto it = m_entries.begin();
    while (it != m_entries.end())
    {
        if (it->pinned)
        {
            ++it;
        }
        else
        {
            it = m_entries.erase(it);
        }
    }
    logInfo(QStringLiteral("TranslationFeed"),
            QStringLiteral("LIVEGAME_PHASE2_FEED_SUMMARY reason=clear_session currentFeedSize=%1 flagEnabled=true")
                .arg(QString::number(m_entries.size())));
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE2_FEED_SUMMARY"),
                                  {
                                      {QStringLiteral("reason"), QStringLiteral("clear_session")},
                                      {QStringLiteral("currentFeedSize"), m_entries.size()},
                                      {QStringLiteral("flagEnabled"), true}
                                  });
}

QVector<TranslationFeedEntry> TranslationFeedModel::entries() const
{
    return m_entries;
}

QVector<TranslationFeedEntry> TranslationFeedModel::recentEntries(const int limit) const
{
    if (limit <= 0 || m_entries.isEmpty())
    {
        return {};
    }

    const int start = qMax(0, m_entries.size() - limit);
    QVector<TranslationFeedEntry> recent;
    recent.reserve(m_entries.size() - start);
    for (int index = start; index < m_entries.size(); ++index)
    {
        recent.append(m_entries.at(index));
    }
    return recent;
}

int TranslationFeedModel::size() const
{
    return m_entries.size();
}

bool TranslationFeedModel::isEmpty() const
{
    return m_entries.isEmpty();
}

int TranslationFeedModel::maxEntries() const
{
    return m_maxEntries;
}

void TranslationFeedModel::setMaxEntries(const int maxEntries)
{
    m_maxEntries = qMax(1, maxEntries);
    while (m_entries.size() > m_maxEntries)
    {
        const int evictIndex = findOldestUnpinnedIndex();
        if (evictIndex < 0)
        {
            break;
        }
        const TranslationFeedEntry evicted = m_entries.takeAt(evictIndex);
        AppendResult result;
        result.accepted = true;
        result.index = evictIndex;
        result.feedEntryId = evicted.feedEntryId;
        result.reason = QStringLiteral("capacity_reduced_oldest_unpinned");
        emitDiagnostic(ChangeKind::Evicted, evicted, result, true, result.reason);
    }
}

QString TranslationFeedModel::normalizedTextHash(const QString &text)
{
    return sha256Hex(Utility::normalizeComparableText(Utility::normalizeDisplayText(text)));
}

int TranslationFeedModel::findUpdateIndex(const TranslationFeedEntry &entry) const
{
    for (int index = 0; index < m_entries.size(); ++index)
    {
        const TranslationFeedEntry &existing = m_entries.at(index);
        if (sameId(existing.subtitleUnitId, entry.subtitleUnitId)
            && sameId(existing.revisionId, entry.revisionId))
        {
            return index;
        }
        if (sameId(existing.progressiveUtteranceId, entry.progressiveUtteranceId))
        {
            return index;
        }
        if (sameId(existing.subtitleUnitId, entry.subtitleUnitId))
        {
            return index;
        }
        if (sameId(existing.logicalRequestId, entry.logicalRequestId)
            && !existing.normalizedTextHash.isEmpty()
            && existing.normalizedTextHash == entry.normalizedTextHash)
        {
            return index;
        }
    }
    return -1;
}

int TranslationFeedModel::findOldestUnpinnedIndex() const
{
    for (int index = 0; index < m_entries.size(); ++index)
    {
        if (!m_entries.at(index).pinned)
        {
            return index;
        }
    }
    return -1;
}

bool TranslationFeedModel::hasCapacityForAppend() const
{
    return m_entries.size() < m_maxEntries || findOldestUnpinnedIndex() >= 0;
}

void TranslationFeedModel::normalizeEntry(TranslationFeedEntry *entry) const
{
    if (entry == nullptr)
    {
        return;
    }
    entry->subtitleUnitId = entry->subtitleUnitId.trimmed();
    entry->revisionId = entry->revisionId.trimmed();
    entry->progressiveUtteranceId = entry->progressiveUtteranceId.trimmed();
    entry->logicalRequestId = entry->logicalRequestId.trimmed();
    entry->sourceText = Utility::normalizeDisplayText(entry->sourceText);
    entry->translatedText = Utility::normalizeDisplayText(entry->translatedText);
    entry->targetLanguage = entry->targetLanguage.trimmed();
    entry->sourceLanguage = entry->sourceLanguage.trimmed();
    entry->sourceKind = entry->sourceKind.trimmed();
    entry->requestKind = entry->requestKind.trimmed();
    entry->gameId = entry->gameId.trimmed();
    entry->speakerId = entry->speakerId.trimmed();
    entry->profileId = entry->profileId.trimmed();
    entry->profileKey = entry->profileKey.trimmed();
    entry->profileName = Utility::normalizeDisplayText(entry->profileName);
    if (entry->timestampMs <= 0)
    {
        entry->timestampMs = QDateTime::currentMSecsSinceEpoch();
    }
    entry->textHash = sha256Hex(entry->translatedText);
    entry->normalizedTextHash = normalizedTextHash(entry->translatedText);
}

void TranslationFeedModel::preserveUserState(TranslationFeedEntry *entry, const TranslationFeedEntry &existing) const
{
    if (entry == nullptr)
    {
        return;
    }
    entry->pinned = entry->pinned || existing.pinned;
    entry->correctionPending = entry->correctionPending || existing.correctionPending;
    if (entry->feedEntryId.trimmed().isEmpty())
    {
        entry->feedEntryId = existing.feedEntryId;
    }
}

QString TranslationFeedModel::makeFeedEntryId(const TranslationFeedEntry &entry) const
{
    const QString identity = !entry.progressiveUtteranceId.isEmpty()
        ? entry.progressiveUtteranceId
        : !entry.subtitleUnitId.isEmpty()
            ? entry.subtitleUnitId
            : !entry.logicalRequestId.isEmpty()
                ? entry.logicalRequestId
                : entry.normalizedTextHash;
    return QStringLiteral("feed:%1:%2:%3")
        .arg(trimmedLower(identity),
             entry.revisionId.trimmed().isEmpty() ? QString::number(entry.sourceRevision) : trimmedLower(entry.revisionId),
             QString::number(entry.sequence));
}

void TranslationFeedModel::emitDiagnostic(const ChangeKind kind,
                                          const TranslationFeedEntry &entry,
                                          const AppendResult &result,
                                          const bool flagEnabled,
                                          const QString &reason) const
{
    const QString eventName = eventNameForKind(kind);
    QJsonObject fields;
    fields.insert(QStringLiteral("feedEntryId"), entry.feedEntryId);
    fields.insert(QStringLiteral("subtitleUnitId"), entry.subtitleUnitId);
    fields.insert(QStringLiteral("revisionId"), entry.revisionId);
    fields.insert(QStringLiteral("progressiveUtteranceId"), entry.progressiveUtteranceId);
    fields.insert(QStringLiteral("logicalRequestId"), entry.logicalRequestId);
    fields.insert(QStringLiteral("sequence"), entry.sequence);
    fields.insert(QStringLiteral("sourceRevision"), entry.sourceRevision);
    fields.insert(QStringLiteral("finalPresentation"), entry.finalPresentation);
    fields.insert(QStringLiteral("translatedTextLength"), entry.translatedText.size());
    fields.insert(QStringLiteral("sourceTextLength"), entry.sourceText.size());
    fields.insert(QStringLiteral("textHash"), entry.textHash);
    fields.insert(QStringLiteral("normalizedTextHash"), entry.normalizedTextHash);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("currentFeedSize"), m_entries.size());
    fields.insert(QStringLiteral("flagEnabled"), flagEnabled);
    fields.insert(QStringLiteral("evictedCount"), result.evictedCount);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationFeed"),
            QStringLiteral("%1 feedEntryId=%2 subtitleUnitId=%3 revisionId=%4 progressiveUtteranceId=%5 sequence=%6 sourceRevision=%7 final=%8 translatedTextLength=%9 sourceTextLength=%10 reason=%11 currentFeedSize=%12 flagEnabled=%13")
                .arg(eventName,
                     entry.feedEntryId.isEmpty() ? QStringLiteral("-") : entry.feedEntryId,
                     entry.subtitleUnitId.isEmpty() ? QStringLiteral("-") : entry.subtitleUnitId,
                     entry.revisionId.isEmpty() ? QStringLiteral("-") : entry.revisionId,
                     entry.progressiveUtteranceId.isEmpty() ? QStringLiteral("-") : entry.progressiveUtteranceId,
                     QString::number(entry.sequence),
                     QString::number(entry.sourceRevision),
                     entry.finalPresentation ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(entry.translatedText.size()),
                     QString::number(entry.sourceText.size()),
                     reason,
                     QString::number(m_entries.size()),
                     flagEnabled ? QStringLiteral("true") : QStringLiteral("false")));
}
