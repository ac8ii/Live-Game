#include "ui/overlay_host/overlay_shadow_diagnostics_control.h"

namespace
{

QString diagnosticLabel()
{
    return QStringLiteral("Diagnostic shadow overlay - non-production");
}

QString uiHookStatus()
{
    return QStringLiteral("deferred_model_and_probe_only");
}

} // namespace

void OverlayShadowDiagnosticsControl::setFeatureFlags(const CompanionFeatureFlags &flags)
{
    m_flags = flags;
}

void OverlayShadowDiagnosticsControl::setExplicitDiagnosticActivationRequested(const bool requested)
{
    m_explicitActivationRequested = requested;
}

void OverlayShadowDiagnosticsControl::clearExplicitDiagnosticActivation()
{
    m_explicitActivationRequested = false;
}

OverlayShadowDiagnosticsControlSnapshot OverlayShadowDiagnosticsControl::snapshot() const
{
    OverlayShadowDiagnosticsControlSnapshot result;
    result.overlayWidgetsFlag = m_flags.overlayWidgets;
    result.shadowDiagnosticsFlag = m_flags.overlayShadowDiagnostics;
    result.explicitActivationRequested = m_explicitActivationRequested;
    result.labelText = diagnosticLabel();
    result.uiHookStatus = uiHookStatus();

    if (!m_flags.overlayWidgets && !m_flags.overlayShadowDiagnostics)
    {
        result.state = OverlayShadowDiagnosticsControlState::DisabledByDefault;
        result.statusText = QStringLiteral("Overlay shadow diagnostics are default-off.");
        result.disabledReason = QStringLiteral("flags_default_off");
    }
    else if (!m_flags.overlayWidgets)
    {
        result.state = OverlayShadowDiagnosticsControlState::OverlayWidgetsOff;
        result.statusText = QStringLiteral("Overlay widgets must be enabled before shadow diagnostics can run.");
        result.disabledReason = QStringLiteral("overlay_widgets_off");
    }
    else if (!m_flags.overlayShadowDiagnostics)
    {
        result.state = OverlayShadowDiagnosticsControlState::ShadowDiagnosticsOff;
        result.statusText = QStringLiteral("Overlay shadow diagnostics flag is off; no diagnostic shadow overlay is active.");
        result.disabledReason = QStringLiteral("shadow_diagnostics_off");
    }
    else if (!m_explicitActivationRequested)
    {
        result.state = OverlayShadowDiagnosticsControlState::ReadyForExplicitDiagnosticActivation;
        result.statusText = QStringLiteral("Overlay shadow diagnostics are available only after explicit diagnostic activation.");
        result.disabledReason = QStringLiteral("explicit_activation_required");
        result.canActivate = true;
    }
    else
    {
        result.state = OverlayShadowDiagnosticsControlState::ActiveDiagnosticOnly;
        result.statusText = QStringLiteral("Diagnostic shadow overlay active for diagnostics only; production publisher unchanged.");
        result.canActivate = true;
        result.active = true;
    }

    result.stateName = stateName(result.state);
    return result;
}

bool OverlayShadowDiagnosticsControl::activeDiagnosticOnly() const
{
    return snapshot().active;
}

QString OverlayShadowDiagnosticsControl::stateName(const OverlayShadowDiagnosticsControlState state)
{
    switch (state)
    {
    case OverlayShadowDiagnosticsControlState::DisabledByDefault:
        return QStringLiteral("DisabledByDefault");
    case OverlayShadowDiagnosticsControlState::OverlayWidgetsOff:
        return QStringLiteral("OverlayWidgetsOff");
    case OverlayShadowDiagnosticsControlState::ShadowDiagnosticsOff:
        return QStringLiteral("ShadowDiagnosticsOff");
    case OverlayShadowDiagnosticsControlState::ReadyForExplicitDiagnosticActivation:
        return QStringLiteral("ReadyForExplicitDiagnosticActivation");
    case OverlayShadowDiagnosticsControlState::ActiveDiagnosticOnly:
        return QStringLiteral("ActiveDiagnosticOnly");
    case OverlayShadowDiagnosticsControlState::BlockedInProductionMode:
        return QStringLiteral("BlockedInProductionMode");
    }

    return QStringLiteral("Unknown");
}
