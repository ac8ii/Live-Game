#pragma once

#include "feed/translation_correction_conflict_model.h"
#include "feed/translation_correction_memory_candidate_entry.h"
#include "feed/translation_correction_model.h"

#include <QString>

class TranslationCorrectionMemoryApprovalModel;

struct TranslationCorrectionMemoryTextResolutionResult
{
    bool enabled = false;
    bool success = false;
    bool blocked = true;
    QString reason;

    QString candidateId;
    QString approvalId;
    QString correctionId;
    QString phraseIdentityId;
    QString gameId;
    QString profileId;
    QString sourceLanguage;
    QString targetLanguage;

    QString sourceText;
    QString originalTranslatedText;
    QString correctedTranslatedText;

    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;

    bool candidateMetadataOnly = true;
    bool correctionActive = false;
    bool correctionAccepted = false;
    bool privacySafe = false;
    bool hashMatched = false;
    bool phraseIdentityValid = false;
    bool scopeGatePassed = false;
    bool conflictFree = false;
};

class TranslationCorrectionMemoryTextResolver final
{
public:
    TranslationCorrectionMemoryTextResolutionResult resolve(
        const TranslationCorrectionMemoryCandidate &candidate,
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionMemoryApprovalModel *approvalModel,
        const TranslationCorrectionReviewQueueItem *queueItem,
        const TranslationCorrectionConflictSnapshot *conflicts,
        bool enabled) const;
};
