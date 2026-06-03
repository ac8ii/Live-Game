#pragma once

#include <QMetaType>
#include <QString>

enum class TranslationCorrectionStatus
{
    Draft,
    Accepted,
    Rejected
};
Q_DECLARE_METATYPE(TranslationCorrectionStatus)

struct TranslationCorrectionEntry
{
    QString correctionId;
    QString feedEntryId;
    QString subtitleUnitId;
    QString revisionId;
    QString progressiveUtteranceId;
    QString logicalRequestId;
    QString originalSourceText;
    QString originalTranslatedText;
    QString correctedTranslatedText;
    QString targetLanguage;
    QString sourceLanguage;
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    QString gameId;
    QString speakerId;
    QString profileId;
    QString profileKey;
    QString profileName;
    bool profileScopeKnown = false;
    QString normalizedSourceHash;
    QString normalizedOriginalTranslationHash;
    QString normalizedCorrectedTranslationHash;
    TranslationCorrectionStatus status = TranslationCorrectionStatus::Draft;
    QString note;
    bool redacted = false;
    bool deleted = false;
    qint64 redactedAtMs = 0;
    qint64 deletedAtMs = 0;
    QString privacyState = QStringLiteral("active");
};
Q_DECLARE_METATYPE(TranslationCorrectionEntry)
