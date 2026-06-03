#include "character_intelligence/uid_account_builder/livegame_cloud_uid_account_resolver.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPromise>
#include <QDebug>
#include <QSettings>
#include <QTimer>
#include <QUrlQuery>

namespace CharacterIntelligence
{

namespace
{

template <typename T>
QFuture<T> readyFuture(const T &value)
{
    QPromise<T> promise;
    promise.start();
    promise.addResult(value);
    promise.finish();
    return promise.future();
}

QString stringValue(const QJsonObject &object, const QString &key)
{
    return object.value(key).toString().trimmed();
}

std::optional<int> optionalInt(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (value.isDouble())
    {
        return value.toInt();
    }
    const QString text = value.toString().trimmed();
    bool ok = false;
    const int parsed = text.toInt(&ok);
    return ok ? std::optional<int>(parsed) : std::nullopt;
}

QStringList stringList(const QJsonObject &object, const QString &key)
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
    out.removeDuplicates();
    return out;
}

QVariantMap variantMap(const QJsonObject &object)
{
    return object.toVariantMap();
}

AccountVisibilityState visibilityFromString(const QString &value)
{
    const QString key = value.trimmed().toCaseFolded();
    if (key == QStringLiteral("public"))
    {
        return AccountVisibilityState::Public;
    }
    if (key == QStringLiteral("partial"))
    {
        return AccountVisibilityState::Partial;
    }
    if (key == QStringLiteral("private"))
    {
        return AccountVisibilityState::Private;
    }
    if (key == QStringLiteral("not_found") || key == QStringLiteral("notfound"))
    {
        return AccountVisibilityState::NotFound;
    }
    if (key == QStringLiteral("unsupported_game") || key == QStringLiteral("unsupportedgame") || key == QStringLiteral("unsupported"))
    {
        return AccountVisibilityState::UnsupportedGame;
    }
    if (key == QStringLiteral("resolver_unavailable") || key == QStringLiteral("resolverunavailable") || key == QStringLiteral("unavailable"))
    {
        return AccountVisibilityState::ResolverUnavailable;
    }
    if (key == QStringLiteral("rate_limited") || key == QStringLiteral("ratelimited"))
    {
        return AccountVisibilityState::RateLimited;
    }
    if (key == QStringLiteral("error"))
    {
        return AccountVisibilityState::Error;
    }
    return AccountVisibilityState::Unknown;
}

AccountCoverageState coverageFromString(const QString &value, const bool complete)
{
    if (complete)
    {
        return AccountCoverageState::Complete;
    }
    const QString key = value.trimmed().toCaseFolded();
    if (key == QStringLiteral("complete"))
    {
        return AccountCoverageState::Complete;
    }
    if (key == QStringLiteral("partial"))
    {
        return AccountCoverageState::Partial;
    }
    if (key == QStringLiteral("public_showcase") || key == QStringLiteral("publicshowcase") || key == QStringLiteral("showcase") || key == QStringLiteral("public"))
    {
        return AccountCoverageState::PublicShowcase;
    }
    if (key == QStringLiteral("dev_fixture") || key == QStringLiteral("devfixture"))
    {
        return AccountCoverageState::DevFixture;
    }
    return AccountCoverageState::Unknown;
}

bool validBaseUrl(const QUrl &url)
{
    return url.isValid()
        && !url.isEmpty()
        && (url.scheme() == QStringLiteral("https") || url.scheme() == QStringLiteral("http"));
}

QString codeFromRoot(const QJsonObject &root)
{
    const QString direct = stringValue(root, QStringLiteral("code"));
    if (!direct.isEmpty())
    {
        return direct;
    }
    return stringValue(root.value(QStringLiteral("error")).toObject(), QStringLiteral("code"));
}

QString resolverMessageAr(const QString &code,
                          const AccountVisibilityState state,
                          const AccountCoverageState coverage,
                          const bool localDevFallback,
                          const bool transportFailure)
{
    const QString normalizedCode = code.trimmed().toUpper();
    if (transportFailure && localDevFallback)
    {
        return QString::fromUtf8(u8"خدمة جلب الحساب المحلية غير شغالة. شغّل LiveGame Cloud المحلي ثم أعد المحاولة.");
    }
    if (normalizedCode == QStringLiteral("UID_ACCOUNT_PROVIDER_NOT_ENABLED"))
    {
        return QString::fromUtf8(u8"خدمة جلب الحساب موجودة لكن لا يوجد مزود حسابات مفعّل لهذه اللعبة.");
    }
    if (state == AccountVisibilityState::ResolverUnavailable)
    {
        return QString::fromUtf8(u8"خدمة جلب الحساب غير مفعّلة بعد.");
    }
    if ((state == AccountVisibilityState::Public || state == AccountVisibilityState::Partial)
        && coverage != AccountCoverageState::Complete)
    {
        return QString::fromUtf8(u8"تم جلب الشخصيات المعروضة للعامة فقط. البيانات المتاحة غير كاملة، لذلك التقييم تقريبي.");
    }
    return accountVisibilityMessageAr(state);
}

ResolvedStatBlock parseStats(const QJsonObject &object)
{
    ResolvedStatBlock stats;
    const QJsonObject values = object.value(QStringLiteral("values")).isObject()
        ? object.value(QStringLiteral("values")).toObject()
        : object;
    for (auto it = values.constBegin(); it != values.constEnd(); ++it)
    {
        if (it.value().isDouble())
        {
            stats.values.insert(it.key(), it.value().toDouble());
        }
        else if (it.value().isString())
        {
            bool ok = false;
            const double parsed = it.value().toString().toDouble(&ok);
            if (ok)
            {
                stats.values.insert(it.key(), parsed);
            }
            else
            {
                stats.labels.insert(it.key(), it.value().toString());
            }
        }
    }
    stats.metadata = variantMap(object.value(QStringLiteral("metadata")).toObject());
    return stats;
}

QVector<ResolvedEquipmentItem> parseEquipment(const QJsonArray &array)
{
    QVector<ResolvedEquipmentItem> equipment;
    for (const QJsonValue &value : array)
    {
        const QJsonObject object = value.toObject();
        ResolvedEquipmentItem item;
        item.equipmentType = stringValue(object, QStringLiteral("equipmentType"));
        if (item.equipmentType.isEmpty())
        {
            item.equipmentType = QStringLiteral("unknown");
        }
        item.slot = stringValue(object, QStringLiteral("slot"));
        item.name = stringValue(object, QStringLiteral("name"));
        item.level = optionalInt(object, QStringLiteral("level"));
        item.rarity = optionalInt(object, QStringLiteral("rarity"));
        item.mainStat = stringValue(object, QStringLiteral("mainStat"));
        item.subStats = parseStats(object.value(QStringLiteral("subStats")).toObject());
        item.metadata = variantMap(object.value(QStringLiteral("metadata")).toObject());
        equipment.append(item);
    }
    return equipment;
}

std::optional<ResolvedTeamInfo> parseTeamInfo(const QJsonObject &object)
{
    if (object.isEmpty())
    {
        return std::nullopt;
    }
    ResolvedTeamInfo team;
    team.teamId = stringValue(object, QStringLiteral("teamId"));
    team.teammateCharacterIds = stringList(object, QStringLiteral("teammateCharacterIds"));
    team.teammateDisplayNames = stringList(object, QStringLiteral("teammateDisplayNames"));
    team.roleTags = stringList(object, QStringLiteral("roleTags"));
    team.synergyScore = object.value(QStringLiteral("synergyScore")).toDouble(-1.0);
    team.metadata = variantMap(object.value(QStringLiteral("metadata")).toObject());
    return team;
}

ResolverSourceMetadata parseSource(const QJsonObject &object)
{
    ResolverSourceMetadata source;
    source.sourceId = stringValue(object, QStringLiteral("sourceId"));
    source.sourceVersion = stringValue(object, QStringLiteral("sourceVersion"));
    source.schemaVersion = stringValue(object, QStringLiteral("schemaVersion"));
    source.resolvedAtIso = stringValue(object, QStringLiteral("resolvedAtIso"));
    source.expiresAtIso = stringValue(object, QStringLiteral("expiresAtIso"));
    source.ttlSeconds = object.value(QStringLiteral("ttlSeconds")).toInt();
    source.cacheHit = object.value(QStringLiteral("cacheHit")).toBool();
    source.completeAccountCoverage = object.value(QStringLiteral("completeAccountCoverage")).toBool(false);
    source.coverageState = coverageFromString(stringValue(object, QStringLiteral("coverageState")),
                                              source.completeAccountCoverage);
    source.confidence = object.value(QStringLiteral("confidence")).toDouble();
    source.warnings = stringList(object, QStringLiteral("warnings"));
    source.metadata = variantMap(object.value(QStringLiteral("metadata")).toObject());
    return source;
}

ResolvedAccountCharacter parseCharacter(const QJsonObject &object)
{
    ResolvedAccountCharacter character;
    character.characterId = stringValue(object, QStringLiteral("characterId"));
    character.displayName = stringValue(object, QStringLiteral("displayName"));
    character.localizedDisplayName = stringValue(object, QStringLiteral("localizedDisplayName"));
    character.level = optionalInt(object, QStringLiteral("level"));
    character.rarity = optionalInt(object, QStringLiteral("rarity"));
    character.roleTags = stringList(object, QStringLiteral("roleTags"));
    character.elementOrTypeTags = stringList(object, QStringLiteral("elementOrTypeTags"));
    character.stats = parseStats(object.value(QStringLiteral("stats")).toObject());
    character.equipment = parseEquipment(object.value(QStringLiteral("equipment")).toArray());
    character.teamInfo = parseTeamInfo(object.value(QStringLiteral("teamInfo")).toObject());
    character.buildMetadata = variantMap(object.value(QStringLiteral("buildMetadata")).toObject());
    character.confidence = object.value(QStringLiteral("confidence")).toDouble();
    character.warnings = stringList(object, QStringLiteral("warnings"));
    return character;
}

ResolvedGameAccount parseAccount(const QJsonObject &object, const AccountResolveRequest &request)
{
    ResolvedGameAccount account;
    account.accountId = stringValue(object, QStringLiteral("accountId"));
    account.gameId = stringValue(object, QStringLiteral("gameId"));
    account.uid = stringValue(object, QStringLiteral("uid"));
    account.displayName = stringValue(object, QStringLiteral("displayName"));
    account.accountLevel = optionalInt(object, QStringLiteral("accountLevel"));
    account.regionOrServer = stringValue(object, QStringLiteral("regionOrServer"));
    if (account.regionOrServer.isEmpty())
    {
        account.regionOrServer = stringValue(object, QStringLiteral("region"));
    }
    account.visibilityState = visibilityFromString(stringValue(object, QStringLiteral("visibilityState")));
    account.coverageState = coverageFromString(stringValue(object, QStringLiteral("coverageState")),
                                               object.value(QStringLiteral("completeAccountCoverage")).toBool(false));
    if (account.coverageState == AccountCoverageState::Unknown)
    {
        account.coverageState = coverageFromString(stringValue(object, QStringLiteral("coverage")),
                                                   object.value(QStringLiteral("completeAccountCoverage")).toBool(false));
    }
    account.source = parseSource(object.value(QStringLiteral("source")).toObject());
    if (account.source.coverageState != AccountCoverageState::Unknown)
    {
        account.coverageState = account.source.coverageState;
    }
    account.confidence = object.value(QStringLiteral("confidence")).toDouble(account.source.confidence);
    account.warnings = stringList(object, QStringLiteral("warnings"));
    for (const QJsonValue &value : object.value(QStringLiteral("availableCharacters")).toArray())
    {
        ResolvedAccountCharacter character = parseCharacter(value.toObject());
        if (!character.characterId.trimmed().isEmpty() || !displayNameForCharacter(character).trimmed().isEmpty())
        {
            account.availableCharacters.append(character);
        }
    }
    if (account.availableCharacters.isEmpty())
    {
        for (const QJsonValue &value : object.value(QStringLiteral("characters")).toArray())
        {
            ResolvedAccountCharacter character = parseCharacter(value.toObject());
            if (!character.characterId.trimmed().isEmpty() || !displayNameForCharacter(character).trimmed().isEmpty())
            {
                account.availableCharacters.append(character);
            }
        }
    }
    if (account.gameId.isEmpty())
    {
        account.gameId = request.context.gameId;
    }
    if (account.uid.isEmpty())
    {
        account.uid = request.accountUid.uid;
    }
    if (account.accountId.isEmpty() && !account.uid.isEmpty())
    {
        account.accountId = QStringLiteral("%1:%2").arg(account.gameId, account.uid);
    }
    return account;
}

} // namespace

