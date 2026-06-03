#pragma once

#include "feed/translation_feed_model.h"

#include <QString>

struct TranslationFeedStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int entryCount = 0;
    qint64 bytes = 0;
    int schemaVersion = 1;
};

class TranslationFeedStore
{
public:
    explicit TranslationFeedStore(QString path = QString());

    QString path() const;
    TranslationFeedStoreResult save(const TranslationFeedModel &model) const;
    TranslationFeedStoreResult load(TranslationFeedModel *model) const;

    static constexpr int kSchemaVersion = 1;
    static QString defaultStorePath();

private:
    QString m_path;
};

