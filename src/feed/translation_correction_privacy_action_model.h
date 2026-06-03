#pragma once

#include "feed/translation_correction_history_model.h"
#include "feed/translation_correction_model.h"
#include "feed/translation_correction_privacy_action.h"
#include "feed/translation_correction_review_decision_model.h"

class TranslationCorrectionPrivacyActionModel final
{
public:
    TranslationCorrectionPrivacyActionResult apply(
        const TranslationCorrectionPrivacyActionRequest &request,
        TranslationCorrectionModel *correctionModel,
        TranslationCorrectionHistoryModel *historyModel,
        TranslationCorrectionReviewDecisionModel *decisionModel,
        bool enabled) const;

private:
    TranslationCorrectionHistoryEvent makeHistoryEvent(
        const TranslationCorrectionPrivacyActionRequest &request,
        const TranslationCorrectionPrivacyActionResult &result,
        const TranslationCorrectionEntry &correction) const;
};
