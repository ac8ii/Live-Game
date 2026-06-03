#pragma once

#include "feed/translation_correction_memory_candidate_entry.h"

#include <QJsonObject>
#include <QVector>

class TranslationCorrectionMemoryCandidateStore;
struct TranslationCorrectionMemoryCandidateStoreResult;

struct TranslationCorrectionMemoryCandidateResult
{
    bool accepted = false;
    bool rejected = false;
    QString candidateId;
    QString reason;
};

class TranslationCorrectionMemoryCandidateModel final
{
public:
    TranslationCorrectionMemoryCandidateResult addCandidate(
        TranslationCorrectionMemoryCandidate candidate,
        bool enabled);
    TranslationCorrectionMemoryCandidateResult revokeCandidate(
        const QString &candidateId,
        const QString &reason,
        bool enabled);
    TranslationCorrectionMemoryCandidateResult invalidateCandidate(
        const QString &candidateId,
        const QString &reason,
        bool enabled);
    TranslationCorrectionMemoryCandidateResult importCandidateFromStore(
        TranslationCorrectionMemoryCandidate candidate);

    TranslationCorrectionMemoryCandidateStoreResult loadFromStore(
        const TranslationCorrectionMemoryCandidateStore &store);
    TranslationCorrectionMemoryCandidateStoreResult saveToStore(
        const TranslationCorrectionMemoryCandidateStore &store,
        bool enabled) const;

    QVector<TranslationCorrectionMemoryCandidate> candidates() const;
    TranslationCorrectionMemoryCandidate candidateForApprovalId(const QString &approvalId) const;
    TranslationCorrectionMemoryCandidate candidateForPhraseIdentityId(const QString &phraseIdentityId) const;
    TranslationCorrectionMemoryCandidate candidateForCandidateId(const QString &candidateId) const;
    QJsonObject metadataSummary() const;
    int size() const;
    bool isEmpty() const;
    void clear();

    static bool isValidCandidateState(const QString &state);
    static bool isValidPersistedCandidate(const TranslationCorrectionMemoryCandidate &candidate,
                                          QString *error = nullptr);

private:
    QString validateCandidate(const TranslationCorrectionMemoryCandidate &candidate,
                              bool enabled,
                              bool persisted) const;
    void normalizeCandidate(TranslationCorrectionMemoryCandidate *candidate) const;
    int findCandidateIndex(const TranslationCorrectionMemoryCandidate &candidate) const;
    int findCandidateIndexById(const QString &candidateId) const;
    QString makeCandidateId(const TranslationCorrectionMemoryCandidate &candidate) const;
    void emitDiagnostic(const QString &eventName,
                        const TranslationCorrectionMemoryCandidate &candidate,
                        const TranslationCorrectionMemoryCandidateResult &result,
                        bool enabled,
                        const QString &reason) const;

    QVector<TranslationCorrectionMemoryCandidate> m_candidates;
};
