#pragma once

#include "feed/translation_correction_conflict_model.h"
#include "feed/translation_correction_review_queue_model.h"

#include <QString>

struct TranslationCorrectionScopeGateResult
{
    bool enabled = false;
    bool passed = false;
    bool blocked = true;
    QString reason;
    QString correctionId;
    QString reviewItemId;
    QString feedEntryId;
    QString gameId;
    QString speakerId;
    QString profileId;
    QString profileKey;
    bool hasGameScope = false;
    bool hasProfileScope = false;
    bool profileScopeKnown = false;
    bool profileRequired = false;
    bool trustedScope = false;
    bool privacyBlocked = false;
    bool conflictBlocked = false;
    bool decisionBlocked = false;
};

class TranslationCorrectionScopeGateModel final
{
public:
    TranslationCorrectionScopeGateResult evaluateQueueItem(
        const TranslationCorrectionReviewQueueItem &item,
        bool enabled) const;

    TranslationCorrectionScopeGateResult evaluateWithConflicts(
        const TranslationCorrectionReviewQueueItem &item,
        const TranslationCorrectionConflictSnapshot &conflicts,
        bool enabled) const;
};
