#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include "context/game_detector.h"

struct GameRegistryEntry
{
    QString gameId;
    QString displayName;
    QString profilePath;
    QStringList aliases;
    QStringList executableNames;
    QStringList titleFragments;

    bool isValid() const;
};

struct GameRegistryMatch
{
    QString gameId;
    QString displayName;
    QString profilePath;
    double confidence = 0.0;
    QString reason;
    bool strongExecutableMatch = false;
    bool genericExecutableMatch = false;
    bool exactTitleMatch = false;
    int titleFragmentMatchCount = 0;
    bool aliasMatch = false;
    bool tokenAliasMatch = false;

    bool isValid() const;
};
Q_DECLARE_METATYPE(GameRegistryMatch)

class GameRegistry final
{
public:
    bool loadFromFile(const QString &path, QString *errorMessage = nullptr);
    bool isEmpty() const;
    const QVector<GameRegistryEntry> &entries() const;
    const GameRegistryEntry *entryForGameId(const QString &gameId) const;
    QStringList knownGameIds() const;
    QVector<GameRegistryMatch> candidateMatches(const GameDetectionResult &detection) const;
    GameRegistryMatch resolve(const GameDetectionResult &detection) const;

private:
    QVector<GameRegistryEntry> m_entries;
};
