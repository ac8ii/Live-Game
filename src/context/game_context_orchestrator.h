#pragma once

#include <QHash>
#include <QObject>
#include <QThread>
#include <QTimer>

#include "core/product_preferences.h"
#include "context/background_intelligence_service.h"
#include "context/game_detector.h"
#include "context/intelligence_context.h"
#include "context/game_profile_manager.h"
#include "context/game_registry.h"
#include "context/runtime_term_memory.h"

class GameContextOrchestrator final : public QObject
{
    Q_OBJECT

public:
    explicit GameContextOrchestrator(QObject *parent = nullptr);
    ~GameContextOrchestrator() override;

    bool initialize(const QString &registryPath, QString *errorMessage = nullptr);
    void setSecondaryApiKey(const QString &apiKey);
    void setProductPolicy(const ProductBehaviorPolicy &policy);
    void start();
    void stop();
    void resetSession();
    void observeSourceText(const QString &gameId,
                           const QString &gameDisplayName,
                           const QString &sourceText,
                           const QStringList &protectedTerms,
                           const QStringList &allowedLatinTerms);
    void observeRefinementCandidate(const QString &gameId,
                                    const QString &gameDisplayName,
                                    const QString &sourceText,
                                    const QString &candidateText,
                                    const QStringList &protectedTerms,
                                    const QStringList &preserveTerms,
                                    const QStringList &allowedLatinTerms);
    QString buildRefinementContextHint(const QString &gameId,
                                       const QString &gameDisplayName,
                                       const QString &sourceText,
                                       const QString &candidateText,
                                       const QStringList &protectedTerms,
                                       const QStringList &preserveTerms,
                                       const QStringList &allowedLatinTerms);

    QString activeGameId() const;
    QString activeGameDisplayName() const;
    QString foregroundProcessName() const;
    QString foregroundExecutablePath() const;
    QString foregroundWindowTitle() const;
    quint32 foregroundProcessId() const;
    bool hasActiveProfile() const;
    QStringList protectedTerms() const;
    QStringList preserveTerms() const;
    QStringList allowedLatinTerms() const;
    QString contextSource() const;
    GameContextSnapshot snapshot() const;

signals:
    void activeContextChanged(const GameContextSnapshot &snapshot);

private slots:
    void refreshActiveGame();
    void onIdentifyGameResolved(const IdentifyGameAiResult &result);
    void onUnknownTermClassified(const UnknownTermClassificationResult &result);
    void onAmbiguityResolved(const ResolveAmbiguityResult &result);
    void onContextualRefineHintReady(const ContextualRefineHintResult &result);

private:
    QString nextTaskId(const QString &prefix);
    void pruneAiMetadataCaches();
    void maybeObserveUnknownTerms(const QString &gameId,
                                  const QString &gameDisplayName,
                                  const QString &sourceText,
                                  const QStringList &protectedTerms,
                                  const QStringList &allowedLatinTerms);
    void maybeRequestAmbiguityResolution(const QString &gameId,
                                         const QString &gameDisplayName,
                                         const QString &sourceText,
                                         const QString &candidateText,
                                         const QStringList &protectedTerms,
                                         const QStringList &allowedLatinTerms);
    void maybeRequestContextualRefineHint(const QString &gameId,
                                          const QString &gameDisplayName,
                                          const QString &sourceText,
                                          const QString &candidateText,
                                          const QStringList &protectedTerms,
                                          const QStringList &preserveTerms,
                                          const QStringList &allowedLatinTerms);
    void absorbAiTerms(const QString &gameId,
                       const QStringList &protectedTerms,
                       const QStringList &preserveTerms,
                       const QStringList &allowedLatinTerms,
                       double confidence);
    QString detectionSignatureKey(const GameDetectionResult &detection) const;
    QString ambiguityKey(const QString &gameId, const QString &sourceText, const QString &candidateText) const;
    QString refinementHintKey(const QString &gameId, const QString &sourceText, const QString &candidateText) const;
    QStringList candidateDisplayNames() const;
    QStringList extractUnknownLatinTerms(const QString &gameId,
                                         const QString &sourceText,
                                         const QStringList &protectedTerms,
                                         const QStringList &allowedLatinTerms) const;
    bool shouldAttemptAi() const;
    bool shouldActivateGenericGame(const GameDetectionResult &detection,
                                   const GameRegistryMatch &match) const;
    bool shouldWaitForStableLocalCandidate(const GameDetectionResult &detection,
                                           const GameRegistryMatch &match,
                                           const QString &candidateKey,
                                           const QString &reason);
    void refreshHeldContext(const GameDetectionResult &detection,
                            const GameRegistryMatch &match,
                            const QString &sourceLabel);
    void activateGame(const GameRegistryMatch &match, const QString &sourceLabel);
    void activateGenericGame(const GameDetectionResult &detection);
    bool shouldHoldActiveContext(const GameDetectionResult &detection,
                                 const GameRegistryMatch &match) const;
    void clearActiveGame(const QString &sourceLabel);
    void rebuildActiveSnapshot();
    void handleDetectedGame(const GameDetectionResult &detection);
    bool isCurrentSessionGeneration(quint64 generation) const;

    GameDetector m_detector;
    QThread m_detectionThread;
    QObject *m_detectionWorker = nullptr;
    bool m_detectionInFlight = false;
    bool m_detectionRefreshPending = false;
    quint64 m_detectionRequestGeneration = 0;
    BackgroundIntelligenceService m_backgroundIntelligence;
    GameRegistry m_registry;
    GameProfileManager m_profileManager;
    RuntimeTermMemory m_runtimeMemory;
    QTimer m_refreshTimer;
    QString m_registryPath;
    GameDetectionResult m_lastDetection;
    GameRegistryMatch m_lastMatch;
    GameDetectionResult m_pendingStableDetection;
    GameRegistryMatch m_pendingStableMatch;
    QString m_pendingStableCandidateKey;
    QDateTime m_pendingStableFirstSeenAt;
    GameContextSnapshot m_activeSnapshot;
    QHash<QString, IdentifyGameAiResult> m_aiGameResults;
    QHash<QString, QDateTime> m_aiGameResultInsertedAt;
    QHash<QString, ResolveAmbiguityResult> m_ambiguityResults;
    QHash<QString, QDateTime> m_ambiguityResultInsertedAt;
    QHash<QString, ContextualRefineHintResult> m_refineHintResults;
    QHash<QString, QDateTime> m_refineHintInsertedAt;
    ProductBehaviorPolicy m_productPolicy;
    QDateTime m_lastStrongContextAt;
    quint64 m_sessionGeneration = 0;
    qint64 m_aiTaskCounter = 0;
};