LiveGameCloudUidAccountResolver::LiveGameCloudUidAccountResolver(QObject *parent)
    : UIDAccountResolver(parent)
    , m_network(new QNetworkAccessManager(this))
{
    QSettings settings;
    const QString envBaseUrl = qEnvironmentVariable("LIVEGAME_UID_RESOLVER_BASE_URL").trimmed();
    const QString settingsBaseUrl = settings.value(QStringLiteral("character_intelligence/uid_resolver_base_url")).toString().trimmed();
    QString configuredBaseUrl;
    if (!envBaseUrl.isEmpty())
    {
        configuredBaseUrl = envBaseUrl;
        m_config.configSource = QStringLiteral("environment");
    }
    else if (!settingsBaseUrl.isEmpty())
    {
        configuredBaseUrl = settingsBaseUrl;
        m_config.configSource = QStringLiteral("settings");
    }
#if !defined(QT_NO_DEBUG)
    else
    {
        configuredBaseUrl = QStringLiteral("http://127.0.0.1:3001");
        m_config.configSource = QStringLiteral("debug_local_fallback");
        m_config.localDevFallback = true;
        qInfo().noquote() << QStringLiteral("[UID_RESOLVER_LOCAL_DEV_FALLBACK] baseUrl='%1'").arg(configuredBaseUrl);
    }
#endif
    m_config.baseUrl = QUrl(configuredBaseUrl);
    if (m_config.baseUrl.host().compare(QStringLiteral("127.0.0.1"), Qt::CaseInsensitive) == 0
        || m_config.baseUrl.host().compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0)
    {
        m_config.localDevFallback = true;
    }
    m_config.bearerToken = settings.value(QStringLiteral("character_intelligence/uid_resolver_token")).toString().trimmed();
    m_config.timeoutMs = settings.value(QStringLiteral("character_intelligence/uid_resolver_timeout_ms"), 15000).toInt();
    if (validBaseUrl(m_config.baseUrl))
    {
        qInfo().noquote() << QStringLiteral("[UID_RESOLVER_CONFIG_FOUND] source='%1' baseUrl='%2'")
                                 .arg(m_config.configSource, m_config.baseUrl.toString());
    }
    else
    {
        qWarning().noquote() << QStringLiteral("[UID_RESOLVER_CONFIG_MISSING] source='none'");
    }
}

