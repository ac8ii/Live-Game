#pragma once

#include <deque>

#include <QHash>
#include <QMutex>
#include <QString>

#include "context/intelligence_context.h"

class SessionIntelligenceState final
{
public:
    void resetSession();
    void clearForGameChange();
    void observePresentedLine(const QString &logicalRequestId,
                              const QString &activeGameId,
                              const QString &sourceText,
                              const QString &translatedText,
                              bool finalPresentation);
    SessionIntelligenceSnapshot snapshotForRequest(const QString &activeGameId,
                                                   const QString &logicalRequestId,
                                                   qint64 requestCreatedAtMs) const;
    void trackPendingTranslationRequest(const QString &requestId, const QString &consistencyKey);
    QString translationConsistencyKeyForRequest(const QString &requestId) const;
    void setPendingRefinementContextHint(const QString &requestId, const QString &contextHint);
    QString pendingRefinementContextHint(const QString &requestId) const;
    void clearPendingTranslationRequest(const QString &requestId);
    void rememberAcceptedTranslation(const QString &consistencyKey, const QString &translatedText);
    QString recentAcceptedTranslation(const QString &consistencyKey, qint64 requestCreatedAtMs) const;

private:
    struct PendingRequestState
    {
        QString consistencyKey;
        QString frozenRefinementContextHint;
        qint64 trackedAtMs = 0;
    };

    struct AcceptedTranslationConsistencyItem
    {
        QString consistencyKey;
        QString translatedText;
        qint64 acceptedAtMs = 0;
    };

    void pruneRecentDialogueLocked(qint64 nowMs) const;
    void prunePendingRequestsLocked(qint64 nowMs) const;
    void pruneAcceptedTranslationsLocked(qint64 nowMs) const;

    mutable QMutex m_mutex;
    mutable std::deque<RecentDialogueContextItem> m_recentDialogue;
    mutable std::deque<AcceptedTranslationConsistencyItem> m_recentAcceptedTranslations;
    mutable QHash<QString, PendingRequestState> m_pendingRequests;
};
