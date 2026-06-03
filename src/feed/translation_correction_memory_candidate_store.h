#pragma once

#include "feed/translation_correction_memory_candidate_model.h"

#include <QString>

struct TranslationCorrectionMemoryCandidateStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int schemaVersion = 1;
    int candidateCount = 0;
    qint64 bytes = 0;
};

class TranslationCorrectionMemoryCandidateStore final
{
public:
    static constexpr int kSchemaVersion = 1;

    explicit TranslationCorrectionMemoryCandidateStore(QString path = QString());

    QString path() const;
    TranslationCorrectionMemoryCandidateStoreResult save(
        const TranslationCorrectionMemoryCandidateModel &model,
        bool enabled) const;
    TranslationCorrectionMemoryCandidateStoreResult load(
        TranslationCorrectionMemoryCandidateModel *model) const;

    static QString defaultStorePath();

private:
    QString m_path;
};