void LiveGameCloudUidAccountResolver::setConfiguration(const LiveGameCloudUidAccountResolverConfig &config)
{
    m_config = config;
}

LiveGameCloudUidAccountResolverConfig LiveGameCloudUidAccountResolver::configuration() const
{
    return m_config;
}

bool LiveGameCloudUidAccountResolver::isConfigured() const
{
    return validBaseUrl(m_config.baseUrl);
}

QList<QString> LiveGameCloudUidAccountResolver::supportedGameIds() const
{
    QSettings settings;
    const QStringList configured = settings.value(QStringLiteral("character_intelligence/uid_supported_game_ids")).toStringList();
    QList<QString> ids;
    for (const QString &gameId : configured)
    {
        if (!gameId.trimmed().isEmpty())
        {
            ids.append(gameId.trimmed());
        }
    }
    return ids;
}

QFuture<AccountResolveResult> LiveGameCloudUidAccountResolver::resolveAccount(const AccountResolveRequest &request)
{
    if (!isConfigured())
    {
        qWarning().noquote() << QStringLiteral("[UID_RESOLVER_CONFIG_MISSING] request='resolve'");
        return readyFuture(unavailableResolveResult(request));
    }

    auto promise = QSharedPointer<QPromise<AccountResolveResult>>::create();
    promise->start();
    qInfo().noquote() << QStringLiteral("[UID_RESOLVER_REQUEST_START] endpoint='resolve' source='%1' gameId='%2'")
                             .arg(m_config.configSource, request.context.gameId);
    QNetworkReply *reply = m_network->post(makeRequest(QStringLiteral("/v1/account-resolver/resolve")),
                                           QJsonDocument(resolveRequestJson(request)).toJson(QJsonDocument::Compact));
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, reply, [reply]() {
        reply->abort();
    });
    timeout->start(qMax(1000, m_config.timeoutMs));

    connect(reply, &QNetworkReply::finished, this, [this, reply, request, promise]() {
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool networkError = reply->error() != QNetworkReply::NoError;
        const QByteArray payload = reply->readAll();
        AccountResolveResult result = parseResolvePayload(request, payload, httpStatus, networkError);
        qInfo().noquote() << QStringLiteral("[%1] endpoint='resolve' httpStatus=%2 visibilityState='%3'")
                                 .arg(networkError ? QStringLiteral("UID_RESOLVER_REQUEST_FAILED") : QStringLiteral("UID_RESOLVER_REQUEST_SUCCESS"),
                                      QString::number(httpStatus),
                                      accountVisibilityStateId(result.visibilityState));
        if (!result.account.accountId.trimmed().isEmpty())
        {
            m_accountsById.insert(result.account.accountId, result.account);
        }
        promise->addResult(result);
        promise->finish();
        reply->deleteLater();
    });
    return promise->future();
}

