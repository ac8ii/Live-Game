#include "character_intelligence/character_intelligence_service.h"

#include "character_intelligence/build_evaluation_engine.h"
#include "character_intelligence/cloud_character_intelligence_provider.h"
#include "character_intelligence/manual_account_importer.h"
#include "character_intelligence/mock_character_intelligence_provider.h"
#include "character_intelligence/upgrade_priority_engine.h"

#include <QMetaType>
#include <QTimer>
#include <QUuid>

namespace CharacterIntelligence
{

namespace
{

QString newLocalRequestId(const QString &operation)
{
    return QStringLiteral("local-%1-%2")
        .arg(operation, QUuid::createUuid().toString(QUuid::WithoutBraces));
}

BuildVariant selectVariant(const CharacterBuildProfile &profile, const CharacterAnalysisRequest &request)
{
    if (profile.variants.isEmpty())
    {
        return {};
    }

    BuildVariant selected = profile.variants.first();
    for (const BuildVariant &candidate : profile.variants)
    {
        if (!request.desiredRoleId.trimmed().isEmpty() && candidate.roleId == request.desiredRoleId.trimmed())
        {
            return candidate;
        }
        if (!request.contentModeId.trimmed().isEmpty() && candidate.contentModeId == request.contentModeId.trimmed())
        {
            selected = candidate;
        }
    }
    return selected;
}

QString healthTier(const double score, const bool accountPersonalized)
{
    const QString prefix = accountPersonalized ? QStringLiteral("account_personalized") : QStringLiteral("generic_preview");
    if (score >= 85.0)
    {
        return QStringLiteral("%1_strong").arg(prefix);
    }
    if (score >= 70.0)
    {
        return QStringLiteral("%1_ready").arg(prefix);
    }
    if (score >= 55.0)
    {
        return QStringLiteral("%1_needs_tuning").arg(prefix);
    }
    return QStringLiteral("%1_at_risk").arg(prefix);
}

QStringList actionIdsFromPlan(const UpgradePriorityPlan &plan)
{
    QStringList actions;
    for (const UpgradePriorityPlanItem &item : plan.items)
    {
        actions.append(QStringLiteral("%1:%2").arg(item.targetTypeId, item.targetId));
    }
    return actions;
}

QStringList warningLines(const BuildEvaluationResult &evaluation)
{
    QStringList warnings;
    warnings.append(evaluation.accountPersonalized
                        ? QStringLiteral("LOCAL_PREVIEW_ENGINE account-personalized preview. Production authority belongs to LiveGame Cloud.")
                        : QStringLiteral("Generic Preview - account scanner not connected yet."));
    warnings.append(QStringLiteral("No OpenAI call or local account scan was used by the desktop client."));
    for (const DetectedBuildIssue &issue : evaluation.detectedIssues)
    {
        warnings.append(QStringLiteral("%1: %2").arg(issue.severityId, issue.summary.display()));
    }
    return warnings;
}

bool snapshotMatchesCharacter(const AccountSnapshot &snapshot, const QString &characterId)
{
    if (snapshot.selectedCharacterId == characterId)
    {
        return true;
    }
    if (snapshot.selectedCharacterId.trimmed().isEmpty())
    {
        for (const OwnedCharacter &character : snapshot.ownedCharacters)
        {
            if (character.characterId == characterId)
            {
                return true;
            }
        }
    }
    return false;
}

LocalizedText explanationForResult(const CharacterBuildProfile &profile,
                                   const BuildVariant &variant,
                                   const BuildEvaluationResult &evaluation,
                                   const UpgradePriorityPlan &plan)
{
    const QString scope = evaluation.accountPersonalized
        ? QStringLiteral("Account-personalized local preview")
        : QStringLiteral("Generic Preview - account scanner not connected yet");
    return localized(QStringLiteral("%1 for %2 using %3. Build health is %4, combat readiness is %5, and the upgrade engine produced %6 ranked steps. This deterministic desktop preview is temporary; the authoritative build engine belongs in LiveGame Cloud.")
                         .arg(scope,
                              profile.identity.displayName.display(),
                              variant.displayName.display(),
                              QString::number(evaluation.buildHealthScore, 'f', 0),
                              QString::number(evaluation.combatReadinessScore, 'f', 0),
                              QString::number(plan.items.size())));
}

} // namespace

CharacterIntelligenceService::CharacterIntelligenceService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QVector<CharacterIntelligence::GameProfile>>("QVector<CharacterIntelligence::GameProfile>");
    qRegisterMetaType<QVector<CharacterIntelligence::CharacterIdentity>>("QVector<CharacterIntelligence::CharacterIdentity>");
    qRegisterMetaType<QVector<CharacterIntelligence::BuildVariant>>("QVector<CharacterIntelligence::BuildVariant>");
    qRegisterMetaType<CharacterIntelligence::CharacterBuildProfile>("CharacterIntelligence::CharacterBuildProfile");
    qRegisterMetaType<CharacterIntelligence::BuildEvaluationResult>("CharacterIntelligence::BuildEvaluationResult");
    qRegisterMetaType<CharacterIntelligence::UpgradePriorityPlan>("CharacterIntelligence::UpgradePriorityPlan");
    qRegisterMetaType<CharacterIntelligence::SnapshotImportResult>("CharacterIntelligence::SnapshotImportResult");
    qRegisterMetaType<CharacterIntelligence::CharacterAnalysisResult>("CharacterIntelligence::CharacterAnalysisResult");
    qRegisterMetaType<CharacterIntelligence::CharacterIntelligenceProviderStatus>("CharacterIntelligence::CharacterIntelligenceProviderStatus");
    qRegisterMetaType<CharacterIntelligence::LiveGameContextState>("CharacterIntelligence::LiveGameContextState");

