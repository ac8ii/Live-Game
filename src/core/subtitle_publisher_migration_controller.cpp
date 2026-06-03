#include "core/subtitle_publisher_migration_controller.h"

#include "core/pipeline_diagnostics.h"
#include "ui/overlay_host/overlay_host.h"
#include "ui/overlay_host/overlay_subtitle_widget_shell.h"
#include "ui/overlay_host/subtitle_migration_geometry_policy.h"

#include <QCryptographicHash>
#include <QJsonObject>
#include <QStringList>
#include <utility>

namespace
{

QString boolText(const bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

} // namespace

SubtitlePublisherMigrationController::SubtitlePublisherMigrationController(OverlayHost *host,
                                                                           OverlaySubtitleWidgetShell *shell,
                                                                           CommittedSubtitlePublisher *fallbackPublisher,
                                                                           QString shellId)
    : m_host(host)
    , m_shell(shell)
    , m_fallbackPublisher(fallbackPublisher)
    , m_shellId(std::move(shellId))
{
}

bool SubtitlePublisherMigrationController::environmentFlagEnabled()
{
    return envFlag("LIVEGAME_ENABLE_SUBTITLE_WIDGET_PUBLISHER");
}

bool SubtitlePublisherMigrationController::internalUnlockAvailableFromEnvironment()
{
    return envFlag("LIVEGAME_INTERNAL_SUBTITLE_MIGRATION_EXPERIMENT");
}

bool SubtitlePublisherMigrationController::explicitActivationRequestedFromEnvironment()
{
    return envFlag("LIVEGAME_INTERNAL_SUBTITLE_MIGRATION_ACTIVATE");
}

bool SubtitlePublisherMigrationController::killSwitchArmedFromEnvironment()
{
    return !envFlag("LIVEGAME_INTERNAL_SUBTITLE_MIGRATION_KILL_SWITCH_OFF");
}

QString SubtitlePublisherMigrationController::stateName(const SubtitlePublisherMigrationState state)
{
    switch (state)
    {
    case SubtitlePublisherMigrationState::OverlayWindowDefault:
        return QStringLiteral("OverlayWindowDefault");
    case SubtitlePublisherMigrationState::SubtitleWidgetPreflight:
        return QStringLiteral("SubtitleWidgetPreflight");
    case SubtitlePublisherMigrationState::SubtitleWidgetCandidateActive:
        return QStringLiteral("SubtitleWidgetCandidateActive");
    case SubtitlePublisherMigrationState::FallbackToOverlayWindow:
        return QStringLiteral("FallbackToOverlayWindow");
    case SubtitlePublisherMigrationState::RollbackComplete:
        return QStringLiteral("RollbackComplete");
    case SubtitlePublisherMigrationState::RollbackFailed:
        return QStringLiteral("RollbackFailed");
    case SubtitlePublisherMigrationState::MigrationBlocked:
        return QStringLiteral("MigrationBlocked");
    }
    return QStringLiteral("Unknown");
}

bool SubtitlePublisherMigrationController::activate(const SubtitlePublisherMigrationRequest &request,
                                                    const SubtitlePublisherMigrationPreflightOptions &preflight)
{
    if (request.productionEnablementRequired)
    {
        m_state = SubtitlePublisherMigrationState::SubtitleWidgetPreflight;
        m_transitionTrace.append(QStringLiteral("OverlayWindowDefault->SubtitleWidgetPreflight:production_enablement"));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_GATE_DEFAULT_OFF"),
                 boolText(!request.productionEnablementEnvFlagEnabled && !request.productionEnablementConfigEnabled));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_ENV"),
                 boolText(request.productionEnablementEnvFlagEnabled));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_CONFIG"),
                 boolText(request.productionEnablementConfigEnabled));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_KILL_SWITCH"),
                 boolText(request.killSwitchArmed));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_REQUIRES_OVERLAYWINDOW_FALLBACK"),
                 boolText(request.overlayWindowFallbackAvailable && m_fallbackPublisher != nullptr));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_BLOCKS_WITHOUT_PREFLIGHT"),
                 boolText(!preflight.geometryValid || !preflight.overlayHostInitialized || !preflight.shellInitialized));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_DISPLAY2_DEFERRAL_GUARD_ACTIVE"),
                 request.display2RolloutRestrictionActive ? QStringLiteral("display2_status=deferred;display2_validation_passed=false;display2_rollout_restriction_active=true")
                                                          : QStringLiteral("display2_rollout_restriction_active=false"));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_DISPLAY2_NOT_CLAIMED_VALIDATED"),
                 boolText(!request.display2ValidationPassed));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_NO_SETTINGS_EXPOSURE"),
                 boolText(!request.normalSettingsExposure));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_NO_GAMING_MODE_EXPOSURE"),
                 boolText(!request.gamingModeExposure));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_NO_NORMAL_USER_EXPOSURE"),
                 boolText(!request.normalUserExposure));
        logEvent(QStringLiteral("SUBTITLE_PRODUCTION_ENABLEMENT_DEFAULT_PATH_OVERLAYWINDOW"),
                 QStringLiteral("OverlayWindow"));

        if (!request.productionEnablementEnvFlagEnabled)
        {
            return blockActivation(QStringLiteral("production_enablement_env_disabled"));
        }
        if (!request.productionEnablementConfigEnabled)
        {
            return blockActivation(QStringLiteral("production_enablement_config_disabled"));
        }
        if (!request.overlayWindowFallbackAvailable || m_fallbackPublisher == nullptr)
        {
            return blockActivation(QStringLiteral("missing_overlaywindow_fallback"));
        }
        if (!request.killSwitchArmed)
        {
            return blockActivation(QStringLiteral("kill_switch_not_armed"));
        }
        if (!request.display2DeferralAccepted || !request.display2RolloutRestrictionActive || request.display2ValidationPassed)
        {
            return blockActivation(QStringLiteral("display2_follow_up_guard_not_acknowledged"));
        }
        if (!request.telemetryMetadataOnly)
        {
            return blockActivation(QStringLiteral("telemetry_metadata_only_not_confirmed"));
        }
        if (request.normalSettingsExposure || request.gamingModeExposure || request.normalUserExposure)
        {
            return blockActivation(QStringLiteral("normal_user_exposure_detected"));
        }
        if (!request.safetyCountersZeroAtStart)
        {
            return blockActivation(QStringLiteral("safety_counters_not_zero_at_start"));
        }
    }

    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_FLAG_DEFAULT_OFF"),
             boolText(!request.envFlagEnabled));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_CONFIG_DEFAULT_OFF"),
             boolText(!request.configEnabled));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_REQUIRES_INTERNAL_UNLOCK"),
             boolText(request.internalUnlockAvailable));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_REQUIRES_EXPLICIT_ACTIVATION"),
             boolText(request.explicitActivationRequested));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_NORMAL_USER_ENTRYPOINT_BLOCKED"),
             QStringLiteral("true"));

    if (!request.envFlagEnabled)
    {
        m_state = SubtitlePublisherMigrationState::OverlayWindowDefault;
        m_active = false;
        m_lastReason = QStringLiteral("env_flag_disabled");
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_DEFAULT_OVERLAYWINDOW_PUBLISHER"), m_lastReason);
        return false;
    }
    if (!request.configEnabled)
    {
        m_state = SubtitlePublisherMigrationState::OverlayWindowDefault;
        m_active = false;
        m_lastReason = QStringLiteral("config_disabled");
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_DEFAULT_OVERLAYWINDOW_PUBLISHER"), m_lastReason);
        return false;
    }
    if (!request.internalUnlockAvailable)
    {
        m_state = SubtitlePublisherMigrationState::OverlayWindowDefault;
        m_active = false;
        m_lastReason = QStringLiteral("internal_unlock_absent");
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_NO_ACTIVATION_WHEN_LOCKED"), m_lastReason);
        return false;
    }
    if (!request.explicitActivationRequested)
    {
        m_state = SubtitlePublisherMigrationState::OverlayWindowDefault;
        m_active = false;
        m_lastReason = QStringLiteral("explicit_activation_absent");
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_READY_INACTIVE"), m_lastReason);
        return false;
    }

    return runPreflight(request, preflight);
}

