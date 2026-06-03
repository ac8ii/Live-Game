#include "ui/overlay_host/overlay_shadow_diagnostics_internal_session.h"

void OverlayShadowDiagnosticsInternalSession::configure(const CompanionFeatureFlags &flags,
                                                        const bool internalUnlockAvailable)
{
    m_flags = flags;
    m_internalUnlockAvailable = internalUnlockAvailable;
    m_started = false;
    m_stopped = false;
    m_cleanedUp = false;
    refreshControl(false);
    m_toggle.setInternalUnlockAvailable(m_internalUnlockAvailable);
    m_toggle.setControlSnapshot(m_control.snapshot());
    updateState();
}

bool OverlayShadowDiagnosticsInternalSession::start(const bool explicitActivationRequested)
{
    m_started = true;
    m_stopped = false;
    m_cleanedUp = false;
    refreshControl(false);
    m_toggle.setInternalUnlockAvailable(m_internalUnlockAvailable);
    m_toggle.setControlSnapshot(m_control.snapshot());
    const bool accepted = m_toggle.requestExplicitActivation(explicitActivationRequested);
    m_explicitActivationRequested = explicitActivationRequested && accepted;
    refreshControl(m_explicitActivationRequested);
    m_toggle.setControlSnapshot(m_control.snapshot());
    updateState();
    return m_state == OverlayShadowDiagnosticsInternalSessionState::ActiveDiagnosticOnly;
}

void OverlayShadowDiagnosticsInternalSession::stop()
{
    m_explicitActivationRequested = false;
    m_toggle.clearExplicitActivation();
    refreshControl(false);
    m_toggle.setControlSnapshot(m_control.snapshot());
    m_started = false;
    m_stopped = true;
    m_cleanedUp = true;
    m_state = OverlayShadowDiagnosticsInternalSessionState::Stopped;
}

OverlayShadowDiagnosticsInternalSessionSnapshot OverlayShadowDiagnosticsInternalSession::snapshot() const
{
    const OverlayShadowDiagnosticsControlSnapshot controlSnapshot = m_control.snapshot();
    OverlayShadowDiagnosticsInternalSessionSnapshot result;
    result.state = m_state;
    result.internalUnlockAvailable = m_internalUnlockAvailable;
    result.overlayWidgetsFlag = m_flags.overlayWidgets;
    result.shadowDiagnosticsFlag = m_flags.overlayShadowDiagnostics;
    result.explicitActivationRequested = m_explicitActivationRequested;
    result.active = m_state == OverlayShadowDiagnosticsInternalSessionState::ActiveDiagnosticOnly;
    result.diagnosticsOnly = true;
    result.started = m_started;
    result.stopped = m_stopped;
    result.cleanedUp = m_cleanedUp;
    result.normalUserEntrypoint = false;
    result.persistedSettingsChange = false;
    result.publisherPathChanged = false;
    result.stateName = stateName(m_state);
    result.disabledReason = controlSnapshot.disabledReason;
    if (!m_internalUnlockAvailable)
    {
        result.disabledReason = QStringLiteral("internal_unlock_required");
    }
    result.statusText = controlSnapshot.statusText;
    result.labelText = controlSnapshot.labelText;
    return result;
}

const OverlayShadowDiagnosticsControl &OverlayShadowDiagnosticsInternalSession::control() const
{
    return m_control;
}

const OverlayShadowDiagnosticsInternalToggle &OverlayShadowDiagnosticsInternalSession::toggle() const
{
    return m_toggle;
}

QString OverlayShadowDiagnosticsInternalSession::stateName(
    const OverlayShadowDiagnosticsInternalSessionState state)
{
    switch (state)
    {
    case OverlayShadowDiagnosticsInternalSessionState::Locked:
        return QStringLiteral("Locked");
    case OverlayShadowDiagnosticsInternalSessionState::BlockedFlagsOff:
        return QStringLiteral("BlockedFlagsOff");
    case OverlayShadowDiagnosticsInternalSessionState::BlockedOverlayWidgetsOff:
        return QStringLiteral("BlockedOverlayWidgetsOff");
    case OverlayShadowDiagnosticsInternalSessionState::BlockedShadowDiagnosticsOff:
        return QStringLiteral("BlockedShadowDiagnosticsOff");
    case OverlayShadowDiagnosticsInternalSessionState::ReadyInactive:
        return QStringLiteral("ReadyInactive");
    case OverlayShadowDiagnosticsInternalSessionState::ActiveDiagnosticOnly:
        return QStringLiteral("ActiveDiagnosticOnly");
    case OverlayShadowDiagnosticsInternalSessionState::Stopped:
        return QStringLiteral("Stopped");
    }

    return QStringLiteral("Unknown");
}

void OverlayShadowDiagnosticsInternalSession::refreshControl(const bool explicitActivationRequested)
{
    m_control.setFeatureFlags(m_flags);
    m_control.setExplicitDiagnosticActivationRequested(explicitActivationRequested);
}

void OverlayShadowDiagnosticsInternalSession::updateState()
{
    if (!m_internalUnlockAvailable)
    {
        m_state = OverlayShadowDiagnosticsInternalSessionState::Locked;
        return;
    }
    if (!m_flags.overlayWidgets && !m_flags.overlayShadowDiagnostics)
    {
        m_state = OverlayShadowDiagnosticsInternalSessionState::BlockedFlagsOff;
        return;
    }
    if (!m_flags.overlayWidgets)
    {
        m_state = OverlayShadowDiagnosticsInternalSessionState::BlockedOverlayWidgetsOff;
        return;
    }
    if (!m_flags.overlayShadowDiagnostics)
    {
        m_state = OverlayShadowDiagnosticsInternalSessionState::BlockedShadowDiagnosticsOff;
        return;
    }
    if (m_control.activeDiagnosticOnly() && m_toggle.explicitActivationRequested())
    {
        m_state = OverlayShadowDiagnosticsInternalSessionState::ActiveDiagnosticOnly;
        return;
    }
    m_state = OverlayShadowDiagnosticsInternalSessionState::ReadyInactive;
}
