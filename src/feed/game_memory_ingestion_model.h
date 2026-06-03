#pragma once

#include "feed/game_memory_model.h"
#include "feed/game_memory_store.h"
#include "feed/translation_correction_memory_approval_model.h"
#include "feed/translation_correction_memory_candidate_model.h"
#include "feed/translation_correction_memory_text_resolver.h"

#include <QString>

struct GameMemoryIngestionRequest
{
    QString candidateId;
    QString reason;
    bool enabled = false;
};

struct GameMemoryIngestionResult
{
    bool accepted = false;
    bool rejected = false;
    QString reason;
    QString memoryRecordId;
    QString candidateId;
    QString approvalId;
    QString correctionId;
    QString phraseIdentityId;
    QString gameId;
    QString profileId;
    bool textResolved = false;
    bool recordCreated = false;
    bool storeSaved = false;
};

class GameMemoryIngestionModel final
{
public:
    GameMemoryIngestionResult ingestCandidate(
        const QString &candidateId,
        const TranslationCorrectionMemoryCandidateModel &candidateModel,
        const TranslationCorrectionMemoryApprovalModel &approvalModel,
        const TranslationCorrectionModel &correctionModel,
        const TranslationCorrectionReviewQueueItem *queueItem,
        const TranslationCorrectionConflictSnapshot *conflicts,
        GameMemoryModel *memoryModel,
        GameMemoryStore *memoryStore,
        bool enabled) const;

private:
    void emitDiagnostic(const QString &eventName,
                        const GameMemoryIngestionResult &result,
                        int sourceTextLength,
                        int correctedTextLength,
                        bool enabled) const;
};
