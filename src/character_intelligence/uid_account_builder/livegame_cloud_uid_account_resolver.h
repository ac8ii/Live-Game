#pragma once

#include "character_intelligence/uid_account_builder/uid_account_resolver.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QUrl>

namespace CharacterIntelligence
{

struct LiveGameCloudUidAccountResolverConfig
{
    QUrl baseUrl;
    QString bearerToken;
    int timeoutMs = 15000;
    QString configSource;
    bool localDevFallback = false;
};

class LiveGameCloudUidAccountResolver final : public UIDAccountResolver
{
    Q_OBJECT

public:
    explicit LiveGameCloudUidAccountResolver(QObject *parent = nullptr);

    void setConfiguration(const LiveGameCloudUidAccountResolverConfig &config);
    LiveGameCloudUidAccountResolverConfig configuration() const;

    bool isConfigured() const override;
    QList<QString> supportedGameIds() const override;
    QFuture<AccountResolveResult> resolveAccount(const AccountResolveRequest &request) override;
    QFuture<CharacterBuildEvaluation> evaluateCharacterBuild(const QString &accountId,
                                                             const QString &characterId) override;
    QString resolverNameForDiagnostics() const override;

private:
    AccountResolveResult unavailableResolveResult(const AccountResolveRequest &request) const;
    CharacterBuildEvaluation unavailableEvaluationResult(const QString &accountId,
                                                        const QString &characterId) const;
    QNetworkRequest makeRequest(const QString &path) const;
    QJsonObject resolveRequestJson(const AccountResolveRequest &request) const;
    QJsonObject evaluationRequestJson(const QString &accountId, const QString &characterId) const;
    AccountResolveResult parseResolvePayload(const AccountResolveRequest &request,
                                             const QByteArray &payload,
                                             int httpStatus,
                                             bool networkError) const;
    CharacterBuildEvaluation parseEvaluationPayload(const QString &accountId,
                                                    const QString &characterId,
                                                    const QByteArray &payload,
                                                    int httpStatus,
                                                    bool networkError) const;

    LiveGameCloudUidAccountResolverConfig m_config;
    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, ResolvedGameAccount> m_accountsById;
};

} // namespace CharacterIntelligence
