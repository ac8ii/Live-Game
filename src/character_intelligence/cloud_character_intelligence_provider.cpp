#include "character_intelligence/cloud_character_intelligence_provider.h"

#include <QJsonDocument>
#include <QTimer>
#include <QUuid>

namespace CharacterIntelligence
{

namespace
{

QString stringValue(const QJsonObject &object, const QString &key)
{
    return object.value(key).toString().trimmed();
}

QStringList stringListValue(const QJsonObject &object, const QString &key)
{
    QStringList out;
    for (const QJsonValue &value : object.value(key).toArray())
    {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
        {
            out.append(text);
        }
    }
    return out;
}

QHash<QString, QString> stringMapValue(const QJsonObject &object, const QString &key)
{
    QHash<QString, QString> out;
    const QJsonObject map = object.value(key).toObject();
    for (auto it = map.constBegin(); it != map.constEnd(); ++it)
    {
        out.insert(it.key(), it.value().toString());
    }
    return out;
}

QJsonArray stringArray(const QStringList &values)
{
    QJsonArray out;
    for (const QString &value : values)
    {
        out.append(value);
    }
    return out;
}

} // namespace

CloudCharacterIntelligenceProvider::CloudCharacterIntelligenceProvider(QObject *parent)
    : CharacterIntelligenceProvider(parent)
{
}

void CloudCharacterIntelligenceProvider::setConfiguration(const CloudCharacterIntelligenceProviderConfig &config)
{
    m_config = config;
}

CloudCharacterIntelligenceProviderConfig CloudCharacterIntelligenceProvider::configuration() const
{
    return m_config;
}

CharacterIntelligenceProviderStatus CloudCharacterIntelligenceProvider::providerStatus() const
{
    CharacterIntelligenceProviderStatus status;
    status.mode = CharacterIntelligenceProviderMode::Cloud;
    status.modeId = providerModeId(status.mode);
    status.displayName = providerModeDisplayName(status.mode);
    status.configured = m_config.enabled && m_config.baseUrl.isValid() && !m_config.baseUrl.isEmpty();
    status.contentVersion = QStringLiteral("cloud-contract-v1");
    status.patchVersion = QStringLiteral("server-controlled");
    status.confidence = status.configured ? 0.0 : 0.0;
    status.message = status.configured
        ? QStringLiteral("Cloud provider configuration is present, but HTTP execution is intentionally disabled in this foundation build.")
        : QStringLiteral("Cloud provider not configured. Mock provider remains the default runtime source.");
    status.source.sourceType = QStringLiteral("CLOUD_PROVIDER_SKELETON");
    status.source.sourceId = QStringLiteral("cloud_character_intelligence_provider");
    status.source.sourceVersion = QStringLiteral("backend-contract-v1");
    status.source.schemaVersion = QStringLiteral("character-intelligence-contract-v1");
    status.source.patchVersion = status.patchVersion;
    status.source.syncRevision = QStringLiteral("disabled-skeleton");
    status.source.confidence = status.confidence;
    return status;
}

QString CloudCharacterIntelligenceProvider::listGames()
{
    return disabledRequest(QStringLiteral("listGames"), gamesPath());
}

QString CloudCharacterIntelligenceProvider::listCharacters(const QString &gameId)
{
    return disabledRequest(QStringLiteral("listCharacters"), charactersPath(gameId));
}

QString CloudCharacterIntelligenceProvider::getCharacter(const QString &characterId)
{
    return disabledRequest(QStringLiteral("getCharacter"), characterPath(characterId));
}

QString CloudCharacterIntelligenceProvider::getBuildProfiles(const QString &characterId)
{
    return disabledRequest(QStringLiteral("getBuildProfiles"), buildsPath(characterId));
}

QString CloudCharacterIntelligenceProvider::analyzeCharacterBuild(const CharacterAnalysisRequest &request)
{
    Q_UNUSED(request)
    return disabledRequest(QStringLiteral("analyzeCharacterBuild"), analysisPath());
}

QString CloudCharacterIntelligenceProvider::gamesPath()
{
    return QStringLiteral("/v1/games");
}

QString CloudCharacterIntelligenceProvider::charactersPath(const QString &gameId)
{
    return QStringLiteral("/v1/games/%1/characters").arg(QString::fromUtf8(QUrl::toPercentEncoding(gameId.trimmed())));
}

QString CloudCharacterIntelligenceProvider::characterPath(const QString &characterId)
{
    return QStringLiteral("/v1/characters/%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(characterId.trimmed())));
}

QString CloudCharacterIntelligenceProvider::buildsPath(const QString &characterId)
{
    return QStringLiteral("/v1/characters/%1/builds").arg(QString::fromUtf8(QUrl::toPercentEncoding(characterId.trimmed())));
}

QString CloudCharacterIntelligenceProvider::analysisPath()
{
    return QStringLiteral("/v1/character-analysis");
}

QVector<CloudCharacterIntelligenceEndpointPlan> CloudCharacterIntelligenceProvider::endpointPlan()
{
    return {
        {QStringLiteral("GET"), gamesPath(), QStringLiteral("listGames")},
        {QStringLiteral("GET"), QStringLiteral("/v1/games/{gameId}/characters"), QStringLiteral("listCharacters")},
        {QStringLiteral("GET"), QStringLiteral("/v1/characters/{characterId}"), QStringLiteral("getCharacter")},
        {QStringLiteral("GET"), QStringLiteral("/v1/characters/{characterId}/builds"), QStringLiteral("getBuildProfiles")},
        {QStringLiteral("POST"), analysisPath(), QStringLiteral("analyzeCharacterBuild")},
    };
}

QJsonObject CloudCharacterIntelligenceProvider::localizedTextToJson(const LocalizedText &text)
{
    QJsonObject values;
    for (auto it = text.values.constBegin(); it != text.values.constEnd(); ++it)
    {
        values.insert(it.key(), it.value());
    }
    return {
        {QStringLiteral("defaultLocale"), text.defaultLocale},
        {QStringLiteral("values"), values},
    };
}

LocalizedText CloudCharacterIntelligenceProvider::localizedTextFromJson(const QJsonObject &object)
{
    LocalizedText text;
    text.defaultLocale = stringValue(object, QStringLiteral("defaultLocale"));
    if (text.defaultLocale.isEmpty())
    {
        text.defaultLocale = QStringLiteral("en");
    }
    const QJsonObject values = object.value(QStringLiteral("values")).toObject(object);
    for (auto it = values.constBegin(); it != values.constEnd(); ++it)
    {
        if (it.value().isString())
        {
            text.values.insert(it.key(), it.value().toString());
        }
    }
    return text;
}

QJsonObject CloudCharacterIntelligenceProvider::sourceMetadataToJson(const SourceMetadata &source)
{
    return {
        {QStringLiteral("sourceType"), source.sourceType},
        {QStringLiteral("sourceId"), source.sourceId},
        {QStringLiteral("sourceVersion"), source.sourceVersion},
        {QStringLiteral("schemaVersion"), source.schemaVersion},
        {QStringLiteral("patchVersion"), source.patchVersion},
        {QStringLiteral("syncRevision"), source.syncRevision},
        {QStringLiteral("generatedAtIso"), source.generatedAtIso},
        {QStringLiteral("confidence"), source.confidence},
        {QStringLiteral("mockData"), source.mockData},
    };
}

SourceMetadata CloudCharacterIntelligenceProvider::sourceMetadataFromJson(const QJsonObject &object)
{
    SourceMetadata source;
    source.sourceType = stringValue(object, QStringLiteral("sourceType"));
    source.sourceId = stringValue(object, QStringLiteral("sourceId"));
    source.sourceVersion = stringValue(object, QStringLiteral("sourceVersion"));
    source.schemaVersion = stringValue(object, QStringLiteral("schemaVersion"));
    source.patchVersion = stringValue(object, QStringLiteral("patchVersion"));
    source.syncRevision = stringValue(object, QStringLiteral("syncRevision"));
    source.generatedAtIso = stringValue(object, QStringLiteral("generatedAtIso"));
    source.confidence = object.value(QStringLiteral("confidence")).toDouble();
    source.mockData = object.value(QStringLiteral("mockData")).toBool();
    return source;
}

QJsonObject CloudCharacterIntelligenceProvider::analysisRequestToJson(const CharacterAnalysisRequest &request)
{
    QJsonObject account;
    account.insert(QStringLiteral("accountSnapshotId"), request.accountSnapshot.accountSnapshotId);
    account.insert(QStringLiteral("gameId"), request.accountSnapshot.gameId);
    account.insert(QStringLiteral("accountRegionId"), request.accountSnapshot.accountRegionId);
    account.insert(QStringLiteral("accountLevelBandId"), request.accountSnapshot.accountLevelBandId);
    account.insert(QStringLiteral("mockPreview"), request.accountSnapshot.mockPreview);
    account.insert(QStringLiteral("ownedCharacterIds"), stringArray(request.accountSnapshot.ownedCharacterIds));
    account.insert(QStringLiteral("ownedEquipmentIds"), stringArray(request.accountSnapshot.ownedEquipmentIds));
    return {
        {QStringLiteral("requestId"), request.requestId},
        {QStringLiteral("characterId"), request.characterId},
        {QStringLiteral("preferredLocale"), request.preferredLocale},
        {QStringLiteral("desiredRoleId"), request.desiredRoleId},
        {QStringLiteral("contentModeId"), request.contentModeId},
        {QStringLiteral("hasAccountSnapshot"), request.hasAccountSnapshot},
        {QStringLiteral("accountSnapshot"), account},
    };
}

CharacterAnalysisResult CloudCharacterIntelligenceProvider::analysisResultFromJson(const QJsonObject &object)
{
    CharacterAnalysisResult result;
    result.requestId = stringValue(object, QStringLiteral("requestId"));
    result.success = object.value(QStringLiteral("success")).toBool();
    result.errorCode = stringValue(object, QStringLiteral("errorCode"));
    result.errorMessage = stringValue(object, QStringLiteral("errorMessage"));
    result.character = characterIdentityFromJson(object.value(QStringLiteral("character")).toObject());
    result.combatProfile.characterId = result.character.characterId;
    result.combatProfile.gameId = result.character.gameId;
    result.recommendedVariant = buildVariantFromJson(object.value(QStringLiteral("recommendedVariant")).toObject());
    result.buildHealthTierId = stringValue(object, QStringLiteral("buildHealthTierId"));
    result.buildHealthScore = object.value(QStringLiteral("buildHealthScore")).toDouble();
    result.confidence = object.value(QStringLiteral("confidence")).toDouble();
    result.personalizedActionIds = stringListValue(object, QStringLiteral("personalizedActionIds"));
    result.warnings = stringListValue(object, QStringLiteral("warnings"));
    result.strategicExplanation = localizedTextFromJson(object.value(QStringLiteral("strategicExplanation")).toObject());
    result.source = sourceMetadataFromJson(object.value(QStringLiteral("source")).toObject());
    return result;
}

GameProfile CloudCharacterIntelligenceProvider::gameProfileFromJson(const QJsonObject &object)
{
    GameProfile game;
    game.gameId = stringValue(object, QStringLiteral("gameId"));
    game.displayName = localizedTextFromJson(object.value(QStringLiteral("displayName")).toObject());
    game.publisherId = stringValue(object, QStringLiteral("publisherId"));
    game.currentPatchId = stringValue(object, QStringLiteral("currentPatchId"));
    game.supportedLocaleIds = stringListValue(object, QStringLiteral("supportedLocaleIds"));
    game.statSystemIds = stringListValue(object, QStringLiteral("statSystemIds"));
    game.equipmentSystemIds = stringListValue(object, QStringLiteral("equipmentSystemIds"));
    game.roleSystemIds = stringListValue(object, QStringLiteral("roleSystemIds"));
    game.source = sourceMetadataFromJson(object.value(QStringLiteral("source")).toObject());
    return game;
}

CharacterIdentity CloudCharacterIntelligenceProvider::characterIdentityFromJson(const QJsonObject &object)
{
    CharacterIdentity character;
    character.characterId = stringValue(object, QStringLiteral("characterId"));
    character.gameId = stringValue(object, QStringLiteral("gameId"));
    character.displayName = localizedTextFromJson(object.value(QStringLiteral("displayName")).toObject());
    character.aliasIds = stringListValue(object, QStringLiteral("aliasIds"));
    character.roleIds = stringListValue(object, QStringLiteral("roleIds"));
    character.tagIds = stringListValue(object, QStringLiteral("tagIds"));
    character.gameAttributes = stringMapValue(object, QStringLiteral("gameAttributes"));
    character.releasePatchId = stringValue(object, QStringLiteral("releasePatchId"));
    character.source = sourceMetadataFromJson(object.value(QStringLiteral("source")).toObject());
    return character;
}

BuildVariant CloudCharacterIntelligenceProvider::buildVariantFromJson(const QJsonObject &object)
{
    BuildVariant build;
    build.variantId = stringValue(object, QStringLiteral("variantId"));
    build.gameId = stringValue(object, QStringLiteral("gameId"));
    build.characterId = stringValue(object, QStringLiteral("characterId"));
    build.buildSystemId = stringValue(object, QStringLiteral("buildSystemId"));
    build.roleId = stringValue(object, QStringLiteral("roleId"));
    build.contentModeId = stringValue(object, QStringLiteral("contentModeId"));
    build.displayName = localizedTextFromJson(object.value(QStringLiteral("displayName")).toObject());
    build.summary = localizedTextFromJson(object.value(QStringLiteral("summary")).toObject());
    build.warningIds = stringListValue(object, QStringLiteral("warningIds"));
    build.confidence = object.value(QStringLiteral("confidence")).toDouble();
    build.source = sourceMetadataFromJson(object.value(QStringLiteral("source")).toObject());
    return build;
}

QString CloudCharacterIntelligenceProvider::disabledRequest(const QString &operation, const QString &path)
{
    const QString requestId = newRequestId(operation);
    QTimer::singleShot(0, this, [this, requestId, operation, path]() {
        emit requestFailed(requestId,
                           operation,
                           QStringLiteral("Cloud provider not configured or enabled for this foundation build. Endpoint planned: %1 %2")
                               .arg(operation == QStringLiteral("analyzeCharacterBuild") ? QStringLiteral("POST") : QStringLiteral("GET"),
                                    path));
    });
    return requestId;
}

QString CloudCharacterIntelligenceProvider::newRequestId(const QString &operation)
{
    return QStringLiteral("cloud_ci_%1_%2").arg(operation, QUuid::createUuid().toString(QUuid::WithoutBraces));
}

} // namespace CharacterIntelligence
