#pragma once

#include "feed/translation_correction_entry.h"
#include "feed/translation_correction_review_queue_model.h"

#include <QString>

struct TranslationCorrectionPhraseIdentity
{
    bool enabled = false;
    bool valid = false;
    QString reason;

    QString phraseIdentityId;
    QString phraseScopeKey;
    QString sourceIdentityHash;
    QString sourceTextHash;
    QString normalizedSourceHash;
    QString languagePairKey;
    QString gameScopeKey;
    QString speakerScopeKey;
    QString profileId;
    QString profileKey;
    QString profileScopeKey;

    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString progressiveUtteranceId;
    QString gameId;
    QString speakerId;
    QString profileName;
    QString sourceLanguage;
    QString targetLanguage;

    bool hasStableSource = false;
    bool hasGameScope = false;
    bool hasProfileScope = false;
    bool profileScopeKnown = false;
    bool hasLanguagePair = false;
    bool sourceTextAvailable = false;
    bool sourceHashAvailable = false;
    bool tooShortForMemory = false;
    bool unstableRuntimeIdentity = false;
};

class TranslationCorrectionPhraseIdentityModel final
{
public:
    TranslationCorrectionPhraseIdentity buildForCorrection(
        const TranslationCorrectionEntry &correction,
        bool enabled) const;

    TranslationCorrectionPhraseIdentity buildForQueueItem(
        const TranslationCorrectionReviewQueueItem &item,
        bool enabled) const;
};
