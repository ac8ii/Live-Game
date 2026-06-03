#pragma once

#include "ui/overlay_host/overlay_shadow_diagnostics_control.h"

#include <QString>

enum class OverlayShadowDiagnosticsInternalToggleState
{
    LockedHidden,
    Disabled,
    ReadyInactive,
    ActiveDiagnosticOnly,
    BlockedInProductionMode
};

struct OverlayShadowDiagnosticsInternalToggleSnapshot
{
    OverlayShadowDiagnosticsInternalToggleState state = OverlayShadowDiagnosticsInternalToggleState::LockedHidden;
    bool internalUnlockAvailable = false;
    bool visibleInInternalSurface = false;
    bool hiddenInNormalUserMode = true;
    bool enabled = false;
    bool explicitActivationRequested = false;
    bool activationAccepted = false;
    bool diagnosticsOnly = true;
    bool doesNotSetFeatureFlags = true;
    bool normalUserEntrypoint = false;
    bool normalSettingsEntry = false;
    bool gamingModeEntry = false;
    bool disabledReasonVisible = false;
    QString stateName;
    QString labelText;
    QString statusText;
    QString disabledReason;
    QString unlockMechanism;
};

class OverlayShadowDiagnosticsInternalToggle final
{
public:
    void setControlSnapshot(const OverlayShadowDiagnosticsControlSnapshot &snapshot);
    void setInternalUnlockAvailable(bool available);
    bool requestExplicitActivation(bool requested);
    void clearExplicitActivation();

    OverlayShadowDiagnosticsInternalToggleSnapshot snapshot() const;
    bool explicitActivationRequested() const;

    static bool internalUnlockAvailableFromEnvironment();
    static QString stateName(OverlayShadowDiagnosticsInternalToggleState state);
    static QString unlockEnvironmentVariableName();

private:
    OverlayShadowDiagnosticsControlSnapshot m_controlSnapshot;
    bool m_internalUnlockAvailable = false;
    bool m_explicitActivationRequested = false;
};