bool SubtitlePublisherMigrationController::updateTargetGeometry(const SubtitlePublisherMigrationPreflightOptions &preflight)
{
    if (!m_active || m_host == nullptr || m_shell == nullptr)
    {
        return false;
    }

    QString failureReason;
    if (!applySafeGeometry(preflight, &failureReason))
    {
        cleanupShell();
        m_active = false;
        m_killSwitchArmed = false;
        m_state = SubtitlePublisherMigrationState::FallbackToOverlayWindow;
        m_lastReason = failureReason.trimmed().isEmpty()
            ? QStringLiteral("subtitle_widget_geometry_refresh_failed")
            : failureReason.trimmed();
        m_transitionTrace.append(QStringLiteral("SubtitleWidgetCandidateActive->FallbackToOverlayWindow:%1")
                                     .arg(m_lastReason));
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_GEOMETRY_REFRESH_FALLBACK"), m_lastReason);
        return false;
    }
    const OverlayLayoutResult layout = m_host->updateWidgetGeometry(m_shellId);
    if (!layout.valid || !m_host->runtimeDiagnostics().visibleShellSubtitleAreaClear)
    {
        cleanupShell();
        m_active = false;
        m_killSwitchArmed = false;
        m_state = SubtitlePublisherMigrationState::FallbackToOverlayWindow;
        m_lastReason = QStringLiteral("protected_subtitle_area_overlap_after_refresh");
        m_transitionTrace.append(QStringLiteral("SubtitleWidgetCandidateActive->FallbackToOverlayWindow:%1")
                                     .arg(m_lastReason));
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_GEOMETRY_REFRESH_FALLBACK"), m_lastReason);
        return false;
    }

    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_GEOMETRY_REFRESH_SAFE"),
             QStringLiteral("protected_area_clear"));
    return true;
}

