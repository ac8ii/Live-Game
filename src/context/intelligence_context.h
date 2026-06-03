#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QRect>
#include <QString>
#include <QStringList>

struct RecentDialogueContextItem
{
    QString logicalRequestId;
    QString activeGameId;
    QString sourceText;
    QString translatedText;
    qint64 displayedAtMs = 0;
};
Q_DECLARE_METATYPE(RecentDialogueContextItem)

struct GameContextSnapshot
{
    QString activeGameId;
    QString activeGameDisplayName;
    QString contextSource = QStringLiteral("unknown");
    bool profileLoaded = false;
    QString profileSupportTier;
    QString profileQualityLabel;
    QString profileVersion;
    QString recommendedMode;
    double detectionConfidence = 0.0;
    QDateTime detectedAt;
    QStringList protectedTerms;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
    QHash<QString, QString> speakerAliases;
    quint32 targetProcessId = 0;
    QString targetExecutablePath;
    quintptr targetWindowHandle = 0;
    QRect targetWindowRect;
};
Q_DECLARE_METATYPE(GameContextSnapshot)

struct SessionIntelligenceSnapshot
{
    QList<RecentDialogueContextItem> recentDialogue;
    QStringList speakerHints;
    QStringList entityHints;
    QStringList topicHints;
    double confidence = 0.0;
};
Q_DECLARE_METATYPE(SessionIntelligenceSnapshot)

struct BackgroundIntelligenceSnapshot
{
    QStringList contextualHints;
    QStringList externalSignals;
    double confidence = 0.0;
};
Q_DECLARE_METATYPE(BackgroundIntelligenceSnapshot)

struct TranslationIntelligenceSnapshot
{
    GameContextSnapshot gameContext;
    SessionIntelligenceSnapshot session;
    BackgroundIntelligenceSnapshot background;
};
Q_DECLARE_METATYPE(TranslationIntelligenceSnapshot)
