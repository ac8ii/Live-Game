#pragma once

#include <QString>

struct TranslationCorrectionPrivacyActionRequest
{
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString action;
    QString reason;
    bool preserveAuditMetadata = true;
};

struct TranslationCorrectionPrivacyActionResult
{
    bool success = false;
    bool rejected = false;
    QString action;
    QString reason;
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString privacyState;
    bool correctionUpdated = false;
    bool historyEventAdded = false;
    bool decisionInvalidated = false;
    bool saved = false;
};