QFuture<CharacterBuildEvaluation> LiveGameCloudUidAccountResolver::evaluateCharacterBuild(const QString &accountId,
                                                                                          const QString &characterId)
{
    if (!isConfigured())
    {
        qWarning().noquote() << QStringLiteral("[UID_RESOLVER_CONFIG_MISSING] request='evaluate-character'");
        return readyFuture(unavailableEvaluationResult(accountId, characterId));
    }

    auto promise = QSharedPointer<QPromise<CharacterBuildEvaluation>>::create();
    promise->start();
    qInfo().noquote() << QStringLiteral("[UID_RESOLVER_REQUEST_START] endpoint='evaluate-character' accountId='%1' characterId='%2'")
                             .arg(accountId, characterId);
    QNetworkReply *reply = m_network->post(makeRequest(QStringLiteral("/v1/account-resolver/evaluate-character")),
                                           QJsonDocument(evaluationRequestJson(accountId, characterId)).toJson(QJsonDocument::Compact));
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, reply, [reply]() {
        reply->abort();
    });
    timeout->start(qMax(1000, m_config.timeoutMs));

    connect(reply, &QNetworkReply::finished, this, [this, reply, accountId, characterId, promise]() {
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool networkError = reply->error() != QNetworkReply::NoError;
        const QByteArray payload = reply->readAll();
        CharacterBuildEvaluation evaluation = parseEvaluationPayload(accountId, characterId, payload, httpStatus, networkError);
        qInfo().noquote() << QStringLiteral("[%1] endpoint='evaluate-character' httpStatus=%2 success=%3")
                                 .arg(networkError ? QStringLiteral("UID_RESOLVER_REQUEST_FAILED") : QStringLiteral("UID_RESOLVER_REQUEST_SUCCESS"),
                                      QString::number(httpStatus),
                                      evaluation.success ? QStringLiteral("true") : QStringLiteral("false"));
        promise->addResult(evaluation);
        promise->finish();
        reply->deleteLater();
    });
    return promise->future();
}

