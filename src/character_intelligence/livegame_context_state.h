#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

namespace CharacterIntelligence
{

enum class LiveGameContextStateId
{
    NoGameDetected,
    GameDetected,
    CharacterDetected,
    PartialContext,
    UnsupportedGame
};

enum class LiveGameContextSourceType
{
    ManualFallback,
    WindowContext,
    ProcessContext,
    CloudRegistryContext,
    Unknown
};

struct LiveGameTeamContext
{
    QStringList characterIds;
    QStringList displayNames;

    bool isEmpty() const;
    QString displayText() const;
};

struct LiveGameContextState
{
    QString currentGameId;
    QString currentGameDisplayName;
    QString currentCharacterId;
    QString currentCharacterDisplayName;
    LiveGameTeamContext currentTeam;
    quint32 processId = 0;
    QString executableName;
    QString windowTitle;
    quintptr windowHandle = 0;
    double detectionConfidence = 0.0;
    LiveGameContextStateId contextState = LiveGameContextStateId::NoGameDetected;
    LiveGameContextSourceType sourceType = LiveGameContextSourceType::Unknown;
    QString sourceDetail;
    QString detectionSummary;

    bool hasGame() const;
    bool hasCharacter() const;
    bool hasTeam() const;
    bool isSupportedGameContext() const;
};

struct GameContextMatchProfile
{
    QString gameId;
    QString displayName;
    QStringList aliases;
    QStringList executableNames;
    QStringList titleFragments;
    bool supported = true;
};

QString liveGameContextStateIdName(LiveGameContextStateId state);
QString liveGameContextSourceTypeName(LiveGameContextSourceType sourceType);
bool equivalentContextState(const LiveGameContextState &left, const LiveGameContextState &right);

} // namespace CharacterIntelligence

Q_DECLARE_METATYPE(CharacterIntelligence::LiveGameContextStateId)
Q_DECLARE_METATYPE(CharacterIntelligence::LiveGameContextSourceType)
Q_DECLARE_METATYPE(CharacterIntelligence::LiveGameTeamContext)
Q_DECLARE_METATYPE(CharacterIntelligence::LiveGameContextState)
Q_DECLARE_METATYPE(CharacterIntelligence::GameContextMatchProfile)
Q_DECLARE_METATYPE(QVector<CharacterIntelligence::GameContextMatchProfile>)
