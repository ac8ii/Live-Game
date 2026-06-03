#pragma once

#include "character_intelligence/character_intelligence_provider.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

namespace CharacterIntelligence
{

struct CloudCharacterIntelligenceProviderConfig
{
    QUrl baseUrl;
    QString bearerToken;
    QHash<QString, QString> extraHeaders;
    int timeoutMs = 15000;
    bool enabled = false;
};

struct CloudCharacterIntelligenceEndpointPlan
{
    QString method;
    QString pathTemplate;
    QString operation;
};

class CloudCharacterIntelligenceProvider final : public CharacterIntelligenceProvider
{
    Q_OBJECT

public:
    explicit CloudCharacterIntelligenceProvider(QObject *parent = nullptr);

    void setConfiguration(const CloudCharacterIntelligenceProviderConfig &config);
    CloudCharacterIntelligenceProviderConfig configuration() const;
    CharacterIntelligenceProviderStatus providerStatus() const;

    QString listGames() override;
    QString listCharacters(const QString &gameId) override;
    QString getCharacter(const QString &characterId) override;
    QString getBuildProfiles(const QString &characterId) override;
    QString analyzeCharacterBuild(const CharacterAnalysisRequest &request) override;

    static QString gamesPath();
    static QString charactersPath(const QString &gameId);
    static QString characterPath(const QString &characterId);
    static QString buildsPath(const QString &characterId);
    static QString analysisPath();
    static QVector<CloudCharacterIntelligenceEndpointPlan> endpointPlan();

    static QJsonObject localizedTextToJson(const LocalizedText &text);
    static LocalizedText localizedTextFromJson(const QJsonObject &object);
    static QJsonObject sourceMetadataToJson(const SourceMetadata &source);
    static SourceMetadata sourceMetadataFromJson(const QJsonObject &object);
    static QJsonObject analysisRequestToJson(const CharacterAnalysisRequest &request);
    static CharacterAnalysisResult analysisResultFromJson(const QJsonObject &object);
    static GameProfile gameProfileFromJson(const QJsonObject &object);
    static CharacterIdentity characterIdentityFromJson(const QJsonObject &object);
    static BuildVariant buildVariantFromJson(const QJsonObject &object);

private:
    QString disabledRequest(const QString &operation, const QString &path);
    static QString newRequestId(const QString &operation);

    CloudCharacterIntelligenceProviderConfig m_config;
};

} // namespace CharacterIntelligence
