#pragma once

#include "feed/translation_correction_conflict_model.h"
#include "feed/translation_correction_entry.h"
#include "feed/translation_correction_memory_approval_entry.h"
#include "feed/translation_correction_phrase_identity_model.h"
#include "feed/translation_correction_review_decision_entry.h"
#include "feed/translation_correction_review_queue_model.h"
#include "feed/translation_correction_scope_gate_model.h"

#include <QJsonObject>
#include <QVector>

class TranslationCorrectionMemoryApprovalStore;
struct TranslationCorrectionMemoryApprovalStoreResult;

struct TranslationCorrectionMemoryApprovalOptions
{
    bool enabled = false;
    bool profileRequired = false;
};

struct TranslationCorrectionMemoryApprovalRequest
{
    TranslationCorrectionEntry correction;
    TranslationCorrectionReviewQueueItem reviewItem;
    TranslationCorrectionScopeGateResult scopeGate;
    TranslationCorrectionPhraseIdentity phraseIdentity;
    TranslationCorrectionConflictSnapshot conflicts;
    TranslationCorrectionReviewDecision reviewDecision;
    QString approvalReason;
    QString approvedBy;
    QString privacyState;
    QStringList conflictIds;
    bool explicitApprovalAction = false;
};

struct TranslationCorrectionMemoryApprovalResult
{
    bool accepted = false;
    bool rejected = false;
    QString approvalId;
    QString correctionId;
    TranslationCorrectionMemoryApprovalState approvalState = TranslationCorrectionMemoryApprovalState::None;
    QString reason;
};

class TranslationCorrectionMemoryApprovalModel final
{
public:
    explicit TranslationCorrectionMemoryApprovalModel(
        TranslationCorrectionMemoryApprovalOptions options = TranslationCorrectionMemoryApprovalOptions());

    void setOptions(const TranslationCorrectionMemoryApprovalOptions &options);
    TranslationCorrectionMemoryApprovalOptions options() const;

    TranslationCorrectionMemoryApprovalResult approveForMemoryCandidate(
        TranslationCorrectionMemoryApprovalRequest request);
    TranslationCorrectionMemoryApprovalResult rejectForMemory(
        TranslationCorrectionMemoryApprovalRequest request);
    TranslationCorrectionMemoryApprovalResult revokeApproval(
        TranslationCorrectionMemoryApprovalRequest request);
    TranslationCorrectionMemoryApprovalResult blockApproval(
        TranslationCorrectionMemoryApprovalRequest request);

    QString validateApprovalRequest(
        const TranslationCorrectionMemoryApprovalRequest &request,
        TranslationCorrectionMemoryApprovalState targetState) const;
    TranslationCorrectionMemoryApprovalResult importApprovalFromStore(
        TranslationCorrectionMemoryApproval approval);
    TranslationCorrectionMemoryApprovalResult invalidateForCorrection(
        const TranslationCorrectionEntry &correction,
        const QString &reason = QString());
    TranslationCorrectionMemoryApprovalStoreResult loadFromStore(
        const TranslationCorrectionMemoryApprovalStore &store);
    TranslationCorrectionMemoryApprovalStoreResult saveToStore(
        const TranslationCorrectionMemoryApprovalStore &store) const;

    TranslationCorrectionMemoryApproval approvalForCorrectionId(const QString &correctionId) const;
    TranslationCorrectionMemoryApproval approvalForReviewItemId(const QString &reviewItemId) const;
    TranslationCorrectionMemoryApproval approvalForApprovalId(const QString &approvalId) const;
    QVector<TranslationCorrectionMemoryApproval> approvals() const;
    QJsonObject metadataSummary() const;
    int size() const;
    bool isEmpty() const;
    void clear();

    static QString stateName(TranslationCorrectionMemoryApprovalState state);
    static TranslationCorrectionMemoryApprovalState stateFromName(const QString &stateName);
    static bool isValidPersistedApproval(const TranslationCorrectionMemoryApproval &approval,
                                         QString *error = nullptr);

private:
    TranslationCorrectionMemoryApprovalResult upsertApproval(
        TranslationCorrectionMemoryApprovalRequest request,
        TranslationCorrectionMemoryApprovalState targetState);
    TranslationCorrectionMemoryApproval makeApproval(
        const TranslationCorrectionMemoryApprovalRequest &request,
        TranslationCorrectionMemoryApprovalState targetState) const;
    void normalizeApproval(TranslationCorrectionMemoryApproval *approval) const;
    int findApprovalIndex(const TranslationCorrectionMemoryApproval &approval) const;
    int findApprovalIndexForCorrection(const QString &correctionId) const;
    QString makeApprovalId(const TranslationCorrectionMemoryApproval &approval) const;
    void emitDiagnostic(const QString &eventName,
                        const TranslationCorrectionMemoryApproval &approval,
                        const TranslationCorrectionMemoryApprovalResult &result,
                        const QString &reason) const;

    TranslationCorrectionMemoryApprovalOptions m_options;
    QVector<TranslationCorrectionMemoryApproval> m_approvals;
};
