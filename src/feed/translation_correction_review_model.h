#pragma once

#include "feed/translation_correction_history_model.h"
#include "feed/translation_correction_model.h"
#include "feed/translation_correction_review_state.h"
#include "feed/translation_feed_entry.h"

class TranslationCorrectionReviewModel final
{
public:
    TranslationCorrectionReviewModel(const TranslationCorrectionModel *correctionModel = nullptr,
                                     const TranslationCorrectionHistoryModel *historyModel = nullptr);

    void setCorrectionModel(const TranslationCorrectionModel *correctionModel);
    void setHistoryModel(const TranslationCorrectionHistoryModel *historyModel);

    TranslationCorrectionReviewState reviewStateForCorrection(const TranslationCorrectionEntry &correction,
                                                              bool enabled = true) const;
    TranslationCorrectionReviewState reviewStateForFeedEntry(const TranslationFeedEntry &feedEntry,
                                                             bool enabled = true) const;

    static TranslationCorrectionReviewState emptyState(const QString &reason = QStringLiteral("no_correction"));
    static QString reviewLabelFor(const TranslationCorrectionReviewState &state);

private:
    TranslationCorrectionEntry bestCorrectionForFeedEntry(const TranslationFeedEntry &feedEntry) const;
    QVector<TranslationCorrectionHistoryEvent> matchingEventsFor(const TranslationCorrectionEntry &correction) const;
    void populateHistory(TranslationCorrectionReviewState *state,
                         const QVector<TranslationCorrectionHistoryEvent> &events) const;
    void populateMemoryEligibility(TranslationCorrectionReviewState *state,
                                   const TranslationCorrectionEntry &correction) const;
    void emitDiagnostic(const QString &eventName,
                        bool enabled,
                        const QString &reason,
                        const TranslationCorrectionReviewState &state) const;

    const TranslationCorrectionModel *m_correctionModel = nullptr;
    const TranslationCorrectionHistoryModel *m_historyModel = nullptr;
};