QString LiveGameCloudUidAccountResolver::resolverNameForDiagnostics() const
{
    return QStringLiteral("livegame_cloud_uid_account_resolver");
}

AccountResolveResult LiveGameCloudUidAccountResolver::unavailableResolveResult(const AccountResolveRequest &request) const
{
    AccountResolveResult result;
    result.success = false;
    result.visibilityState = AccountVisibilityState::ResolverUnavailable;
    result.userMessageAr = QString::fromUtf8(u8"خدمة جلب الحساب غير مفعّلة بعد.");
    result.diagnosticMessage = QStringLiteral("LiveGame Cloud UID resolver base URL is not configured.");
    result.account.gameId = request.context.gameId;
    result.account.uid = request.accountUid.uid;
    result.account.visibilityState = result.visibilityState;
    result.account.coverageState = AccountCoverageState::Unknown;
    result.account.source.sourceId = resolverNameForDiagnostics();
    result.account.source.confidence = 0.0;
    return result;
}

CharacterBuildEvaluation LiveGameCloudUidAccountResolver::unavailableEvaluationResult(const QString &accountId,
                                                                                      const QString &characterId) const
{
    CharacterBuildEvaluation evaluation;
    evaluation.success = false;
    evaluation.accountId = accountId.trimmed();
    evaluation.characterId = characterId.trimmed();
    evaluation.mainIssueAr = QString::fromUtf8(u8"خدمة تقييم البناء غير متاحة حاليًا.");
    evaluation.bestNextActionAr = QString::fromUtf8(u8"حاول لاحقًا عند توفر خدمة LiveGame Cloud.");
    evaluation.warningsAr = {QString::fromUtf8(u8"خدمة جلب الحساب غير متاحة حاليًا.")};
    return evaluation;
}

