#pragma once

#include "core/feature_flags.h"

#include <QString>

enum class OverlayShadowDiagnosticsControlState
{
    DisabledByDefault,
    OverlayWidgetsOff,
    ShadowDiagnosticsOff,
    ReadyForExplicitDiagnosticActivation,
    ActiveDiagnosticOnly,
    BlockedInProductionMode
};

struct OverlayShadowDiagnosticsControlSnapshot
{
    OverlayShadowDiagnosticsControlState state = OverlayShadowDiagnosticsControlState::DisabledByDefault;
    bool overlayWidgetsFlag = false;
    bool shadowDiagnosticsFlag = false;
    bool explicitActivationRequested = false;
    bool canActivate = false;
    bool active = false;
    bool diagnosticsOnly = true;
    bool uiHookImplemented = false;
    bool normalUserEntrypoint = false;
    QString stateName;
    QString statusText;
    QString disabledReason;
    QString labelText;
    QString uiHookStatus;
};

class OverlayShadowDiagnosticsControl final
{
public:
    void setFeatureFlags(const CompanionFeatureFlags &flags);
    void setExplicitDiagnosticActivationRequested(bool requested);
    void clearExplicitDiagnosticActivation();

    OverlayShadowDiagnosticsControlSnapshot snapshot() const;
    bool activeDiagnosticOnly() const;

    static QString stateName(OverlayShadowDiagnosticsControlState state);

private:
    CompanionFeatureFlags m_flags;
    bool m_explicitActivationRequested = false;
};
