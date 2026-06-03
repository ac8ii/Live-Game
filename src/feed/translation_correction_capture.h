#pragma once

#include <QString>

struct TranslationCorrectionCaptureRequest
{
    QString feedEntryId;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString correctedTranslatedText;
    QString note;
    QString status = QStringLiteral("accepted");
};

struct TranslationCorrectionCaptureResult
{
    bool success = false;
    QString reason;
    QString correctionId;
    QString feedEntryId;
    QString status;
    bool saved = false;
    bool snapshotRefreshed = false;
};
