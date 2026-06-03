#pragma once

#include "ui/overlay_host/input_transparency_controller.h"

#include <QMargins>
#include <QRect>
#include <QString>

struct OverlayHostRuntimeDiagnostics
{
    bool featureFlagEnabled = false;
    bool hostConstructed = false;
    bool hostInitialized = false;
    bool hostShutdown = false;
    int visibleWidgetCount = 0;
    int registeredWidgetCount = 0;
    int productionWidgetRegistrationBlockedCount = 0;
    int duplicateTopmostBlockedCount = 0;
    bool lastTargetWindowValid = false;
    QRect lastTargetRect;
    QRect lastScreenRect;
    QRect lastBottomCenterRect;
    QRect lastRightSideRect;
    int lastComputedLayoutCount = 0;
    int validGeometryHandoffCount = 0;
    int invalidGeometryRejectedCount = 0;
    int offscreenGeometryRepairedCount = 0;
    QString targetWindowRectSource;
    QString screenGeometrySource;
    QMargins safeMargins = QMargins(16, 16, 16, 16);
    qreal devicePixelRatio = 1.0;
    OverlayInputPolicyMode inputPolicyMode = OverlayInputPolicyMode::RuntimeTransparent;
    bool inputPolicyAvailable = false;
    bool inputPolicyDefaultTransparent = false;
    bool inputPolicyAppliedToOverlayWindow = false;
    bool publisherPathUnchanged = true;
    bool overlayWindowCanonical = true;
    bool questOverlayChanged = false;
    int visibleHostSurfaceCount = 0;
    bool manualSessionStarted = false;
    bool manualSessionEnded = false;
    bool manualSessionTargetWindowValid = false;
    int manualSessionGeometryUpdates = 0;
    int manualSessionVisibleWidgetCount = 0;
    int manualSessionVisibleHostSurfaceCount = 0;
    bool manualSessionPublisherPathStable = true;
    bool manualSessionOverlayWindowCanonical = true;
    bool manualSessionQuestOverlayUnchanged = true;
    bool manualSessionDuplicateTopmostBlocked = false;
    bool manualSessionInputPolicyNotAppliedToOverlayWindow = true;
    bool manualSessionNoProductionWidgets = true;
    bool manualSessionNoSubtitlePublishing = true;
    bool manualSessionNoSubtitleMigration = true;
    int diagnosticWidgetRegisteredCount = 0;
    int diagnosticWidgetShownCount = 0;
    int diagnosticWidgetHiddenCount = 0;
    int diagnosticWidgetShutdownCount = 0;
    bool visibleShellInputTransparent = false;
    bool visibleShellNoFocus = false;
    bool visibleShellNonInteractive = false;
    bool visibleShellPolicyNotAppliedToOverlayWindow = true;
    bool visibleShellGeometryComputed = false;
    bool visibleShellOffscreenRepaired = false;
    bool visibleShellSubtitleAreaClear = false;
    bool visibleShellZOrderDebugLayer = false;
    bool visibleShellDoesNotOutrankSubtitle = false;
    bool visibleShellNoSubtitlePublishing = true;
    bool visibleShellProductionBehaviorUnchanged = true;
    int diagnosticSubtitleShellRegisteredCount = 0;
    int diagnosticSubtitleShellShownCount = 0;
    int diagnosticSubtitleShellHiddenCount = 0;
    int diagnosticSubtitleShellShutdownCount = 0;
    bool diagnosticSubtitleShellDuplicateRejected = false;
    bool diagnosticSubtitleShellNoRealSubtitleEvents = true;
    bool diagnosticSubtitleShellNoProgressivePatchHandling = true;
    bool diagnosticSubtitleShellNoSubtitleMigration = true;
    int mockSubtitleDataAcceptedCount = 0;
    int mockSubtitleDataRenderedCount = 0;
    int mockSubtitleDataClearedCount = 0;
    QString lastMockSubtitleText;
    bool mockSubtitleDataEnteredCommitGate = false;
    bool realSubtitleEventsConsumed = false;
    bool runtimeProgressivePatchHandled = false;
    int stagedCommittedSubtitleCopyAcceptedCount = 0;
    int stagedCommittedSubtitleCopyRenderedCount = 0;
    int stagedCommittedSubtitleCopyClearedCount = 0;
    QString lastStagedSubtitleText;
    QString lastStagedUtteranceId;
    QString lastStagedPatchKind;
    int lastStagedRevision = 0;
    bool stagedCopyEnteredCommitGate = false;
    bool stagedCopyInRuntimePublisherPath = false;
    bool stagedCopySourceUnchanged = true;
    bool stagedCopyNoProductionMutation = true;
    int shadowSubtitleCopyAcceptedCount = 0;
    int shadowSubtitleCopyRenderedCount = 0;
    int shadowSubtitleCopyClearedCount = 0;
    QString lastShadowSubtitleText;
    QString lastShadowUtteranceId;
    QString lastShadowPatchKind;
    int lastShadowRevision = 0;
    bool shadowCopyRewiredCommitGate = false;
    bool shadowPathInRuntimePublisherPath = false;
    bool shadowCopySourceUnchanged = true;
    bool shadowCopyNoProductionMutation = true;
};
