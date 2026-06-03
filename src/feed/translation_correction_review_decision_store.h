#pragma once

#include "feed/translation_correction_review_decision_model.h"

#include <QString>

struct TranslationCorrectionReviewDecisionStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int decisionCount = 0;
    qint64 bytes = 0;
    int schemaVersion = 1;
};

class TranslationCorrectionReviewDecisionStore
{
public:
    explicit TranslationCorrectionReviewDecisionStore(QString path = QString());

    QString path() const;
    TranslationCorrectionReviewDecisionStoreResult save(
        const TranslationCorrectionReviewDecisionModel &model) const;
    TranslationCorrectionReviewDecisionStoreResult load(
        TranslationCorrectionReviewDecisionModel *model) const;

    static constexpr int kSchemaVersion = 1;
    static QString defaultStorePath();

private:
    QString m_path;
};