    QString registryError;
    m_contextDetector.loadRegistry(QStringLiteral(":/games/game_registry.json"), &registryError);
    connect(&m_contextRefreshTimer, &QTimer::timeout, this, &CharacterIntelligenceService::refreshLiveGameContext);
    m_contextRefreshTimer.setInterval(2500);
    m_contextRefreshTimer.start();

    setProviderMode(CharacterIntelligenceProviderMode::Mock);
    refreshLiveGameContext();
}

CharacterIntelligenceService::~CharacterIntelligenceService() = default;

void CharacterIntelligenceService::setProvider(CharacterIntelligenceProvider *provider)
{
    if (provider == nullptr || provider == m_provider)
    {
        return;
    }

    if (m_provider != nullptr)
    {
        m_provider->disconnect(this);
        if (m_provider->parent() == this)
        {
            m_provider->deleteLater();
        }
    }

    m_provider = provider;
    if (m_provider->parent() == nullptr)
    {
        m_provider->setParent(this);
    }
    connectProvider();
    m_contextDetector.setProviderMatchProfiles(m_provider->gameContextMatchProfiles());
}

void CharacterIntelligenceService::setProviderMode(const CharacterIntelligenceProviderMode mode)
{
    m_providerMode = mode;
    if (mode == CharacterIntelligenceProviderMode::Mock)
    {
        setProvider(new MockCharacterIntelligenceProvider(this));
        CharacterIntelligenceProviderStatus status;
        status.mode = CharacterIntelligenceProviderMode::Mock;
        status.modeId = providerModeId(status.mode);
        status.displayName = providerModeDisplayName(status.mode);
        status.configured = true;
        status.contentVersion = QStringLiteral("foundation-mock-v1");
        status.patchVersion = QStringLiteral("mock-provider-inline");
        status.confidence = 0.72;
        status.message = QStringLiteral("Mock Preview is the default data source until registry or cloud mode is explicitly enabled.");
        status.source = mockSource(status.patchVersion, QStringLiteral("mock_character_intelligence_provider"));
        setProviderStatus(status);
        return;
    }

    if (mode == CharacterIntelligenceProviderMode::Cloud)
    {
        auto *cloudProvider = new CloudCharacterIntelligenceProvider(this);
        setProvider(cloudProvider);
        setProviderStatus(cloudProvider->providerStatus());
        emit error(QStringLiteral("setProviderMode"), m_providerStatus.message);
        return;
    }

    clearProvider();
    CharacterIntelligenceProviderStatus status;
    status.mode = CharacterIntelligenceProviderMode::DevelopmentRegistry;
    status.modeId = providerModeId(status.mode);
    status.displayName = providerModeDisplayName(status.mode);
    status.configured = false;
    status.contentVersion = QStringLiteral("development-registry-loader-only");
    status.patchVersion = QStringLiteral("not-runtime-provider");
    status.confidence = 0.0;
    status.message = QStringLiteral("Development Registry provider is not a runtime provider yet. Use the validation probe for admin preview.");
    status.source.sourceType = QStringLiteral("DEVELOPMENT_REGISTRY_LOADER");
    status.source.sourceId = QStringLiteral("development_content_registry_loader");
    status.source.sourceVersion = QStringLiteral("backend-foundation-v1");
    status.source.schemaVersion = QStringLiteral("character-intelligence-registry-v1");
    status.source.patchVersion = status.patchVersion;
    setProviderStatus(status);
    emit error(QStringLiteral("setProviderMode"), status.message);
}

