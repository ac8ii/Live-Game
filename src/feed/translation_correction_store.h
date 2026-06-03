#pragma once

#include "feed/translation_correction_model.h"

#include <QString>

struct TranslationCorrectionStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int correctionCount = 0;
    qint64 bytes = 0;
    int schemaVersion = 1;
};

class TranslationCorrectionStore
{
public:
    explicit TranslationCorrectionStore(QString path = QString());

    QString path() const;
    TranslationCorrectionStoreResult save(const TranslationCorrectionModel &model) const;
    TranslationCorrectionStoreResult load(TranslationCorrectionModel *model) const;

    static constexpr int kSchemaVersion = 1;
    static QString defaultStorePath();

private:
    QString m_path;
};
