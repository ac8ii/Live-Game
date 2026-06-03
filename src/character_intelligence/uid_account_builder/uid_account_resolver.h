#pragma once

#include "character_intelligence/uid_account_builder/uid_account_types.h"

#include <QFuture>
#include <QObject>

namespace CharacterIntelligence
{

class UIDAccountResolver : public QObject
{
    Q_OBJECT

public:
    explicit UIDAccountResolver(QObject *parent = nullptr);
    ~UIDAccountResolver() override;

    virtual bool isConfigured() const = 0;
    virtual QList<QString> supportedGameIds() const = 0;
    virtual QFuture<AccountResolveResult> resolveAccount(const AccountResolveRequest &request) = 0;
    virtual QFuture<CharacterBuildEvaluation> evaluateCharacterBuild(const QString &accountId,
                                                                     const QString &characterId) = 0;
    virtual QString resolverNameForDiagnostics() const = 0;
};

} // namespace CharacterIntelligence
