#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>

enum class TranslationCorrectionMemoryApprovalState
{
    None,
    ApprovedForMemoryCandidate,
    RejectedForMemory,
    Revoked,
    Blocked
};
Q_DECLARE_METATYPE(TranslationCorrectionMemoryApprovalState)

struct TranslationCorrectionMemoryApproval
{
    QString approvalId;
    QString correctionId;
    QString reviewItemId;
    QString phraseIdentityId;
    QString phraseScopeKeyHash;
    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;
    TranslationCorrectionMemoryApprovalState approvalState = TranslationCorrectionMemoryApprovalState::None;
    QString approvalReason;
    qint64 approvedAtMs = 0;
    qint64 updatedAtMs = 0;
    qint64 revokedAtMs = 0;
    QString approvedBy;
    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;
    QStringList conflictIds;
    QString scopeGateReason;
    QString phraseIdentityReason;
    QString privacyState = QStringLiteral("active");
    bool metadataOnly = true;
};
Q_DECLARE_METATYPE(TranslationCorrectionMemoryApproval)
