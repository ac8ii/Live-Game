#pragma once

#include "character_intelligence/character_intelligence_types.h"
#include "character_intelligence/livegame_context_state.h"

#include <QObject>
#include <QString>

namespace CharacterIntelligence
{

class CharacterIntelligenceProvider : public QObject
{
    Q_OBJECT

public:
    explicit CharacterIntelligenceProvider(QObject *parent = nullptr);
    ~CharacterIntelligenceProvider() override;

    virtual QString listGames() = 0;
    virtual QString listCharacters(const QString &gameId) = 0;
    virtual QString getCharacter(const QString &characterId) = 0;
    virtual QString getBuildProfiles(const QString &characterId) = 0;
    virtual QString analyzeCharacterBuild(const CharacterAnalysisRequest &request) = 0;
    virtual QVector<GameContextMatchProfile> gameContextMatchProfiles() const;

signals:
    void gamesReady(const QString &requestId, const QVector<CharacterIntelligence::GameProfile> &games);
    void charactersReady(const QString &requestId,
                         const QString &gameId,
                         const QVector<CharacterIntelligence::CharacterIdentity> &characters);
    void characterReady(const QString &requestId,
                        const CharacterIntelligence::CharacterBuildProfile &profile);
    void buildProfilesReady(const QString &requestId,
                            const QString &characterId,
                            const QVector<CharacterIntelligence::BuildVariant> &builds);
    void analysisReady(const QString &requestId,
                       const CharacterIntelligence::CharacterAnalysisResult &result);
    void requestFailed(const QString &requestId, const QString &operation, const QString &message);
};

/*
Future cloud provider contract:

Desktop Client
-> CharacterIntelligenceService
-> CloudCharacterIntelligenceProvider
-> LiveGame backend APIs:
   GET  /v1/games
   GET  /v1/games/{gameId}/characters
   GET  /v1/characters/{characterId}
   GET  /v1/characters/{characterId}/builds
   POST /v1/character-analysis

The desktop client must never call model providers directly for this feature.
AI strategy, account analysis, build engines, and meta graphs belong behind
authenticated LiveGame backend APIs.
*/

} // namespace CharacterIntelligence
