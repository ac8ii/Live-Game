#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

class GameProfile final
{
public:
    bool loadFromFile(const QString &path, QString *errorMessage = nullptr);
    bool isValid() const;

    QStringList contextProtectedTerms() const;
    QStringList contextPreserveTerms() const;
    QStringList mergedAllowedLatinTerms() const;

    QString gameId;
    QString displayName;
    QString supportTier = QStringLiteral("unknown");
    QString profileVersion = QStringLiteral("1.0");
    QString profileQualityLabel = QStringLiteral("Game profile");
    QString recommendedMode;
    QString gameCategory;
    QStringList aliases;
    QStringList executableNames;
    QStringList titleFragments;
    QStringList properNouns;
    QStringList characterNames;
    QStringList locations;
    QStringList factions;
    QStringList bossNames;
    QStringList items;
    QStringList skills;
    QStringList abilities;
    QStringList preserveTerms;
    QStringList allowedLatinTerms;
    QStringList abbreviations;
    QStringList arabicPreferences;
    QStringList doNotTranslateTerms;
    QHash<QString, QString> speakerAliases;
};
