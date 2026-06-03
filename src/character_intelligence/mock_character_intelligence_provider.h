#pragma once

#include "character_intelligence/character_intelligence_provider.h"

#include <QHash>

namespace CharacterIntelligence
{

class MockCharacterIntelligenceProvider final : public CharacterIntelligenceProvider
{
    Q_OBJECT

public:
    explicit MockCharacterIntelligenceProvider(QObject *parent = nullptr);

    QString listGames() override;
    QString listCharacters(const QString &gameId) override;
    QString getCharacter(const QString &characterId) override;
    QString getBuildProfiles(const QString &characterId) override;
    QString analyzeCharacterBuild(const CharacterAnalysisRequest &request) override;
    QVector<GameContextMatchProfile> gameContextMatchProfiles() const override;

private:
    void loadMockData();
    void addProfile(const CharacterBuildProfile &profile);
    static QString newRequestId(const QString &operation);

    QHash<QString, GameProfile> m_gamesById;
    QHash<QString, QVector<CharacterIdentity>> m_charactersByGameId;
    QHash<QString, CharacterBuildProfile> m_profilesByCharacterId;
    QVector<GameContextMatchProfile> m_matchProfiles;
};

} // namespace CharacterIntelligence