CharacterIntelligenceProviderMode CharacterIntelligenceService::providerMode() const
{
    return m_providerMode;
}

CharacterIntelligenceProviderStatus CharacterIntelligenceService::providerStatus() const
{
    return m_providerStatus;
}

QString CharacterIntelligenceService::selectedGameId() const
{
    return m_selectedGameId;
}

QString CharacterIntelligenceService::selectedCharacterId() const
{
    return m_selectedCharacterId;
}

LiveGameContextState CharacterIntelligenceService::currentLiveGameContext() const
{
    return m_currentLiveGameContext;
}

void CharacterIntelligenceService::refreshGames()
{
    if (m_provider == nullptr)
    {
        emit error(QStringLiteral("refreshGames"), QStringLiteral("Character intelligence provider is unavailable."));
        return;
    }

    const QString requestId = m_provider->listGames();
    trackRequest(requestId, QStringLiteral("refreshGames"));
}

void CharacterIntelligenceService::refreshLiveGameContext()
{
    LiveGameContextState detected = m_contextDetector.detectCurrentContext();

    if (m_manualFallbackActive)
    {
        if (detected.hasGame() && detected.contextState != LiveGameContextStateId::UnsupportedGame)
        {
            m_manualFallbackActive = false;
        }
        else if (m_currentLiveGameContext.sourceType == LiveGameContextSourceType::ManualFallback)
        {
            return;
        }
    }

    setLiveGameContext(detected);
    if (detected.isSupportedGameContext()
        && !detected.currentGameId.trimmed().isEmpty()
        && detected.currentGameId != m_selectedGameId
        && providerHasGame(detected.currentGameId))
    {
        m_selectingDetectedContext = true;
        selectGame(detected.currentGameId);
        m_selectingDetectedContext = false;
    }
}

void CharacterIntelligenceService::selectGame(const QString &gameId)
{
    if (m_provider == nullptr)
    {
        emit error(QStringLiteral("selectGame"), QStringLiteral("Character intelligence provider is unavailable."));
        return;
    }

    m_selectedGameId = gameId.trimmed();
    m_selectedCharacterId.clear();
    if (!m_selectingDetectedContext)
    {
        applyManualFallbackGame(m_selectedGameId);
    }
    const QString requestId = m_provider->listCharacters(m_selectedGameId);
    trackRequest(requestId, QStringLiteral("selectGame"));
}

void CharacterIntelligenceService::selectCharacter(const QString &characterId)
{
    if (m_provider == nullptr)
    {
        emit error(QStringLiteral("selectCharacter"), QStringLiteral("Character intelligence provider is unavailable."));
        return;
    }

    m_selectedCharacterId = characterId.trimmed();
    const QString requestId = m_provider->getCharacter(m_selectedCharacterId);
    trackRequest(requestId, QStringLiteral("selectCharacter"));
}

void CharacterIntelligenceService::importAccountSnapshot(const QString &filePath)
{
    ManualAccountImporter importer;
    SnapshotImportResult result = importer.importFromFile(filePath, m_knownCharacterIds);
    m_lastSnapshotImportResult = result;
    if (result.success)
    {
        m_importedAccountSnapshot = result.snapshot;
    }
    emit accountSnapshotImported(result);
    if (!result.success)
    {
        emit error(QStringLiteral("importAccountSnapshot"),
                   result.errorMessage.trimmed().isEmpty()
                       ? QStringLiteral("Account snapshot import failed.")
                       : result.errorMessage);
    }
}

void CharacterIntelligenceService::requestBuildAnalysis(const QString &characterId,
                                                        std::optional<AccountSnapshotSummary> accountSnapshot)
{
    if (m_provider == nullptr)
    {
        emit error(QStringLiteral("requestBuildAnalysis"), QStringLiteral("Character intelligence provider is unavailable."));
        return;
    }

    CharacterAnalysisRequest request;
    request.requestId = newLocalRequestId(QStringLiteral("analysis"));
    request.characterId = characterId.trimmed();
    request.preferredLocale = QStringLiteral("en");
    request.contentModeId = QStringLiteral("general");
    if (accountSnapshot.has_value())
    {
        request.hasAccountSnapshot = true;
        request.accountSnapshot = accountSnapshot.value();
    }

    if (request.characterId.isEmpty())
    {
        emit error(QStringLiteral("requestBuildAnalysis"), QStringLiteral("No character is selected for build analysis."));
        return;
    }

    trackRequest(request.requestId, QStringLiteral("requestBuildAnalysis"));
    if (m_profilesByCharacterId.contains(request.characterId))
    {
        scheduleLocalPreviewAnalysis(request);
        return;
    }

    m_pendingAnalysisRequestsByCharacterId.insert(request.characterId, request);
    const QString profileRequestId = m_provider->getCharacter(request.characterId);
    trackRequest(profileRequestId, QStringLiteral("requestBuildAnalysis.loadProfile"));
}

