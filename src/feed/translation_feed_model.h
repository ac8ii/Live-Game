#pragma once

#include "feed/translation_feed_entry.h"

#include <QObject>
#include <QVector>

class TranslationFeedModel final : public QObject
{
    Q_OBJECT

public:
    struct AppendResult
    {
        bool accepted = false;
        bool appended = false;
        bool updated = false;
        bool rejected = false;
        int index = -1;
        int evictedCount = 0;
        QString feedEntryId;
        QString reason;
    };

    explicit TranslationFeedModel(QObject *parent = nullptr);

    AppendResult appendOrUpdate(TranslationFeedEntry entry, bool flagEnabled = true);
    void clearSession();

    QVector<TranslationFeedEntry> entries() const;
    QVector<TranslationFeedEntry> recentEntries(int limit) const;
    int size() const;
    bool isEmpty() const;

    int maxEntries() const;
    void setMaxEntries(int maxEntries);

    static QString normalizedTextHash(const QString &text);

    enum class ChangeKind
    {
        Appended,
        Updated,
        Rejected,
        Evicted
    };

private:
    int findUpdateIndex(const TranslationFeedEntry &entry) const;
    int findOldestUnpinnedIndex() const;
    bool hasCapacityForAppend() const;
    void normalizeEntry(TranslationFeedEntry *entry) const;
    void preserveUserState(TranslationFeedEntry *entry, const TranslationFeedEntry &existing) const;
    QString makeFeedEntryId(const TranslationFeedEntry &entry) const;
    void emitDiagnostic(ChangeKind kind,
                        const TranslationFeedEntry &entry,
                        const AppendResult &result,
                        bool flagEnabled,
                        const QString &reason) const;

    QVector<TranslationFeedEntry> m_entries;
    int m_maxEntries = 300;
};