void SubtitlePublisherMigrationController::disable(const QString &reason)
{
    cleanupShell();
    m_active = false;
    m_killSwitchArmed = false;
    m_lastReason = reason.trimmed().isEmpty() ? QStringLiteral("disabled") : reason.trimmed();
    m_state = SubtitlePublisherMigrationState::RollbackComplete;
    m_transitionTrace.append(QStringLiteral("Disable->RollbackComplete:%1").arg(m_lastReason));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_OVERLAYWINDOW_RESTORED_AFTER_DISABLE"), m_lastReason);
}

void SubtitlePublisherMigrationController::setKillSwitchArmed(const bool armed)
{
    m_killSwitchArmed = armed;
}

void SubtitlePublisherMigrationController::setFailureTrigger(const SubtitlePublisherMigrationFailureTrigger trigger)
{
    m_failureTrigger = trigger;
}

void SubtitlePublisherMigrationController::publishCommittedSubtitle(const DialogueDisplayCandidate &candidate)
{
    ++m_acceptedCandidateCount;
    const QString beforeSignature = candidateSignature(candidate);
    bool widgetOutcome = false;
    bool fallbackOutcome = false;

    if (!m_active || !m_killSwitchArmed)
    {
        fallbackPublish(candidate, m_killSwitchArmed ? QStringLiteral("experiment_inactive") : QStringLiteral("kill_switch_off"));
        fallbackOutcome = true;
    }
    else if (m_state != SubtitlePublisherMigrationState::SubtitleWidgetCandidateActive)
    {
        fallbackPublish(candidate, QStringLiteral("state_not_candidate_active"));
        fallbackOutcome = true;
    }
    else
    {
        const RenderResult result = renderCandidate(candidate);
        if (result.rendered && !result.fallbackRequired)
        {
            widgetOutcome = true;
            ++m_widgetRenderCount;
        }
        else
        {
            fallbackPublish(candidate,
                            result.reason.trimmed().isEmpty()
                                ? QStringLiteral("subtitle_widget_render_unavailable")
                                : result.reason.trimmed());
            fallbackOutcome = true;
        }
    }

    const QString afterSignature = candidateSignature(candidate);
    if (beforeSignature != afterSignature)
    {
        ++m_candidateMutationCount;
    }
    if (!widgetOutcome && !fallbackOutcome)
    {
        ++m_droppedAcceptedCandidateCount;
    }
    if (widgetOutcome && fallbackOutcome)
    {
        ++m_duplicateProductionSubtitleCount;
    }
}

