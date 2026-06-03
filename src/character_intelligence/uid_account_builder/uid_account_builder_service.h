#pragma once

#include "character_intelligence/game_context_detector.h"
#include "character_intelligence/uid_account_builder/account_character_build_evaluator.h"
#include "character_intelligence/uid_account_builder/livegame_cloud_uid_account_resolver.h"

#include <QObject>
#include <QTimer>

#include <memory>
#include <optional>

namespace CharacterIntelligence
{

class UidAccountBuilderService final : public QObject
{
    Q_OBJECT

public:
    explicit UidAccountBuilderService(QObject *parent = nullptr);
    ~UidAccountBuilderService() override;

    void setResolver(std::unique_ptr<UIDAccountResolver> resolver);
    void setDetectedGameContext(DetectedGameContext context);
    DetectedGameContext currentDetectedGameContext() const;
    bool canResolveUid() const;
    void resolveUid(QString uid);
    std::optional<ResolvedGameAccount> currentAccount() const;
    void selectCharacter(QString characterId);
    void evaluateSelectedCharacter();
    void clearAccount();
    void refreshDetectedGameContext();

signals:
    void contextChanged(const CharacterIntelligence::DetectedGameContext &context);
    void resolveStarted();
    void resolveFinished(const CharacterIntelligence::AccountResolveResult &result);
    void resolveFailed(const QString &messageAr);
    void accountChanged(const CharacterIntelligence::ResolvedGameAccount &account);
    void accountCleared();
    void characterSelected(const CharacterIntelligence::ResolvedAccountCharacter &character);
    void evaluationReady(const CharacterIntelligence::CharacterBuildEvaluation &evaluation);
    void stateChanged(const QString &messageAr);

private:
    DetectedGameContext detectedContextFromLiveGameState(const LiveGameContextState &state) const;
    void updateRetainedContext(const LiveGameContextState &foregroundState);
    DetectedGameContext activeContextFromRetained() const;
    bool retainedContextAlive() const;
    bool processAlive(quint32 processId) const;
    bool executableAlive(const QString &executableName) const;
    bool windowAlive(quintptr windowHandle) const;
    void transitionRetainedState(RetainedGameContextState state, const QString &reason);
    void logRetainedContext(const QString &tag,
                            const QString &reason,
                            RetainedGameContextState previousState,
                            RetainedGameContextState nextState) const;
    std::optional<ResolvedAccountCharacter> characterById(const QString &characterId) const;
    void emitUnavailableEvaluation(const QString &messageAr);

    std::unique_ptr<UIDAccountResolver> m_resolver;
    AccountCharacterBuildEvaluator m_evaluator;
    GameContextDetector m_contextDetector;
    QTimer m_contextRefreshTimer;
    DetectedGameContext m_context;
    RetainedGameContext m_retainedContext;
    std::optional<ResolvedGameAccount> m_account;
    QString m_selectedCharacterId;
    bool m_resolving = false;
    bool m_evaluating = false;
};

} // namespace CharacterIntelligence
