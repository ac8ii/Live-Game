#pragma once

#include "feed/translation_feed_read_model.h"

#include <QString>
#include <QVector>

struct TranslationFeedUiRow
{
    QString feedEntryId;
    QString translation;
    QString source;
    QString logicalRequestId;
    QString subtitleUnitId;
    qint64 sequence = 0;
    bool finalPresentation = false;
    QString timestamp;
    QString contextTitle;
    QString profileId;
    QString profileKey;
    QString profileName;
    QString correctionId;
    QString correctionStatus = QStringLiteral("none");
    bool correctionPending = false;
    bool hasAcceptedCorrection = false;
    QString correctionReviewState = QStringLiteral("none");
    int correctionHistoryEventCount = 0;
    QString correctionLatestEventType;
    qint64 correctionLatestEventAtMs = 0;
    bool correctionHasSupersededHistory = false;
    bool correctionMemoryCandidateEligible = false;
    QString correctionMemoryCandidateBlockedReason = QStringLiteral("no_correction");
};

struct TranslationFeedUiAdapterResult
{
    bool enabled = false;
    bool rendered = false;
    QString reason;
    QString consumer;
    QString source = QStringLiteral("backend_snapshot");
    int entryCount = 0;
    int renderedRows = 0;
    QVector<TranslationFeedUiRow> rows;
};

class TranslationFeedUiAdapter final
{
public:
    TranslationFeedUiAdapter() = default;

    TranslationFeedUiAdapterResult buildRows(const TranslationFeedReadbackResult &snapshot,
                                             bool enabled,
                                             const QString &consumer = QStringLiteral("MainWindow")) const;
};