SubtitlePublisherMigrationSnapshot SubtitlePublisherMigrationController::snapshot() const
{
    SubtitlePublisherMigrationSnapshot snapshot;
    snapshot.state = m_state;
    snapshot.stateName = stateName(m_state);
    snapshot.reason = m_lastReason;
    snapshot.active = m_active;
    snapshot.promptOrTranslationPathTouched = false;
    snapshot.acceptedCandidateCount = m_acceptedCandidateCount;
    snapshot.widgetRenderCount = m_widgetRenderCount;
    snapshot.fallbackPublishCount = m_fallbackPublishCount;
    snapshot.droppedAcceptedCandidateCount = m_droppedAcceptedCandidateCount;
    snapshot.duplicateProductionSubtitleCount = m_duplicateProductionSubtitleCount;
    snapshot.candidateMutationCount = m_candidateMutationCount;
    snapshot.rollbackSuccessCount = m_rollbackSuccessCount;
    snapshot.rollbackFailureCount = m_rollbackFailureCount;
    snapshot.preflightPassCount = m_preflightPassCount;
    snapshot.preflightFailureCount = m_preflightFailureCount;
    snapshot.blockedActivationCount = m_blockedActivationCount;
    snapshot.visibleWidgetCount = visibleWidgetCount();
    snapshot.visibleSurfaceCount = visibleSurfaceCount();
    snapshot.transitionTrace = m_transitionTrace;
    return snapshot;
}

bool SubtitlePublisherMigrationController::active() const
{
    return m_active;
}

QString SubtitlePublisherMigrationController::lastReason() const
{
    return m_lastReason;
}

bool SubtitlePublisherMigrationController::blockActivation(const QString &reason)
{
    cleanupShell();
    m_active = false;
    m_killSwitchArmed = false;
    m_state = SubtitlePublisherMigrationState::MigrationBlocked;
    m_lastReason = reason;
    ++m_preflightFailureCount;
    ++m_blockedActivationCount;
    m_transitionTrace.append(QStringLiteral("SubtitleWidgetPreflight->MigrationBlocked:%1").arg(reason));
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_PREFLIGHT_FAILURE_BLOCKED"), reason);
    return false;
}

