#pragma once

#include <QJsonObject>
#include <QMetaType>
#include <QString>

struct GameMemoryRecord
{
    QString memoryRecordId;
    QString candidateId;
    QString approvalId;
    QString correctionId;
    QString phraseIdentityId;
    QString phraseScopeKeyHash;
    QString gameId;
    QString profileId;
    QString profileKey;
    QString sourceLanguage;
    QString targetLanguage;
    QString sourceText;
    QString correctedTranslatedText;
    QString sourceHash;
    QString correctedTranslationHash;
    QString originalTranslationHash;
    QString memoryType = QStringLiteral("correction_phrase_translation");
    QString memoryState = QStringLiteral("active");
    qint64 createdAtMs = 0;
    qint64 updatedAtMs = 0;
    qint64 revokedAtMs = 0;
    qint64 invalidatedAtMs = 0;
    qint64 tombstonedAtMs = 0;
    QString provenance;
    QString privacyState = QStringLiteral("active");
    int ingestionVersion = 1;
    QJsonObject metadataOnlyAuditFields;
};
Q_DECLARE_METATYPE(GameMemoryRecord)
