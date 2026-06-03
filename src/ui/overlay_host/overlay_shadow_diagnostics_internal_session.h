#pragma once

#include "core/feature_flags.h"
#include "ui/overlay_host/overlay_shadow_diagnostics_control.h"
#include "ui/overlay_host/overlay_shadow_diagnostics_internal_toggle.h"

#include <QString>

enum class OverlayShadowDiagnosticsInternalSessionState
{
    Locked,
    BlockedFlagsOff,
    BlockedOverlayWidgetsOff,
    BlockedShadowDiagnosticsOff,
    ReadyInactive,
    ActiveDiagnosticOnly,
    Stopped
};

struct OverlayShadowDiagnosticsInternalSessionSnapshot
{
    OverlayShadowDiagnosticsInternalSessionState state = OverlayShadowDiagnosticsInternalSessionState::Locked;
    bool internalUnlockAvailable = false;
    bool overlayWidgetsFlag = false;
    bool shadowDiagnosticsFlag = false;
    bool explicitActivationRequested = false;
    bool active = false;
    bool diagnosticsOnly = true;
    bool started = false;
    bool stopped = false;
    bool cleanedUp = false;
    bool normalUserEntrypoint = false;
    bool persistedSettingsChange = false;
    bool publisherPathChanged = false;
    QString stateName;
    QString disabledReason;
    QString statusText;
    QString labelText;
};

class OverlayShadowDiagnosticsInternalSession final
{
public:
    void configure(const CompanionFeatureFlags &flags, bool internalUnlockAvailable);
    bool start(bool explicitActivationRequested);
    void stop();

    OverlayShadowDiagnosticsInternalSessionSnapshot snapshot() const;
    const OverlayShadowDiagnosticsControl &control() const;
    const OverlayShadowDiagnosticsInternalToggle &toggle() const;

    static QString stateName(OverlayShadowDiagnosticsInternalSessionState state);

private:
    void refreshControl(bool explicitActivationRequested);
    void updateState();

    CompanionFeatureFlags m_flags;
    OverlayShadowDiagnosticsControl m_control;
    OverlayShadowDiagnosticsInternalToggle m_toggle;
    OverlayShadowDiagnosticsInternalSessionState m_state = OverlayShadowDiagnosticsInternalSessionState::Locked;
    bool m_internalUnlockAvailable = false;
    bool m_explicitActivationRequested = false;
    bool m_started = false;
    bool m_stopped = false;
    bool m_cleanedUp = false;
};
