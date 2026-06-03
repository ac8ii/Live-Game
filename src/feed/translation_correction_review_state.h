#pragma once

#include <QMetaType>
#include <QString>

struct TranslationCorrectionReviewState
{
    bool hasCorrection = false;
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString currentStatus = QStringLiteral("none");
    QString latestEventType;
    qint64 latestEventAtMs = 0;
    int eventCount = 0;
    int acceptedCount = 0;
    int supersededCount = 0;
    int rejectedCount = 0;
    int archivedCount = 0;
    bool hasHistory = false;
    bool hasAcceptedCorrection = false;
    bool hasSupersededHistory = false;
    bool isMemoryCandidateEligible = false;
    QString memoryCandidateBlockedReason = QStringLiteral("no_correction");
    QString reviewStateLabel = QStringLiteral("none");
};
Q_DECLARE_METATYPE(TranslationCorrectionReviewState)
