#pragma once

#include "feed/translation_correction_privacy_action.h"
#include "feed/translation_correction_review_decision_entry.h"

#include <QVector>

struct TranslationCorrectionReviewDecisionResult
{
    bool accepted = false;
    bool rejected = false;
    QString decisionId;
    QString reason;
};

class TranslationCorrectionReviewDecisionModel final
{
public:
    TranslationCorrectionReviewDecisionResult addOrUpdateDecision(
        TranslationCorrectionReviewDecision decision,
        bool enabled);

    QVector<TranslationCorrectionReviewDecision> decisions() const;
    TranslationCorrectionReviewDecision decisionForReviewItem(const QString &reviewItemId) const;
    TranslationCorrectionReviewDecision decisionForCorrection(const QString &correctionId) const;
    TranslationCorrectionReviewDecisionResult invalidateDecisionForPrivacyAction(
        const TranslationCorrectionPrivacyActionRequest &request,
        bool enabled);
    int size() const;
    bool isEmpty() const;
    void clear();

    static bool isValidDecision(const QString &decision);

private:
    int findDecisionIndex(const TranslationCorrectionReviewDecision &decision) const;
    void normalizeDecision(TranslationCorrectionReviewDecision *decision) const;
    QString makeDecisionId(const TranslationCorrectionReviewDecision &decision) const;
    QString validateDecision(const TranslationCorrectionReviewDecision &decision, bool enabled) const;
    void emitDiagnostic(const QString &eventName,
                        const TranslationCorrectionReviewDecision &decision,
                        const TranslationCorrectionReviewDecisionResult &result,
                        bool enabled,
                        const QString &reason) const;

    QVector<TranslationCorrectionReviewDecision> m_decisions;
};
