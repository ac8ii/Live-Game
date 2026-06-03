#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>

struct TranslationCorrectionReviewDecision
{
    QString decisionId;
    QString reviewItemId;
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString decision = QStringLiteral("none");
    QString reason;
    QStringList conflictIds;
    bool blocksMemoryCandidate = true;
    bool memoryCandidateMetadataOnly = true;
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    QString gameId;
    QString speakerId;
    QString sourceHash;
    QString originalTranslationHash;
    QString correctedTranslationHash;
};
Q_DECLARE_METATYPE(TranslationCorrectionReviewDecision)