QNetworkRequest LiveGameCloudUidAccountResolver::makeRequest(const QString &path) const
{
    QUrl url = m_config.baseUrl;
    QString normalizedPath = path;
    if (!normalizedPath.startsWith(QLatin1Char('/')))
    {
        normalizedPath.prepend(QLatin1Char('/'));
    }
    url.setPath(url.path().replace(QRegularExpression(QStringLiteral("/+$")), QString()) + normalizedPath);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    if (!m_config.bearerToken.trimmed().isEmpty())
    {
        request.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_config.bearerToken.trimmed()).toUtf8());
    }
    return request;
}

QJsonObject LiveGameCloudUidAccountResolver::resolveRequestJson(const AccountResolveRequest &request) const
{
    return {
        {QStringLiteral("gameId"), request.context.gameId},
        {QStringLiteral("gameName"), request.context.gameName},
        {QStringLiteral("uid"), request.accountUid.uid},
        {QStringLiteral("regionOrServer"), request.accountUid.regionOrServer},
        {QStringLiteral("preferredLocale"), request.preferredLocale},
    };
}

QJsonObject LiveGameCloudUidAccountResolver::evaluationRequestJson(const QString &accountId, const QString &characterId) const
{
    const ResolvedGameAccount account = m_accountsById.value(accountId.trimmed());
    return {
        {QStringLiteral("gameId"), account.gameId},
        {QStringLiteral("uid"), account.uid},
        {QStringLiteral("accountId"), accountId.trimmed()},
        {QStringLiteral("characterId"), characterId.trimmed()},
    };
}

