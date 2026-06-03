#pragma once

#include "character_intelligence/account_snapshot_types.h"
#include "character_intelligence/character_intelligence_provider.h"
#include "character_intelligence/game_context_detector.h"
#include "character_intelligence/livegame_context_state.h"

#include <QObject>
#include <QHash>
#include <QTimer>

#include <optional>

namespace CharacterIntelligence
{

class CharacterIntelligenceService final : public QObject
{
    Q_OBJECT

public:
    explicit CharacterIntelligenceService(QObject *parent = nullptr);
    ~CharacterIntelligenceService() override;

    void setProvider(CharacterIntelligenceProvider *provider);
    void setProviderMode(CharacterIntelligenceProviderMode mode);

    CharacterIntelligenceProviderMode providerMode() const;
    CharacterIntelligenceProviderStatus providerStatus() const;
    QString selectedGameId() const;
    QString selectedCharacterId() const;
    LiveGameContextState currentLiveGameContext() const;

    void refreshGames();
    void refreshLiveGameContext();
    void selectGame(const QString &gameId);
    void selectCharacter(const QString &characterId);
    void importAccountSnapshot(const QString &filePath);
    void requestBuildAnalysis(const QString &characterId,
                              std::optional<AccountSnapshotSummary> accountSnapshot = std::nullopt);

signals:
    void loading(const QString &operation, bool active);
    void gamesLoaded(const QVector<CharacterIntelligence::GameProfile> &games);
    void charactersLoaded(const QString &gameId,
                          const QVector<CharacterIntelligence::CharacterIdentity> &characters);
    void characterLoaded(const CharacterIntelligence::CharacterBuildProfile &profile);
    void buildProfilesLoaded(const QString &characterId,
                             const QVector<CharacterIntelligence::BuildVariant> &builds);
    void accountSnapshotImported(const CharacterIntelligence::SnapshotImportResult &result);
    void analysisReady(const CharacterIntelligence::CharacterAnalysisResult &result);
    void providerStatusChanged(const CharacterIntelligence::CharacterIntelligenceProviderStatus &status);
    void liveGameContextChanged(const CharacterIntelligence::LiveGameContextState &state);
    void error(const QString &operation, const QString &message);

private:
    void connectProvider();
    void clearProvider();
    void setProviderStatus(const CharacterIntelligenceProviderStatus &status);
    void trackRequest(const QString &requestId, const QString &operation);
    void finishRequest(const QString &requestId);
    void runLocalPreviewAnalysis(const CharacterAnalysisRequest &request);
    void scheduleLocalPreviewAnalysis(const CharacterAnalysisRequest &request);
    void setLiveGameContext(const LiveGameContextState &state);
    void applyManualFallbackGame(const QString &gameId);
    void applyManualFallbackCharacter(const CharacterBuildProfile &profile);
    QString gameDisplayNameForId(const QString &gameId) const;
    bool providerHasGame(const QString &gameId) const;

    CharacterIntelligenceProvider *m_provider = nullptr;
    CharacterIntelligenceProviderMode m_providerMode = CharacterIntelligenceProviderMode::Mock;
    CharacterIntelligenceProviderStatus m_providerStatus;
    QString m_selectedGameId;
    QString m_selectedCharacterId;
    QHash<QString, QString> m_requestOperationsById;
    QHash<QString, CharacterBuildProfile> m_profilesByCharacterId;
    QHash<QString, CharacterAnalysisRequest> m_pendingAnalysisRequestsByCharacterId;
    QStringList m_knownCharacterIds;
    QVector<GameProfile> m_cachedGames;
    std::optional<AccountSnapshot> m_importedAccountSnapshot;
    SnapshotImportResult m_lastSnapshotImportResult;
    GameContextDetector m_contextDetector;
    LiveGameContextState m_currentLiveGameContext;
    QTimer m_contextRefreshTimer;
    bool m_manualFallbackActive = false;
    bool m_selectingDetectedContext = false;
};

} // namespace CharacterIntelligence