bool SubtitlePublisherMigrationController::runPreflight(const SubtitlePublisherMigrationRequest &request,
                                                        const SubtitlePublisherMigrationPreflightOptions &preflight)
{
    m_state = SubtitlePublisherMigrationState::SubtitleWidgetPreflight;
    m_transitionTrace.append(QStringLiteral("OverlayWindowDefault->SubtitleWidgetPreflight"));

    if (m_fallbackPublisher == nullptr)
    {
        return blockActivation(QStringLiteral("missing_overlaywindow_fallback"));
    }
    if (request.productionEnablementRequired && !request.overlayWindowFallbackAvailable)
    {
        return blockActivation(QStringLiteral("missing_overlaywindow_fallback"));
    }
    if (!request.gateIsAcceptanceBoundary)
    {
        return blockActivation(QStringLiteral("commit_gate_not_acceptance_boundary"));
    }
    if (m_host == nullptr || !preflight.overlayHostInitialized)
    {
        return blockActivation(QStringLiteral("overlay_host_unavailable"));
    }
    if (!m_host->isInitialized() && !m_host->initialize())
    {
        return blockActivation(QStringLiteral("overlay_host_initialization_failed"));
    }
    if (m_shell == nullptr || !preflight.shellConstructed)
    {
        return blockActivation(QStringLiteral("subtitle_widget_shell_missing"));
    }
    if (!preflight.shellRegistered)
    {
        return blockActivation(QStringLiteral("subtitle_widget_shell_registration_blocked"));
    }

    QString safeGeometryFailure;
    if (!applySafeGeometry(preflight, &safeGeometryFailure))
    {
        return blockActivation(safeGeometryFailure.trimmed().isEmpty()
                                   ? QStringLiteral("subtitle_widget_safe_geometry_unavailable")
                                   : safeGeometryFailure.trimmed());
    }
    const OverlayWidgetRegistrationResult registration = m_host->registerDiagnosticSubtitleShell(m_shell);
    if (registration != OverlayWidgetRegistrationResult::Registered)
    {
        return blockActivation(QStringLiteral("subtitle_widget_shell_registration_failed"));
    }
    if (!preflight.shellInitialized || !m_host->initializeRegisteredWidgets())
    {
        return blockActivation(QStringLiteral("subtitle_widget_shell_initialization_failed"));
    }
    const OverlayLayoutResult layout = m_host->updateWidgetGeometry(m_shellId);
    if (!layout.valid)
    {
        return blockActivation(QStringLiteral("subtitle_widget_layout_invalid"));
    }
    if (!m_host->runtimeDiagnostics().visibleShellSubtitleAreaClear)
    {
        return blockActivation(QStringLiteral("protected_subtitle_area_overlap"));
    }
    if (!preflight.protectedSubtitleAreaClear)
    {
        return blockActivation(QStringLiteral("protected_subtitle_area_not_clear"));
    }
    if (!preflight.inputPolicySafe
        || !m_shell->inputTransparent()
        || !m_shell->noFocusPolicy()
        || !m_shell->nonInteractivePolicy())
    {
        return blockActivation(QStringLiteral("unsafe_input_policy"));
    }
    if (request.duplicateProductionRendererCount != 0)
    {
        return blockActivation(QStringLiteral("duplicate_production_renderer_detected"));
    }
    if (!preflight.candidateSignatureAvailable
        || compactSignature(DialogueDisplayCandidate{}).isEmpty())
    {
        return blockActivation(QStringLiteral("candidate_signature_unavailable"));
    }
    if (!request.killSwitchArmed)
    {
        return blockActivation(QStringLiteral("kill_switch_not_armed"));
    }

    m_killSwitchArmed = true;
    m_active = true;
    m_state = SubtitlePublisherMigrationState::SubtitleWidgetCandidateActive;
    m_lastReason = QStringLiteral("active_internal_experiment");
    ++m_preflightPassCount;
    m_transitionTrace.append(QStringLiteral("SubtitleWidgetPreflight->SubtitleWidgetCandidateActive"));
    m_host->showDiagnosticSubtitleShell(m_shellId);
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_PREFLIGHT_PASS"), m_lastReason);
    logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_CONTROLLER_INSTALLED_INTERNAL_ONLY"), m_lastReason);
    return true;
}

bool SubtitlePublisherMigrationController::applySafeGeometry(
    const SubtitlePublisherMigrationPreflightOptions &preflight,
    QString *failureReason)
{
    if (failureReason != nullptr)
    {
        failureReason->clear();
    }
    if (m_host == nullptr || m_shell == nullptr)
    {
        if (failureReason != nullptr) *failureReason = QStringLiteral("subtitle_widget_path_unavailable");
        return false;
    }
    if (!preflight.geometryValid || !preflight.targetRect.isValid() || preflight.targetRect.isEmpty()
        || !preflight.screenRect.isValid() || preflight.screenRect.isEmpty())
    {
        if (failureReason != nullptr) *failureReason = QStringLiteral("invalid_geometry");
        return false;
    }

    SubtitleMigrationGeometryPolicyRequest policyRequest;
    policyRequest.targetRect = preflight.targetRect;
    policyRequest.screenRect = preflight.screenRect;
    policyRequest.preferredSize = QSize(560, 120);
    policyRequest.margins = QMargins(32, 32, 32, 32);
    policyRequest.devicePixelRatio = preflight.devicePixelRatio;

    const SubtitleMigrationGeometryPolicyResult policyResult =
        SubtitleMigrationGeometryPolicy().selectSafeGeometry(policyRequest);
    if (!policyResult.valid)
    {
        if (failureReason != nullptr)
        {
            *failureReason = policyResult.reason.trimmed().isEmpty()
                ? QStringLiteral("subtitle_widget_safe_geometry_unavailable")
                : policyResult.reason.trimmed();
        }
        return false;
    }

    OverlayWidgetGeometryPreference preference = m_shell->geometryPreference();
    preference.anchor = policyResult.anchor;
    preference.preferredSize = policyRequest.preferredSize;
    preference.margins = policyRequest.margins;
    m_host->settingsStore().setGeometryPreference(m_shellId, preference);
    m_host->setTargetGeometry(preflight.targetRect, preflight.screenRect, preflight.devicePixelRatio);
    return true;
}