void CharacterIntelligenceService::connectProvider()
{
    connect(m_provider,
            &CharacterIntelligenceProvider::gamesReady,
            this,
            [this](const QString &requestId, const QVector<GameProfile> &games) {
                finishRequest(requestId);
                m_cachedGames = games;
                emit gamesLoaded(games);
                if (m_currentLiveGameContext.isSupportedGameContext()
                    && !m_currentLiveGameContext.currentGameId.trimmed().isEmpty()
                    && m_currentLiveGameContext.currentGameId != m_selectedGameId
                    && providerHasGame(m_currentLiveGameContext.currentGameId))
                {
                    m_selectingDetectedContext = true;
                    selectGame(m_currentLiveGameContext.currentGameId);
                    m_selectingDetectedContext = false;
                }
            });
    connect(m_provider,
            &CharacterIntelligenceProvider::charactersReady,
            this,
            [this](const QString &requestId, const QString &gameId, const QVector<CharacterIdentity> &characters) {
                finishRequest(requestId);
                for (const CharacterIdentity &character : characters)
                {
                    if (!character.characterId.trimmed().isEmpty())
                    {
                        m_knownCharacterIds.append(character.characterId);
                    }
                }
                m_knownCharacterIds.removeDuplicates();
                emit charactersLoaded(gameId, characters);
            });
    connect(m_provider,
            &CharacterIntelligenceProvider::characterReady,
            this,
            [this](const QString &requestId, const CharacterBuildProfile &profile) {
                finishRequest(requestId);
                m_profilesByCharacterId.insert(profile.identity.characterId, profile);
                applyManualFallbackCharacter(profile);
                emit characterLoaded(profile);
                emit buildProfilesLoaded(profile.identity.characterId, profile.variants);
                if (m_pendingAnalysisRequestsByCharacterId.contains(profile.identity.characterId))
                {
                    const CharacterAnalysisRequest pending = m_pendingAnalysisRequestsByCharacterId.take(profile.identity.characterId);
                    scheduleLocalPreviewAnalysis(pending);
                }
            });
    connect(m_provider,
            &CharacterIntelligenceProvider::buildProfilesReady,
            this,
            [this](const QString &requestId, const QString &characterId, const QVector<BuildVariant> &builds) {
                finishRequest(requestId);
                emit buildProfilesLoaded(characterId, builds);
            });
    connect(m_provider,
            &CharacterIntelligenceProvider::analysisReady,
            this,
            [this](const QString &requestId, const CharacterAnalysisResult &result) {
                finishRequest(requestId);
                if (!result.success && !result.errorMessage.trimmed().isEmpty())
                {
                    emit error(QStringLiteral("requestBuildAnalysis"), result.errorMessage);
                }
                emit analysisReady(result);
            });
    connect(m_provider,
            &CharacterIntelligenceProvider::requestFailed,
            this,
            [this](const QString &requestId, const QString &operation, const QString &message) {
                finishRequest(requestId);
                emit error(operation, message);
            });
}

void CharacterIntelligenceService::clearProvider()
{
    if (m_provider == nullptr)
    {
        return;
    }
    m_provider->disconnect(this);
    if (m_provider->parent() == this)
    {
        m_provider->deleteLater();
    }
    m_provider = nullptr;
}

void CharacterIntelligenceService::setProviderStatus(const CharacterIntelligenceProviderStatus &status)
{
    m_providerStatus = status;
    emit providerStatusChanged(m_providerStatus);
}

void CharacterIntelligenceService::trackRequest(const QString &requestId, const QString &operation)
{
    if (requestId.trimmed().isEmpty())
    {
        return;
    }
    m_requestOperationsById.insert(requestId, operation);
    emit loading(operation, true);
}

