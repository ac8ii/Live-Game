#pragma once

#include "core/dialogue_display_commit_gate.h"

#include <QRect>
#include <QString>
#include <QStringList>

class OverlayHost;
class OverlaySubtitleWidgetShell;

enum class SubtitlePublisherMigrationState
{
    OverlayWindowDefault,
    SubtitleWidgetPreflight,
    SubtitleWidgetCandidateActive,
    FallbackToOverlayWindow,
    RollbackComplete,
    RollbackFailed,
    MigrationBlocked
};

enum class SubtitlePublisherMigrationFailureTrigger
{
    None,
    RenderFailure,
    RenderTimeout,
    DuplicateRisk,
    MutationRisk,
    AppendSuffixMismatch,
    ReplaceTailMismatch,
    ProgressiveOrderViolation,
    TimingDwellMismatch,
    QueueLifecycleMismatch,
    AcceptedNotRenderedRisk
};

struct SubtitlePublisherMigrationRequest
{
    bool envFlagEnabled = false;
    bool configEnabled = false;
    bool productionEnablementRequired = false;
    bool productionEnablementEnvFlagEnabled = false;
    bool productionEnablementConfigEnabled = false;
    bool internalUnlockAvailable = false;
    bool explicitActivationRequested = false;
    bool gateIsAcceptanceBoundary = false;
    bool killSwitchArmed = false;
    bool overlayWindowFallbackAvailable = true;
    bool display2DeferralAccepted = false;
    bool display2ValidationPassed = false;
    bool display2RolloutRestrictionActive = true;
    bool telemetryMetadataOnly = true;
    bool normalSettingsExposure = false;
    bool gamingModeExposure = false;
    bool normalUserExposure = false;
    bool safetyCountersZeroAtStart = true;
    int duplicateProductionRendererCount = 0;
};

struct SubtitlePublisherMigrationPreflightOptions
{
    bool overlayHostInitialized = true;
    bool shellConstructed = true;
    bool shellRegistered = true;
    bool shellInitialized = true;
    bool geometryValid = true;
    bool protectedSubtitleAreaClear = true;
    bool inputPolicySafe = true;
    bool candidateSignatureAvailable = true;
    QRect targetRect = QRect(100, 100, 1280, 720);
    QRect screenRect = QRect(0, 0, 1920, 1080);
    qreal devicePixelRatio = 1.0;
};

struct SubtitlePublisherMigrationSnapshot
{
    SubtitlePublisherMigrationState state = SubtitlePublisherMigrationState::OverlayWindowDefault;
    QString stateName;
    QString reason;
    bool active = false;
    bool promptOrTranslationPathTouched = false;
    int acceptedCandidateCount = 0;
    int widgetRenderCount = 0;
    int fallbackPublishCount = 0;
    int droppedAcceptedCandidateCount = 0;
    int duplicateProductionSubtitleCount = 0;
    int candidateMutationCount = 0;
    int rollbackSuccessCount = 0;
    int rollbackFailureCount = 0;
    int preflightPassCount = 0;
    int preflightFailureCount = 0;
    int blockedActivationCount = 0;
    int visibleWidgetCount = 0;
    int visibleSurfaceCount = 0;
    QStringList transitionTrace;
};

class SubtitlePublisherMigrationController final : public CommittedSubtitlePublisher
{
public:
    SubtitlePublisherMigrationController(OverlayHost *host,
                                         OverlaySubtitleWidgetShell *shell,
                                         CommittedSubtitlePublisher *fallbackPublisher,
                                         QString shellId);

    static bool environmentFlagEnabled();
    static bool internalUnlockAvailableFromEnvironment();
    static bool explicitActivationRequestedFromEnvironment();
    static bool killSwitchArmedFromEnvironment();
    static QString stateName(SubtitlePublisherMigrationState state);

    bool activate(const SubtitlePublisherMigrationRequest &request,
                  const SubtitlePublisherMigrationPreflightOptions &preflight);
    bool updateTargetGeometry(const SubtitlePublisherMigrationPreflightOptions &preflight);
    void disable(const QString &reason);
    void setKillSwitchArmed(bool armed);
    void setFailureTrigger(SubtitlePublisherMigrationFailureTrigger trigger);

    void publishCommittedSubtitle(const DialogueDisplayCandidate &candidate) override;

    SubtitlePublisherMigrationSnapshot snapshot() const;
    bool active() const;
    QString lastReason() const;

private:
    struct RenderResult
    {
        bool rendered = false;
        bool fallbackRequired = false;
        QString reason;
    };

    bool blockActivation(const QString &reason);
    bool runPreflight(const SubtitlePublisherMigrationRequest &request,
                      const SubtitlePublisherMigrationPreflightOptions &preflight);
    bool applySafeGeometry(const SubtitlePublisherMigrationPreflightOptions &preflight,
                           QString *failureReason = nullptr);
    RenderResult renderCandidate(const DialogueDisplayCandidate &candidate);
    void fallbackPublish(const DialogueDisplayCandidate &candidate, const QString &reason);
    void cleanupShell();
    int visibleWidgetCount() const;
    int visibleSurfaceCount() const;
    static QString candidateSignature(const DialogueDisplayCandidate &candidate);
    static QString compactSignature(const DialogueDisplayCandidate &candidate);
    static bool envFlag(const char *name, bool defaultValue = false);
    void logEvent(const QString &eventName, const QString &reason = QString()) const;

    OverlayHost *m_host = nullptr;
    OverlaySubtitleWidgetShell *m_shell = nullptr;
    CommittedSubtitlePublisher *m_fallbackPublisher = nullptr;
    QString m_shellId;
    SubtitlePublisherMigrationState m_state = SubtitlePublisherMigrationState::OverlayWindowDefault;
    SubtitlePublisherMigrationFailureTrigger m_failureTrigger = SubtitlePublisherMigrationFailureTrigger::None;
    QString m_lastReason;
    QStringList m_transitionTrace{QStringLiteral("OverlayWindowDefault")};
    bool m_active = false;
    bool m_killSwitchArmed = false;
    int m_acceptedCandidateCount = 0;
    int m_widgetRenderCount = 0;
    int m_fallbackPublishCount = 0;
    int m_droppedAcceptedCandidateCount = 0;
    int m_duplicateProductionSubtitleCount = 0;
    int m_candidateMutationCount = 0;
    int m_rollbackSuccessCount = 0;
    int m_rollbackFailureCount = 0;
    int m_preflightPassCount = 0;
    int m_preflightFailureCount = 0;
    int m_blockedActivationCount = 0;
};
