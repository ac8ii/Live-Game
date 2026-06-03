#pragma once

#include "feed/translation_correction_history_model.h"
#include "feed/translation_correction_model.h"
#include "feed/translation_correction_review_state.h"
#include "feed/translation_feed_entry.h"
#include "feed/translation_feed_model.h"

#include <QString>
#include <QVector>

struct TranslationFeedSnapshotEntry
{
    QString feedEntryId;
    QString subtitleUnitId;
    QString revisionId;
    QString logicalRequestId;
    QString sourceText;
    QString translatedText;
    QString targetLanguage;
    qint64 timestampMs = 0;
    qint64 sequence = 0;
    int sourceRevision = 0;
    bool finalPresentation = false;
    QString gameId;
    QString speakerId;
    QString profileId;
    QString profileKey;
    QString profileName;
    bool pinned = false;
    bool correctionPending = false;
    QString correctionId;
    QString correctionStatus = QStringLiteral("none");
    bool hasAcceptedCorrection = false;
    QString correctedTranslatedText;
    int correctedTextLength = 0;
    QString correctedTextHash;
    QString correctionReviewState = QStringLiteral("none");
    int correctionHistoryEventCount = 0;
    QString correctionLatestEventType;
    qint64 correctionLatestEventAtMs = 0;
    bool correctionHasSupersededHistory = false;
    bool correctionMemoryCandidateEligible = false;
    QString correctionMemoryCandidateBlockedReason = QStringLiteral("no_correction");
};

struct TranslationFeedReadbackResult
{
    bool enabled = false;
    bool published = false;
    QString reason;
    QString consumer;
    int currentFeedSize = 0;
    QVector<TranslationFeedSnapshotEntry> entries;
};

class TranslationFeedReadModel final
{
public:
    explicit TranslationFeedReadModel(const TranslationFeedModel *model = nullptr,
                                      const TranslationCorrectionModel *correctionModel = nullptr,
                                      const TranslationCorrectionHistoryModel *correctionHistoryModel = nullptr);

    void setModel(const TranslationFeedModel *model);
    void setCorrectionModel(const TranslationCorrectionModel *correctionModel);
    void setCorrectionHistoryModel(const TranslationCorrectionHistoryModel *correctionHistoryModel);
    TranslationFeedReadbackResult snapshot(bool enabled,
                                           const QString &consumer = QString(),
                                           int limit = 0,
                                           bool correctionsEnabled = false) const;

    static TranslationFeedSnapshotEntry snapshotEntryFrom(const TranslationFeedEntry &entry);

private:
    const TranslationFeedModel *m_model = nullptr;
    const TranslationCorrectionModel *m_correctionModel = nullptr;
    const TranslationCorrectionHistoryModel *m_correctionHistoryModel = nullptr;
};
