#include "context/session_intelligence_state.h"

#include <algorithm>
#include <QDateTime>
#include <QMutexLocker>

#include "core/utility.h"

namespace
{

constexpr int kRecentDialogueContextCapacity = 4;
constexpr int kRecentDialogueSnapshotCandidateLimit = 3;
constexpr qint64 kRecentDialogueContextRetentionMs = 25000;
constexpr qint64 kRecentDialogueContextPrimaryWindowMs = 12000;
constexpr int kAcceptedTranslationConsistencyCapacity = 24;
constexpr qint64 kAcceptedTranslationConsistencyRetentionMs = 20000;
constexpr int kPendingRequestCapacity = 64;
constexpr qint64 kPendingRequestRetentionMs = 90000;

int simplifiedWordCount(const QString &text)
{
    const QString simplified = text.simplified();
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

bool isStrongTerminalPunctuation(const QChar character)
{
    return character == QLatin1Char('.')
        || character == QLatin1Char('!')
        || character == QLatin1Char('?')
        || character == QChar(0x061F)
        || character == QChar(0x2026);
}

bool isUsefulDialogueContextLine(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const int wordCount = simplifiedWordCount(normalized);
    const bool endsStrongTerminal = !normalized.isEmpty() && isStrongTerminalPunctuation(normalized.back());
    if (wordCount >= 3 || normalized.size() >= 18)
    {
        return true;
    }

    return endsStrongTerminal && (wordCount >= 2 || normalized.size() >= 10);
}

bool containsOverlayArtifact(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    const QString folded = normalized.toCaseFolded();
    return normalized.contains(QStringLiteral("[[TERM_"))
        || normalized.contains(QStringLiteral("[[NAME_"))
        || normalized.contains(QStringLiteral("[[CTX_"))
        || normalized.contains(QStringLiteral("```"))
        || folded.startsWith(QStringLiteral("translation:"))
        || folded.startsWith(QStringLiteral("translated text:"))
        || folded.startsWith(QStringLiteral("translated line:"))
        || folded.startsWith(QStringLiteral("arabic translation:"))
        || folded.startsWith(QStringLiteral("final translation:"))
        || folded.startsWith(QStringLiteral("subtitle:"));
}

bool shouldStoreDialogueContextItem(const QString &sourceText,
                                    const QString &translatedText,
                                    const bool finalPresentation)
{
    if (!finalPresentation)
    {
        return false;
    }

    const QString normalizedSource = Utility::normalizeDisplayText(sourceText);
    const QString normalizedTranslation = Utility::normalizeDisplayText(translatedText);
    if (normalizedSource.isEmpty() || normalizedTranslation.isEmpty())
    {
        return false;
    }

    if (containsOverlayArtifact(normalizedSource) || containsOverlayArtifact(normalizedTranslation))
    {
        return false;
    }

    return isUsefulDialogueContextLine(normalizedSource) || isUsefulDialogueContextLine(normalizedTranslation);
}

}

void SessionIntelligenceState::resetSession()
{
    QMutexLocker locker(&m_mutex);
    m_recentDialogue.clear();
    m_recentAcceptedTranslations.clear();
    m_pendingRequests.clear();
}

void SessionIntelligenceState::clearForGameChange()
{
    resetSession();
}

void SessionIntelligenceState::observePresentedLine(const QString &logicalRequestId,
                                                    const QString &activeGameId,
                                                    const QString &sourceText,
                                                    const QString &translatedText,
                                                    const bool finalPresentation)
{
    if (!shouldStoreDialogueContextItem(sourceText, translatedText, finalPresentation))
    {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    pruneRecentDialogueLocked(nowMs);
    pruneAcceptedTranslationsLocked(nowMs);
    prunePendingRequestsLocked(nowMs);

    RecentDialogueContextItem item;
    item.logicalRequestId = logicalRequestId.trimmed();
    item.activeGameId = activeGameId.trimmed();
    item.sourceText = Utility::normalizeDisplayText(sourceText);
    item.translatedText = Utility::normalizeDisplayText(translatedText);
    item.displayedAtMs = nowMs;

    for (RecentDialogueContextItem &existing : m_recentDialogue)
    {
        if (!existing.logicalRequestId.trimmed().isEmpty()
            && existing.logicalRequestId.compare(item.logicalRequestId, Qt::CaseInsensitive) == 0)
        {
            existing = item;
            return;
        }
    }

    m_recentDialogue.push_back(item);
    while (m_recentDialogue.size() > kRecentDialogueContextCapacity)
    {
        m_recentDialogue.pop_front();
    }
}

SessionIntelligenceSnapshot SessionIntelligenceState::snapshotForRequest(const QString &activeGameId,
                                                                         const QString &logicalRequestId,
                                                                         const qint64 requestCreatedAtMs) const
{
    SessionIntelligenceSnapshot snapshot;
    const qint64 nowMs = requestCreatedAtMs > 0
        ? requestCreatedAtMs
        : QDateTime::currentMSecsSinceEpoch();

    QMutexLocker locker(&m_mutex);
    pruneRecentDialogueLocked(nowMs);
    pruneAcceptedTranslationsLocked(nowMs);
    prunePendingRequestsLocked(nowMs);
    if (m_recentDialogue.empty())
    {
        return snapshot;
    }

    QList<RecentDialogueContextItem> selectedItems;
    const QString normalizedGameId = activeGameId.trimmed();
    const QString normalizedLogicalRequestId = logicalRequestId.trimmed();

    for (auto it = m_recentDialogue.rbegin();
         it != m_recentDialogue.rend() && selectedItems.size() < kRecentDialogueSnapshotCandidateLimit;
         ++it)
    {
        const RecentDialogueContextItem &item = *it;
        if (item.displayedAtMs <= 0 || item.displayedAtMs > nowMs)
        {
            continue;
        }

        const qint64 ageMs = nowMs - item.displayedAtMs;
        if (ageMs > kRecentDialogueContextRetentionMs || ageMs > kRecentDialogueContextPrimaryWindowMs)
        {
            continue;
        }

        if (!normalizedLogicalRequestId.isEmpty()
            && !item.logicalRequestId.trimmed().isEmpty()
            && item.logicalRequestId.compare(normalizedLogicalRequestId, Qt::CaseInsensitive) == 0)
        {
            continue;
        }

        if (!normalizedGameId.isEmpty())
        {
            if (item.activeGameId.trimmed().isEmpty()
                || item.activeGameId.compare(normalizedGameId, Qt::CaseInsensitive) != 0)
            {
                continue;
            }
        }
        else if (!item.activeGameId.trimmed().isEmpty())
        {
            continue;
        }

        if (!shouldStoreDialogueContextItem(item.sourceText, item.translatedText, true))
        {
            continue;
        }

        selectedItems.prepend(item);
    }

    std::sort(selectedItems.begin(), selectedItems.end(), [](const RecentDialogueContextItem &left,
                                                             const RecentDialogueContextItem &right) {
        if (left.displayedAtMs == right.displayedAtMs)
        {
            return left.sourceText.compare(right.sourceText, Qt::CaseInsensitive) < 0;
        }

        return left.displayedAtMs < right.displayedAtMs;
    });

    snapshot.recentDialogue = selectedItems;
    return snapshot;
}

void SessionIntelligenceState::trackPendingTranslationRequest(const QString &requestId,
                                                              const QString &consistencyKey)
{
    const QString normalizedRequestId = requestId.trimmed();
    const QString normalizedConsistencyKey = consistencyKey.trimmed();
    if (normalizedRequestId.isEmpty() || normalizedConsistencyKey.isEmpty())
    {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    prunePendingRequestsLocked(nowMs);

    PendingRequestState state;
    state.consistencyKey = normalizedConsistencyKey;
    state.trackedAtMs = nowMs;
    m_pendingRequests.insert(normalizedRequestId, state);
    prunePendingRequestsLocked(nowMs);
}

QString SessionIntelligenceState::translationConsistencyKeyForRequest(const QString &requestId) const
{
    const QString normalizedRequestId = requestId.trimmed();
    if (normalizedRequestId.isEmpty())
    {
        return QString();
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    prunePendingRequestsLocked(nowMs);
    return m_pendingRequests.value(normalizedRequestId).consistencyKey;
}

void SessionIntelligenceState::setPendingRefinementContextHint(const QString &requestId,
                                                               const QString &contextHint)
{
    const QString normalizedRequestId = requestId.trimmed();
    if (normalizedRequestId.isEmpty())
    {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    prunePendingRequestsLocked(nowMs);

    auto it = m_pendingRequests.find(normalizedRequestId);
    if (it == m_pendingRequests.end())
    {
        return;
    }

    it->frozenRefinementContextHint = Utility::normalizeDisplayText(contextHint);
    it->trackedAtMs = nowMs;
}

QString SessionIntelligenceState::pendingRefinementContextHint(const QString &requestId) const
{
    const QString normalizedRequestId = requestId.trimmed();
    if (normalizedRequestId.isEmpty())
    {
        return QString();
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    prunePendingRequestsLocked(nowMs);
    return m_pendingRequests.value(normalizedRequestId).frozenRefinementContextHint;
}

void SessionIntelligenceState::clearPendingTranslationRequest(const QString &requestId)
{
    const QString normalizedRequestId = requestId.trimmed();
    if (normalizedRequestId.isEmpty())
    {
        return;
    }

    QMutexLocker locker(&m_mutex);
    m_pendingRequests.remove(normalizedRequestId);
}

void SessionIntelligenceState::rememberAcceptedTranslation(const QString &consistencyKey,
                                                           const QString &translatedText)
{
    const QString normalizedConsistencyKey = consistencyKey.trimmed();
    const QString normalizedTranslation = Utility::normalizeDisplayText(translatedText);
    if (normalizedConsistencyKey.isEmpty() || normalizedTranslation.isEmpty())
    {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QMutexLocker locker(&m_mutex);
    pruneAcceptedTranslationsLocked(nowMs);

    for (auto it = m_recentAcceptedTranslations.begin(); it != m_recentAcceptedTranslations.end(); ++it)
    {
        if (it->consistencyKey.compare(normalizedConsistencyKey, Qt::CaseInsensitive) == 0)
        {
            m_recentAcceptedTranslations.erase(it);
            break;
        }
    }

    AcceptedTranslationConsistencyItem item;
    item.consistencyKey = normalizedConsistencyKey;
    item.translatedText = normalizedTranslation;
    item.acceptedAtMs = nowMs;
    m_recentAcceptedTranslations.push_back(item);
    while (m_recentAcceptedTranslations.size() > kAcceptedTranslationConsistencyCapacity)
    {
        m_recentAcceptedTranslations.pop_front();
    }
}

QString SessionIntelligenceState::recentAcceptedTranslation(const QString &consistencyKey,
                                                            const qint64 requestCreatedAtMs) const
{
    const QString normalizedConsistencyKey = consistencyKey.trimmed();
    if (normalizedConsistencyKey.isEmpty())
    {
        return QString();
    }

    const qint64 cutoffMs = requestCreatedAtMs > 0
        ? requestCreatedAtMs
        : QDateTime::currentMSecsSinceEpoch();

    QMutexLocker locker(&m_mutex);
    pruneAcceptedTranslationsLocked(cutoffMs);
    for (auto it = m_recentAcceptedTranslations.rbegin(); it != m_recentAcceptedTranslations.rend(); ++it)
    {
        if (it->consistencyKey.compare(normalizedConsistencyKey, Qt::CaseInsensitive) != 0)
        {
            continue;
        }

        if (it->acceptedAtMs > 0 && it->acceptedAtMs <= cutoffMs)
        {
            return it->translatedText;
        }
    }

    return QString();
}

void SessionIntelligenceState::pruneRecentDialogueLocked(const qint64 nowMs) const
{
    while (!m_recentDialogue.empty())
    {
        const RecentDialogueContextItem &item = m_recentDialogue.front();
        if (item.displayedAtMs > 0 && (nowMs - item.displayedAtMs) <= kRecentDialogueContextRetentionMs)
        {
            break;
        }

        m_recentDialogue.pop_front();
    }
}

void SessionIntelligenceState::prunePendingRequestsLocked(const qint64 nowMs) const
{
    for (auto it = m_pendingRequests.begin(); it != m_pendingRequests.end();)
    {
        if (it->trackedAtMs > 0 && (nowMs - it->trackedAtMs) <= kPendingRequestRetentionMs)
        {
            ++it;
            continue;
        }

        it = m_pendingRequests.erase(it);
    }

    while (m_pendingRequests.size() > kPendingRequestCapacity)
    {
        auto oldest = m_pendingRequests.begin();
        for (auto it = m_pendingRequests.begin(); it != m_pendingRequests.end(); ++it)
        {
            if (it->trackedAtMs < oldest->trackedAtMs)
            {
                oldest = it;
            }
        }

        m_pendingRequests.erase(oldest);
    }
}

void SessionIntelligenceState::pruneAcceptedTranslationsLocked(const qint64 nowMs) const
{
    while (!m_recentAcceptedTranslations.empty())
    {
        const AcceptedTranslationConsistencyItem &item = m_recentAcceptedTranslations.front();
        if (item.acceptedAtMs > 0 && (nowMs - item.acceptedAtMs) <= kAcceptedTranslationConsistencyRetentionMs)
        {
            break;
        }

        m_recentAcceptedTranslations.pop_front();
    }
}



