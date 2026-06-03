#pragma once

#include "feed/translation_correction_history_model.h"

#include <QString>

struct TranslationCorrectionHistoryStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int eventCount = 0;
    qint64 bytes = 0;
    int schemaVersion = 1;
};

class TranslationCorrectionHistoryStore
{
public:
    explicit TranslationCorrectionHistoryStore(QString path = QString());

    QString path() const;
    TranslationCorrectionHistoryStoreResult save(const TranslationCorrectionHistoryModel &model) const;
    TranslationCorrectionHistoryStoreResult load(TranslationCorrectionHistoryModel *model) const;

    static constexpr int kSchemaVersion = 1;
    static QString defaultStorePath();

private:
    QString m_path;
};
