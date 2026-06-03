#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>

struct TranslationCorrectionMemoryCandidate
{
    QString candidateId;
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
    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;
    QString candidateState = QStringLiteral("candidate");
    QString candidateReason;
    QStringList conflictIds;
    QString scopeGateReason;
    QString phraseIdentityReason;
    QString approvalState;
    QString privacyState = QStringLiteral("active");
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    qint64 revokedAtMs = 0;
    qint64 invalidatedAtMs = 0;
    bool metadataOnly = true;
};
Q_DECLARE_METATYPE(TranslationCorrectionMemoryCandidate)