SubtitlePublisherMigrationController::RenderResult
SubtitlePublisherMigrationController::renderCandidate(const DialogueDisplayCandidate &candidate)
{
    RenderResult result;
    switch (m_failureTrigger)
    {
    case SubtitlePublisherMigrationFailureTrigger::RenderFailure:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("render_failure");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::RenderTimeout:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("render_timeout");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::DuplicateRisk:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("duplicate_production_subtitle_risk");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::MutationRisk:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("candidate_mutation_risk");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::AppendSuffixMismatch:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("append_suffix_mismatch");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::ReplaceTailMismatch:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("replace_tail_mismatch");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::ProgressiveOrderViolation:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("progressive_order_violation");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::TimingDwellMismatch:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("timing_dwell_mismatch");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::QueueLifecycleMismatch:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("queue_hide_clear_mismatch");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::AcceptedNotRenderedRisk:
        result.fallbackRequired = true;
        result.reason = QStringLiteral("accepted_not_rendered_risk");
        return result;
    case SubtitlePublisherMigrationFailureTrigger::None:
        break;
    }

    if (m_host == nullptr || m_shell == nullptr)
    {
        result.fallbackRequired = true;
        result.reason = QStringLiteral("subtitle_widget_path_unavailable");
        return result;
    }

    OverlayStagedCommittedSubtitleCopy copy;
    copy.text = candidate.text;
    copy.sourceText = candidate.sourceText;
    copy.utteranceId = candidate.progressiveUtteranceId;
    copy.revision = static_cast<int>(candidate.progressiveRevision);
    copy.final = candidate.finalPresentation || candidate.progressiveFinal;
    copy.displayDurationMs = 0;
    copy.copiedPatchKind = candidate.progressivePatchKind;
    copy.diagnosticSourceMarker = QStringLiteral("staged_committed_copy");
    copy.copiedFromCommitTimestampMs = 0;
    copy.diagnosticOnly = true;
    copy.immutableCopyOnly = true;

    result.rendered = m_host->deliverDiagnosticShadowSubtitleCopy(m_shellId, copy);
    if (!result.rendered)
    {
        result.fallbackRequired = true;
        result.reason = QStringLiteral("subtitle_widget_render_failed");
    }
    return result;
}

void SubtitlePublisherMigrationController::fallbackPublish(const DialogueDisplayCandidate &candidate,
                                                           const QString &reason)
{
    cleanupShell();
    m_state = SubtitlePublisherMigrationState::FallbackToOverlayWindow;
    m_lastReason = reason;
    m_transitionTrace.append(QStringLiteral("SubtitleWidgetCandidateActive->FallbackToOverlayWindow:%1").arg(reason));
    if (m_fallbackPublisher == nullptr)
    {
        ++m_rollbackFailureCount;
        m_state = SubtitlePublisherMigrationState::RollbackFailed;
        m_transitionTrace.append(QStringLiteral("FallbackToOverlayWindow->RollbackFailed:%1").arg(reason));
        return;
    }

    m_fallbackPublisher->publishCommittedSubtitle(candidate);
    ++m_fallbackPublishCount;
    if (visibleWidgetCount() == 0 && visibleSurfaceCount() == 0)
    {
        ++m_rollbackSuccessCount;
        m_state = SubtitlePublisherMigrationState::RollbackComplete;
        m_transitionTrace.append(QStringLiteral("FallbackToOverlayWindow->RollbackComplete:%1").arg(reason));
        logEvent(QStringLiteral("SUBTITLE_RUNTIME_EXPERIMENT_KILL_SWITCH_FALLBACK"), reason);
    }
    else
    {
        ++m_rollbackFailureCount;
        m_state = SubtitlePublisherMigrationState::RollbackFailed;
        m_transitionTrace.append(QStringLiteral("FallbackToOverlayWindow->RollbackFailed:%1").arg(reason));
    }
    m_active = false;
    m_killSwitchArmed = false;
}