void CharacterIntelligenceService::finishRequest(const QString &requestId)
{
    const QString operation = m_requestOperationsById.take(requestId);
    if (!operation.isEmpty())
    {
        emit loading(operation, false);
    }
}

void CharacterIntelligenceService::scheduleLocalPreviewAnalysis(const CharacterAnalysisRequest &request)
{
    QTimer::singleShot(0, this, [this, request]() {
        runLocalPreviewAnalysis(request);
    });
}

void CharacterIntelligenceService::runLocalPreviewAnalysis(const CharacterAnalysisRequest &request)
{
    CharacterAnalysisResult result;
    result.requestId = request.requestId;

    const auto profileIt = m_profilesByCharacterId.constFind(request.characterId);
    if (profileIt == m_profilesByCharacterId.cend())
    {
        result.success = false;
        result.errorCode = QStringLiteral("profile_unavailable");
        result.errorMessage = QStringLiteral("Character profile is unavailable for local preview analysis: %1").arg(request.characterId);
        result.source.sourceType = QStringLiteral("LOCAL_PREVIEW_ENGINE");
        result.source.sourceId = QStringLiteral("local_preview.analysis.failure");
        result.source.sourceVersion = QStringLiteral("engine-foundation-v1");
        result.source.schemaVersion = QStringLiteral("character-intelligence-engine-v1");
        finishRequest(request.requestId);
        emit error(QStringLiteral("requestBuildAnalysis"), result.errorMessage);
        emit analysisReady(result);
        return;
    }

    CharacterBuildProfile profile = profileIt.value();
    BuildVariant selectedVariant = selectVariant(profile, request);
    if (selectedVariant.variantId.trimmed().isEmpty())
    {
        result.success = false;
        result.errorCode = QStringLiteral("build_variant_unavailable");
        result.errorMessage = QStringLiteral("No build variants are available for character: %1").arg(request.characterId);
        result.character = profile.identity;
        result.combatProfile = profile.combatProfile;
        result.source = profile.source;
        finishRequest(request.requestId);
        emit error(QStringLiteral("requestBuildAnalysis"), result.errorMessage);
        emit analysisReady(result);
        return;
    }

    std::optional<AccountSnapshotSummary> accountSnapshot = std::nullopt;
    std::optional<AccountSnapshot> accountSnapshotDetail = std::nullopt;
    QStringList accountSnapshotWarnings;
    if (request.hasAccountSnapshot)
    {
        accountSnapshot = request.accountSnapshot;
    }
    else if (m_importedAccountSnapshot.has_value())
    {
        const AccountSnapshot &imported = m_importedAccountSnapshot.value();
        if (imported.gameId != profile.identity.gameId)
        {
            accountSnapshotWarnings.append(QStringLiteral("Imported account snapshot gameId '%1' does not match selected game '%2'; using generic preview.")
                                               .arg(imported.gameId, profile.identity.gameId));
        }
        else if (!snapshotMatchesCharacter(imported, request.characterId))
        {
            accountSnapshotWarnings.append(QStringLiteral("Imported account snapshot selected character '%1' does not match '%2'; using generic preview.")
                                               .arg(imported.selectedCharacterId, request.characterId));
        }
        else
        {
            accountSnapshotDetail = imported;
            accountSnapshot = summarizeAccountSnapshot(imported);
        }
    }

    if (accountSnapshot.has_value())
    {
        for (EquipmentRecommendation &equipment : selectedVariant.equipment)
        {
            equipment.accountOwned = accountSnapshot->ownedEquipmentIds.contains(equipment.itemId);
        }
    }

    /*
    Local engine execution is a temporary offline/development preview path.
    Production-authoritative evaluation, account analysis, meta graph decisions,
    and AI explanation payloads belong behind LiveGame Cloud APIs.
    */
    BuildEvaluationEngine evaluationEngine;
    BuildEvaluationInput evaluationInput;
    evaluationInput.profile = profile;
    evaluationInput.selectedVariant = selectedVariant;
    evaluationInput.accountSnapshot = accountSnapshot;
    evaluationInput.accountSnapshotDetail = accountSnapshotDetail;
    evaluationInput.providerStatus = m_providerStatus;
    evaluationInput.preferredLocale = request.preferredLocale;
    const BuildEvaluationResult evaluation = evaluationEngine.evaluate(evaluationInput);

    UpgradePriorityEngine upgradeEngine;
    UpgradePriorityInput upgradeInput;
    upgradeInput.profile = profile;
    upgradeInput.selectedVariant = selectedVariant;
    upgradeInput.evaluation = evaluation;
    upgradeInput.accountSnapshot = accountSnapshot;
    upgradeInput.accountSnapshotDetail = accountSnapshotDetail;
    upgradeInput.providerStatus = m_providerStatus;
    upgradeInput.preferredLocale = request.preferredLocale;
    const UpgradePriorityPlan upgradePlan = upgradeEngine.buildPlan(upgradeInput);

    result.success = evaluation.success;
    result.character = profile.identity;
    result.combatProfile = profile.combatProfile;
    result.recommendedVariant = selectedVariant;
    result.analysisScopeId = evaluation.evaluationScopeId;
    result.accountPersonalized = evaluation.accountPersonalized;
    result.dataVersionUsed = evaluation.dataVersionUsed;
    result.evaluation = evaluation;
    result.upgradePlan = upgradePlan;
    result.buildHealthTierId = healthTier(evaluation.buildHealthScore, evaluation.accountPersonalized);
    result.buildHealthScore = evaluation.buildHealthScore;
    result.confidence = evaluation.confidence;
    result.personalizedActionIds = actionIdsFromPlan(upgradePlan);
    result.warnings = warningLines(evaluation);
    result.warnings.append(accountSnapshotWarnings);
    result.strategicExplanation = explanationForResult(profile, selectedVariant, evaluation, upgradePlan);
    result.source = evaluation.source;

    finishRequest(request.requestId);
    if (!result.success)
    {
        emit error(QStringLiteral("requestBuildAnalysis"), QStringLiteral("Local preview engine could not evaluate the selected build."));
    }
    emit analysisReady(result);
}

