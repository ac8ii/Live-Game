#pragma once

#include <QMetaType>
#include <QString>

struct TranslationCorrectionHistoryEvent
{
    QString eventId;
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString revisionId;
    QString progressiveUtteranceId;
    QString logicalRequestId;
    QString eventType;
    QString previousStatus;
    QString newStatus;
    QString previousCorrectedHash;
    QString newCorrectedHash;
    qint64 createdAtMs = 0;
    QString gameId;
    QString speakerId;
    QString sourceLanguage;
    QString targetLanguage;
    QString note;
};
Q_DECLARE_METATYPE(TranslationCorrectionHistoryEvent)
