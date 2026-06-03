#include "ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h"

#include <QtGlobal>

namespace
{

bool envValueEnabled(const QString &value)
{
    const QString normalized = value.trimmed().toCaseFolded();
    return normalized == QStringLiteral("1")
        || normalized == QStringLiteral("true")
        || normalized == QStringLiteral("yes")
        || normalized == QStringLiteral("on");
}

} // namespace

void OverlayShadowDiagnosticsInternalToggle::setControlSnapshot(
    const OverlayShadowDiagnosticsControlSnapshot &snapshot)
{
    m_controlSnapshot = snapshot;
    if (!m_controlSnapshot.canActivate)
    {
        m_explicitActivationRequested = false;
    }
}

void OverlayShadowDiagnosticsInternalToggle::setInternalUnlockAvailable(const bool available)
{
    m_internalUnlockAvailable = available;
    if (!m_internalUnlockAvailable)
    {
        m_explicitActivationRequested = false;
    }
}

bool OverlayShadowDiagnosticsInternalToggle::requestExplicitActivation(const bool requested)
{
    if (!m_internalUnlockAvailable)
    {
        return false;
    }

    if (!requested)
    {
        m_explicitActivationRequested = false;
        return true;
    }

    if (!m_controlSnapshot.canActivate)
    {
        m_explicitActivationRequested = false;
        return false;
    }

    m_explicitActivationRequested = true;
    return true;
}

void OverlayShadowDiagnosticsInternalToggle::clearExplicitActivation()
{
    m_explicitActivationRequested = false;
}

OverlayShadowDiagnosticsInternalToggleSnapshot OverlayShadowDiagnosticsInternalToggle::snapshot() const
{
    OverlayShadowDiagnosticsInternalToggleSnapshot result;
    result.internalUnlockAvailable = m_internalUnlockAvailable;
    result.visibleInInternalSurface = m_internalUnlockAvailable;
    result.hiddenInNormalUserMode = !m_internalUnlockAvailable;
    result.explicitActivationRequested = m_explicitActivationRequested;
    result.diagnosticsOnly = true;
    result.doesNotSetFeatureFlags = true;
    result.normalUserEntrypoint = false;
    result.normalSettingsEntry = false;
    result.gamingModeEntry = false;
    result.labelText = m_controlSnapshot.labelText;
    result.unlockMechanism = unlockEnvironmentVariableName();

    if (!m_internalUnlockAvailable)
    {
        result.state = OverlayShadowDiagnosticsInternalToggleState::LockedHidden;
        result.statusText = QStringLiteral("Internal diagnostics UI is locked.");
        result.disabledReason = QStringLiteral("internal_unlock_required");
        result.disabledReasonVisible = false;
    }
    else if (!m_controlSnapshot.canActivate)
    {
        result.state = OverlayShadowDiagnosticsInternalToggleState::Disabled;
        result.statusText = m_controlSnapshot.statusText;
        result.disabledReason = m_controlSnapshot.disabledReason;
        result.disabledReasonVisible = !result.disabledReason.trimmed().isEmpty();
    }
    else if (!m_explicitActivationRequested)
    {
        result.state = OverlayShadowDiagnosticsInternalToggleState::ReadyInactive;
        result.enabled = true;
        result.statusText = QStringLiteral("Internal diagnostic toggle is ready but inactive.");
        result.disabledReason = QStringLiteral("explicit_activation_required");
        result.disabledReasonVisible = true;
    }
    else
    {
        result.state = OverlayShadowDiagnosticsInternalToggleState::ActiveDiagnosticOnly;
        result.enabled = true;
        result.activationAccepted = true;
        result.statusText = QStringLiteral("Internal diagnostic toggle active for diagnostics only.");
    }

    result.stateName = stateName(result.state);
    return result;
}

bool OverlayShadowDiagnosticsInternalToggle::explicitActivationRequested() const
{
    return m_explicitActivationRequested;
}

bool OverlayShadowDiagnosticsInternalToggle::internalUnlockAvailableFromEnvironment()
{
    return envValueEnabled(QString::fromLocal8Bit(qgetenv("LIVEGAME_INTERNAL_DIAGNOSTICS_UI")));
}

QString OverlayShadowDiagnosticsInternalToggle::stateName(
    const OverlayShadowDiagnosticsInternalToggleState state)
{
    switch (state)
    {
    case OverlayShadowDiagnosticsInternalToggleState::LockedHidden:
        return QStringLiteral("LockedHidden");
    case OverlayShadowDiagnosticsInternalToggleState::Disabled:
        return QStringLiteral("Disabled");
    case OverlayShadowDiagnosticsInternalToggleState::ReadyInactive:
        return QStringLiteral("ReadyInactive");
    case OverlayShadowDiagnosticsInternalToggleState::ActiveDiagnosticOnly:
        return QStringLiteral("ActiveDiagnosticOnly");
    case OverlayShadowDiagnosticsInternalToggleState::BlockedInProductionMode:
        return QStringLiteral("BlockedInProductionMode");
    }

    return QStringLiteral("Unknown");
}

QString OverlayShadowDiagnosticsInternalToggle::unlockEnvironmentVariableName()
{
    return QStringLiteral("LIVEGAME_INTERNAL_DIAGNOSTICS_UI");
}
