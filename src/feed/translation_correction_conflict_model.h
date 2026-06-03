#pragma once

#include "feed/translation_correction_review_queue_model.h"

#include <QString>
#include <QStringList>
#include <QVector>

struct TranslationCorrectionConflict
{
    QString conflictId;
    QString conflictType;
    QString primaryCorrectionId;
    QStringList relatedCorrectionIds;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString gameId;
    QString speakerId;
    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;
    QString reason;
    bool blocksMemoryCandidate = true;
    bool severe = false;
};

struct TranslationCorrectionConflictSnapshot
{
    bool enabled = false;
    QString reason;
    int conflictCount = 0;
    int severeCount = 0;
    int memoryBlockingCount = 0;
    QVector<TranslationCorrectionConflict> conflicts;
};

class TranslationCorrectionConflictModel final
{
public:
    TranslationCorrectionConflictSnapshot detectConflicts(
        const TranslationCorrectionReviewQueueSnapshot &queue,
        bool enabled) const;
};