void CharacterIntelligenceService::setLiveGameContext(const LiveGameContextState &state)
{
    if (equivalentContextState(m_currentLiveGameContext, state))
    {
        return;
    }

    m_currentLiveGameContext = state;
    emit liveGameContextChanged(m_currentLiveGameContext);
}

void CharacterIntelligenceService::applyManualFallbackGame(const QString &gameId)
{
    if (gameId.trimmed().isEmpty())
    {
        return;
    }

    LiveGameContextState state = m_currentLiveGameContext;
    state.currentGameId = gameId.trimmed();
    state.currentGameDisplayName = gameDisplayNameForId(state.currentGameId);
    state.currentCharacterId.clear();
    state.currentCharacterDisplayName.clear();
    state.currentTeam = {};
    state.contextState = LiveGameContextStateId::PartialContext;
    state.sourceType = LiveGameContextSourceType::ManualFallback;
    state.detectionConfidence = 0.35;
    state.sourceDetail = QStringLiteral("manual_fallback_game");
    state.detectionSummary = QStringLiteral("Manual fallback selected a game from the LiveGame registry.");
    m_manualFallbackActive = true;
    setLiveGameContext(state);
}

void CharacterIntelligenceService::applyManualFallbackCharacter(const CharacterBuildProfile &profile)
{
    if (profile.identity.characterId.trimmed().isEmpty())
    {
        return;
    }

    LiveGameContextState state = m_currentLiveGameContext;
    state.currentGameId = profile.identity.gameId;
    state.currentGameDisplayName = gameDisplayNameForId(profile.identity.gameId);
    state.currentCharacterId = profile.identity.characterId;
    state.currentCharacterDisplayName = profile.identity.displayName.display(QStringLiteral("ar"));
    state.contextState = LiveGameContextStateId::CharacterDetected;
    state.sourceType = LiveGameContextSourceType::ManualFallback;
    state.detectionConfidence = qMax(state.detectionConfidence, 0.45);
    state.sourceDetail = QStringLiteral("manual_fallback_character");
    state.detectionSummary = QStringLiteral("Manual fallback selected a character while automatic character detection is not connected.");
    m_manualFallbackActive = true;
    setLiveGameContext(state);
}

QString CharacterIntelligenceService::gameDisplayNameForId(const QString &gameId) const
{
    for (const GameProfile &game : m_cachedGames)
    {
        if (game.gameId == gameId)
        {
            return game.displayName.display(QStringLiteral("ar"));
        }
    }
    return gameId;
}

bool CharacterIntelligenceService::providerHasGame(const QString &gameId) const
{
    const QString normalizedGameId = gameId.trimmed();
    if (normalizedGameId.isEmpty())
    {
        return false;
    }
    for (const GameProfile &game : m_cachedGames)
    {
        if (game.gameId == normalizedGameId)
        {
            return true;
        }
    }
    return false;
}

} // namespace CharacterIntelligence