AccountResolveResult LiveGameCloudUidAccountResolver::parseResolvePayload(const AccountResolveRequest &request,
                                                                          const QByteArray &payload,
                                                                          const int httpStatus,
                                                                          const bool networkError) const
{
    AccountResolveResult result;
    if (networkError || httpStatus == 0)
    {
        result.visibilityState = AccountVisibilityState::ResolverUnavailable;
        result.userMessageAr = resolverMessageAr(QString(), result.visibilityState, AccountCoverageState::Unknown, m_config.localDevFallback, true);
        result.diagnosticMessage = QStringLiteral("Network error while resolving UID.");
        result.account = unavailableResolveResult(request).account;
        return result;
    }
    if (httpStatus == 429)
    {
        result.visibilityState = AccountVisibilityState::RateLimited;
        result.userMessageAr = resolverMessageAr(QString(), result.visibilityState, AccountCoverageState::Unknown, m_config.localDevFallback, false);
        result.account.gameId = request.context.gameId;
        result.account.uid = request.accountUid.uid;
        result.account.visibilityState = result.visibilityState;
        return result;
    }

    const QJsonObject root = QJsonDocument::fromJson(payload).object();
    const QJsonObject accountObject = root.value(QStringLiteral("account")).isObject()
        ? root.value(QStringLiteral("account")).toObject()
        : root;
    result.account = parseAccount(accountObject, request);
    result.visibilityState = result.account.visibilityState;
    if (result.visibilityState == AccountVisibilityState::Unknown)
    {
        result.visibilityState = visibilityFromString(stringValue(root, QStringLiteral("visibilityState")));
        result.account.visibilityState = result.visibilityState;
    }
    if (result.visibilityState == AccountVisibilityState::Unknown)
    {
        result.visibilityState = httpStatus >= 500 ? AccountVisibilityState::Error : AccountVisibilityState::Public;
        result.account.visibilityState = result.visibilityState;
    }
    if (result.account.coverageState != AccountCoverageState::Complete
        && result.visibilityState == AccountVisibilityState::Public
        && !result.account.source.completeAccountCoverage)
    {
        result.account.coverageState = result.account.coverageState == AccountCoverageState::Unknown
            ? AccountCoverageState::PublicShowcase
            : result.account.coverageState;
    }
    result.success = result.visibilityState == AccountVisibilityState::Public
        || result.visibilityState == AccountVisibilityState::Partial;
    const QString responseCode = codeFromRoot(root);
    result.userMessageAr = resolverMessageAr(responseCode, result.visibilityState, result.account.coverageState, m_config.localDevFallback, false);
    if (result.success && result.account.coverageState != AccountCoverageState::Complete)
    {
        result.account.warnings.append(QString::fromUtf8(u8"البيانات المتاحة غير كاملة، لذلك التقييم تقريبي."));
    }
    result.account.warnings.removeDuplicates();
    result.diagnosticMessage = stringValue(root, QStringLiteral("message"));
    qInfo().noquote() << QStringLiteral("[UID_RESOLVER_RESPONSE_PARSED] endpoint='resolve' code='%1' success=%2 characters=%3")
                             .arg(responseCode,
                                  result.success ? QStringLiteral("true") : QStringLiteral("false"),
                                  QString::number(result.account.availableCharacters.size()));
    return result;
}