void SubtitlePublisherMigrationController::cleanupShell()
{
    if (m_host == nullptr || m_shellId.trimmed().isEmpty())
    {
        return;
    }
    m_host->clearDiagnosticShadowSubtitleCopy(m_shellId);
    m_host->clearDiagnosticSubtitleShellStagedCopy(m_shellId);
    m_host->hideDiagnosticSubtitleShell(m_shellId);
}

int SubtitlePublisherMigrationController::visibleWidgetCount() const
{
    return m_host != nullptr ? m_host->visibleWidgetCount() : 0;
}

int SubtitlePublisherMigrationController::visibleSurfaceCount() const
{
    return m_host != nullptr ? m_host->visibleHostSurfaceCount() : 0;
}

QString SubtitlePublisherMigrationController::candidateSignature(const DialogueDisplayCandidate &candidate)
{
    return QStringList{
        candidate.text,
        candidate.sourceText,
        candidate.logicalRequestId,
        candidate.subtitleUnitId,
        candidate.revisionId,
        candidate.revisionKind,
        candidate.sourceMaturity,
        candidate.supersedesRevisionId,
        candidate.turnId,
        candidate.segmentLineageId,
        candidate.speakerId,
        QString::number(candidate.speakerSlot),
        candidate.dialogueMetadataValidated ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(candidate.sequence),
        QString::number(candidate.sourceRevision),
        candidate.finalPresentation ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(static_cast<int>(candidate.source)),
        QString::number(static_cast<int>(candidate.visualTextType)),
        candidate.visualRegionId,
        QString::number(candidate.visualRevision),
        candidate.visualSourceTextHash,
        candidate.controllerApprovedProvisional ? QStringLiteral("1") : QStringLiteral("0"),
        candidate.controllerApprovedForDisplay ? QStringLiteral("1") : QStringLiteral("0"),
        candidate.speechEpochId,
        QString::number(candidate.sourceSequenceId),
        candidate.commitKind,
        candidate.resultType,
        candidate.progressiveUtteranceId,
        QString::number(candidate.progressiveRevision),
        QString::number(candidate.stablePrefixLength),
        QString::number(candidate.mutableTailStart),
        candidate.progressivePatchKind,
        candidate.appendSuffix,
        candidate.replacementTail,
        candidate.progressiveFinal ? QStringLiteral("1") : QStringLiteral("0"),
        QString::number(static_cast<int>(candidate.progressivePatchScope)),
        candidate.progressiveChainId,
        candidate.paragraphOwnerKey,
        QString::number(candidate.baseRevision),
        QString::number(candidate.baseLogicalHash),
        QString::number(candidate.stablePrefixGraphemes),
        candidate.joiner
    }.join(QLatin1Char('|'));
}

QString SubtitlePublisherMigrationController::compactSignature(const DialogueDisplayCandidate &candidate)
{
    return QString::fromLatin1(QCryptographicHash::hash(candidateSignature(candidate).toUtf8(),
                                                       QCryptographicHash::Sha1)
                                   .toHex());
}

bool SubtitlePublisherMigrationController::envFlag(const char *name, const bool defaultValue)
{
    const QByteArray raw = qgetenv(name);
    if (raw.isEmpty())
    {
        return defaultValue;
    }
    const QString value = QString::fromUtf8(raw).trimmed().toCaseFolded();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes")
        || value == QStringLiteral("on");
}

void SubtitlePublisherMigrationController::logEvent(const QString &eventName, const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("state"), stateName(m_state));
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("active"), m_active);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    fields.insert(QStringLiteral("promptOrTranslationPathTouched"), false);
    fields.insert(QStringLiteral("visibleWidgetCount"), visibleWidgetCount());
    fields.insert(QStringLiteral("visibleSurfaceCount"), visibleSurfaceCount());
    PipelineDiagnostics::logEvent(eventName, fields);
}
