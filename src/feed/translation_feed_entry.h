#pragma once

#include <QMetaType>
#include <QString>

struct TranslationFeedEntry
{
    QString feedEntryId;
    QString subtitleUnitId;
    QString revisionId;
    QString progressiveUtteranceId;
    QString logicalRequestId;
    QString sourceText;
    QString translatedText;
    QString targetLanguage;
    QString sourceLanguage;
    qint64 timestampMs = 0;
    qint64 sequence = 0;
    int sourceRevision = 0;
    bool finalPresentation = false;
    QString sourceKind;
    QString requestKind;
    QString gameId;
    QString speakerId;
    QString profileId;
    QString profileKey;
    QString profileName;
    QString textHash;
    QString normalizedTextHash;
    bool pinned = false;
    bool correctionPending = false;
};
Q_DECLARE_METATYPE(TranslationFeedEntry)