CharacterBuildEvaluation LiveGameCloudUidAccountResolver::parseEvaluationPayload(const QString &accountId,
                                                                                 const QString &characterId,
                                                                                 const QByteArray &payload,
                                                                                 const int httpStatus,
                                                                                 const bool networkError) const
{
    if (networkError || httpStatus == 0)
    {
        qWarning().noquote() << QStringLiteral("[UID_RESOLVER_REQUEST_FAILED] endpoint='evaluate-character' reason='network_error'");
        return unavailableEvaluationResult(accountId, characterId);
    }
    const QJsonObject root = QJsonDocument::fromJson(payload).object();
    CharacterBuildEvaluation evaluation;
    evaluation.success = root.value(QStringLiteral("success")).toBool(httpStatus >= 200 && httpStatus < 300);
    evaluation.accountId = accountId.trimmed();
    evaluation.characterId = characterId.trimmed();
    evaluation.characterDisplayName = stringValue(root, QStringLiteral("characterDisplayName"));
    evaluation.score.overallScore = root.value(QStringLiteral("overallScore")).toDouble(-1.0);
    evaluation.score.statBalanceScore = root.value(QStringLiteral("statBalanceScore")).toDouble(-1.0);
    evaluation.score.equipmentQualityScore = root.value(QStringLiteral("equipmentQualityScore")).toDouble(-1.0);
    evaluation.score.investmentEfficiencyScore = root.value(QStringLiteral("investmentEfficiencyScore")).toDouble(-1.0);
    evaluation.score.teamFitScore = root.value(QStringLiteral("teamFitScore")).toDouble(-1.0);
    evaluation.readinessAr = stringValue(root, QStringLiteral("readinessAr"));
    evaluation.mainIssueAr = stringValue(root, QStringLiteral("mainIssueAr"));
    if (evaluation.mainIssueAr.isEmpty())
    {
        evaluation.mainIssueAr = stringValue(root, QStringLiteral("mainIssue"));
    }
    evaluation.bestNextActionAr = stringValue(root, QStringLiteral("bestNextActionAr"));
    if (evaluation.bestNextActionAr.isEmpty())
    {
        evaluation.bestNextActionAr = stringValue(root, QStringLiteral("bestNextAction"));
    }
    const QJsonObject recommendedBuild = root.value(QStringLiteral("recommendedBuild")).toObject();
    evaluation.recommendedBuild.titleAr = stringValue(recommendedBuild, QStringLiteral("titleAr"));
    evaluation.recommendedBuild.summaryAr = stringValue(recommendedBuild, QStringLiteral("summaryAr"));
    evaluation.recommendedBuild.statPrioritiesAr = stringList(recommendedBuild, QStringLiteral("statPrioritiesAr"));
    if (evaluation.recommendedBuild.statPrioritiesAr.isEmpty())
    {
        evaluation.recommendedBuild.statPrioritiesAr = stringList(root, QStringLiteral("statPriorities"));
    }
    for (const QJsonValue &value : recommendedBuild.value(QStringLiteral("upgradePriorities")).toArray())
    {
        const QJsonObject object = value.toObject();
        UpgradeRecommendation upgrade;
        upgrade.rank = object.value(QStringLiteral("rank")).toInt();
        upgrade.titleAr = stringValue(object, QStringLiteral("titleAr"));
        upgrade.reasonAr = stringValue(object, QStringLiteral("reasonAr"));
        upgrade.targetId = stringValue(object, QStringLiteral("targetId"));
        if (!upgrade.titleAr.trimmed().isEmpty())
        {
            evaluation.recommendedBuild.upgradePriorities.append(upgrade);
        }
    }
    evaluation.currentStatsAr = stringList(root, QStringLiteral("currentStatsAr"));
    evaluation.currentEquipmentAr = stringList(root, QStringLiteral("currentEquipmentAr"));
    evaluation.warningsAr = stringList(root, QStringLiteral("warningsAr"));
    if (evaluation.warningsAr.isEmpty())
    {
        evaluation.warningsAr = stringList(root, QStringLiteral("warnings"));
    }
    const QJsonObject teamFit = root.value(QStringLiteral("teamFit")).toObject();
    evaluation.teamFit.available = teamFit.value(QStringLiteral("available")).toBool(false);
    evaluation.teamFit.score = teamFit.value(QStringLiteral("score")).toDouble(evaluation.score.teamFitScore);
    evaluation.teamFit.summaryAr = stringValue(teamFit, QStringLiteral("summaryAr"));
    evaluation.teamFit.roleNotesAr = stringList(teamFit, QStringLiteral("roleNotesAr"));
    evaluation.confidence = root.value(QStringLiteral("confidence")).toDouble();
    if (evaluation.mainIssueAr.isEmpty())
    {
        evaluation.mainIssueAr = QString::fromUtf8(u8"لا توجد مشكلة أساسية محددة من البيانات المتاحة.");
    }
    if (evaluation.bestNextActionAr.isEmpty())
    {
        evaluation.bestNextActionAr = QString::fromUtf8(u8"راجع الإحصائيات والمعدات المتاحة قبل التطوير.");
    }
    qInfo().noquote() << QStringLiteral("[UID_RESOLVER_RESPONSE_PARSED] endpoint='evaluate-character' success=%1 characterId='%2'")
                             .arg(evaluation.success ? QStringLiteral("true") : QStringLiteral("false"), evaluation.characterId);
    return evaluation;
}

} // namespace CharacterIntelligence
