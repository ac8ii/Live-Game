#include "ui/overlay_host/overlay_host.h"

#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

bool OverlayHost::initialize()
{
    m_initialized = true;
    m_diagnostics.hostConstructed = true;
    m_diagnostics.hostInitialized = true;
    m_diagnostics.hostShutdown = false;
    m_diagnostics.inputPolicyAvailable = true;
    OverlayWidgetDescriptor descriptor;
    m_diagnostics.inputPolicyDefaultTransparent =
        m_inputTransparencyController.defaultRuntimePolicyIsTransparentNoFocus(descriptor);
    m_diagnostics.inputPolicyAppliedToOverlayWindow = false;
    return true;
}

void OverlayHost::shutdown()
{
    shutdownRegisteredWidgets();
    m_registry.clear();
    m_settingsStore.clear();
    m_initialized = false;
    m_diagnostics.hostInitialized = false;
    m_diagnostics.hostShutdown = true;
    m_diagnostics.visibleWidgetCount = 0;
    m_diagnostics.registeredWidgetCount = 0;
}

bool OverlayHost::isInitialized() const
{
    return m_initialized;
}

void OverlayHost::setFeatureFlagEnabledForDiagnostics(const bool enabled)
{
    m_diagnostics.featureFlagEnabled = enabled;
}

void OverlayHost::setProductionRegistrationPolicyEnabled(const bool enabled)
{
    m_productionRegistrationPolicyEnabled = enabled;
}

void OverlayHost::confirmPublisherPathUnchangedForDiagnostics(const bool unchanged)
{
    m_diagnostics.publisherPathUnchanged = unchanged;
}

void OverlayHost::confirmOverlayWindowCanonicalForDiagnostics(const bool canonical)
{
    m_diagnostics.overlayWindowCanonical = canonical;
}

void OverlayHost::confirmQuestOverlayChangedForDiagnostics(const bool changed)
{
    m_diagnostics.questOverlayChanged = changed;
    m_diagnostics.manualSessionQuestOverlayUnchanged = !changed;
}

void OverlayHost::beginManualSessionDiagnostics()
{
    m_diagnostics.manualSessionStarted = true;
    m_diagnostics.manualSessionEnded = false;
    m_diagnostics.manualSessionVisibleWidgetCount = visibleWidgetCount();
    m_diagnostics.manualSessionVisibleHostSurfaceCount = 0;
    m_diagnostics.manualSessionPublisherPathStable = m_diagnostics.publisherPathUnchanged;
    m_diagnostics.manualSessionOverlayWindowCanonical = m_diagnostics.overlayWindowCanonical;
    m_diagnostics.manualSessionQuestOverlayUnchanged = !m_diagnostics.questOverlayChanged;
    m_diagnostics.manualSessionInputPolicyNotAppliedToOverlayWindow =
        !m_diagnostics.inputPolicyAppliedToOverlayWindow;
    m_diagnostics.manualSessionNoProductionWidgets = m_diagnostics.productionWidgetRegistrationBlockedCount >= 0;
    m_diagnostics.manualSessionNoSubtitlePublishing = true;
    m_diagnostics.manualSessionNoSubtitleMigration = true;
}

void OverlayHost::endManualSessionDiagnostics()
{
    m_diagnostics.manualSessionEnded = true;
    m_diagnostics.manualSessionVisibleWidgetCount = visibleWidgetCount();
    m_diagnostics.manualSessionVisibleHostSurfaceCount = 0;
}

void OverlayHost::updateManualSessionTargetGeometry(const QRect &targetWindowRect,
                                                    const QRect &screenGeometry,
                                                    const qreal devicePixelRatio)
{
    setTargetGeometry(targetWindowRect, screenGeometry, devicePixelRatio);
    ++m_diagnostics.manualSessionGeometryUpdates;
    m_diagnostics.manualSessionTargetWindowValid =
        targetWindowRect.isValid() && !targetWindowRect.isEmpty()
        && screenGeometry.isValid() && !screenGeometry.isEmpty();
}

OverlayHostRuntimeDiagnostics OverlayHost::runtimeDiagnostics() const
{
    OverlayHostRuntimeDiagnostics snapshot = m_diagnostics;
    snapshot.hostConstructed = true;
    snapshot.hostInitialized = m_initialized;
    snapshot.visibleWidgetCount = visibleWidgetCount();
    snapshot.registeredWidgetCount = m_registry.count();
    snapshot.visibleHostSurfaceCount = visibleHostSurfaceCount();
    snapshot.manualSessionVisibleWidgetCount = snapshot.visibleWidgetCount;
    snapshot.manualSessionVisibleHostSurfaceCount = snapshot.visibleHostSurfaceCount;
    return snapshot;
}

OverlayWidgetRegistrationResult OverlayHost::registerWidget(IOverlayWidget *widget)
{
    const OverlayWidgetRegistrationResult result = m_registry.registerWidget(widget);
    m_diagnostics.registeredWidgetCount = m_registry.count();
    m_diagnostics.visibleWidgetCount = visibleWidgetCount();
    return result;
}

OverlayHostProductionWidgetRegistrationResult OverlayHost::registerProductionWidget(IOverlayWidget *widget)
{
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REQUEST"),
                                  QJsonObject{{QStringLiteral("widget_id"),
                                               widget != nullptr ? widget->widgetId() : QString()},
                                              {QStringLiteral("type"),
                                               widget != nullptr ? overlayWidgetTypeName(widget->widgetType()) : QStringLiteral("null")},
                                              {QStringLiteral("policy_enabled"), m_productionRegistrationPolicyEnabled}});
    if (widget == nullptr || widget->widgetId().trimmed().isEmpty())
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_BLOCKED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("invalid_widget")}});
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REASON"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("invalid_widget")}});
        return OverlayHostProductionWidgetRegistrationResult::InvalidWidget;
    }

    if (!m_productionRegistrationPolicyEnabled)
    {
        ++m_diagnostics.productionWidgetRegistrationBlockedCount;
        ++m_diagnostics.duplicateTopmostBlockedCount;
        m_diagnostics.manualSessionDuplicateTopmostBlocked = true;
        m_diagnostics.manualSessionNoProductionWidgets = true;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_BLOCKED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("production_policy_disabled")},
                                                  {QStringLiteral("widget_id"), widget->widgetId()}});
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REASON"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("production_policy_disabled")}});
        return OverlayHostProductionWidgetRegistrationResult::BlockedInFoundationPhase;
    }

    if (!isCurrentLaunchProductionWidgetType(widget->widgetType()))
    {
        ++m_diagnostics.productionWidgetRegistrationBlockedCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_BLOCKED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("type_not_in_current_launch_scope")},
                                                  {QStringLiteral("widget_id"), widget->widgetId()}});
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REASON"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("type_not_in_current_launch_scope")}});
        return OverlayHostProductionWidgetRegistrationResult::BlockedByPolicy;
    }

    if (!widget->isClickThrough() || widget->isInteractive())
    {
        ++m_diagnostics.productionWidgetRegistrationBlockedCount;
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_BLOCKED"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("unsafe_input_policy")},
                                                  {QStringLiteral("widget_id"), widget->widgetId()}});
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REASON"),
                                      QJsonObject{{QStringLiteral("reason"), QStringLiteral("unsafe_input_policy")}});
        return OverlayHostProductionWidgetRegistrationResult::BlockedByPolicy;
    }

    const OverlayWidgetRegistrationResult result = registerWidget(widget);
    if (result == OverlayWidgetRegistrationResult::Registered)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_ALLOWED"),
                                      QJsonObject{{QStringLiteral("widget_id"), widget->widgetId()},
                                                  {QStringLiteral("type"), overlayWidgetTypeName(widget->widgetType())}});
        return OverlayHostProductionWidgetRegistrationResult::Registered;
    }

    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_BLOCKED"),
                                  QJsonObject{{QStringLiteral("reason"), QStringLiteral("registry_rejected")},
                                              {QStringLiteral("widget_id"), widget->widgetId()}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_PRODUCTION_REGISTRATION_REASON"),
                                  QJsonObject{{QStringLiteral("reason"), QStringLiteral("registry_rejected")}});
    return OverlayHostProductionWidgetRegistrationResult::InvalidWidget;
}

OverlayWidgetRegistrationResult OverlayHost::registerDiagnosticWidget(IOverlayWidget *widget)
{
    if (widget == nullptr || !isDiagnosticWidgetType(widget->widgetType()))
    {
        return OverlayWidgetRegistrationResult::InvalidWidget;
    }

    const OverlayWidgetRegistrationResult result = registerWidget(widget);
    if (result == OverlayWidgetRegistrationResult::Registered)
    {
        ++m_diagnostics.diagnosticWidgetRegisteredCount;
    }
    return result;
}

OverlayWidgetRegistrationResult OverlayHost::registerDiagnosticSubtitleShell(IOverlayWidget *widget)
{
    if (widget == nullptr || widget->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return OverlayWidgetRegistrationResult::InvalidWidget;
    }

    for (const IOverlayWidget *registered : m_registry.widgetsInRegistrationOrder())
    {
        if (registered != nullptr && registered->widgetType() == OverlayWidgetType::DiagnosticSubtitleShell)
        {
            m_diagnostics.diagnosticSubtitleShellDuplicateRejected = true;
            return OverlayWidgetRegistrationResult::DuplicateRejected;
        }
    }

    const OverlayWidgetRegistrationResult result = registerDiagnosticWidget(widget);
    if (result == OverlayWidgetRegistrationResult::Registered)
    {
        ++m_diagnostics.diagnosticSubtitleShellRegisteredCount;
    }
    return result;
}

bool OverlayHost::initializeRegisteredWidgets()
{
    bool allInitialized = true;
    for (IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget == nullptr || !widget->initialize())
        {
            allInitialized = false;
        }
    }
    return allInitialized;
}

void OverlayHost::shutdownDiagnosticWidgets()
{
    for (IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget != nullptr && isDiagnosticWidgetType(widget->widgetType()))
        {
            widget->shutdown();
            ++m_diagnostics.diagnosticWidgetShutdownCount;
        }
    }
    m_diagnostics.visibleWidgetCount = visibleWidgetCount();
    m_diagnostics.visibleHostSurfaceCount = visibleHostSurfaceCount();
}

void OverlayHost::shutdownRegisteredWidgets()
{
    const auto widgets = m_registry.widgetsInRegistrationOrder();
    for (auto it = widgets.crbegin(); it != widgets.crend(); ++it)
    {
        if (*it != nullptr)
        {
            (*it)->shutdown();
        }
    }
}

void OverlayHost::setTargetGeometry(const QRect &targetWindowRect,
                                    const QRect &screenGeometry,
                                    const qreal devicePixelRatio)
{
    m_layoutContext.targetWindowRect = targetWindowRect;
    m_layoutContext.screenGeometry = screenGeometry;
    m_layoutContext.devicePixelRatio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    m_diagnostics.lastTargetRect = targetWindowRect;
    m_diagnostics.lastScreenRect = screenGeometry;
    m_diagnostics.lastTargetWindowValid = targetWindowRect.isValid() && !targetWindowRect.isEmpty();
    m_diagnostics.targetWindowRectSource = QStringLiteral("AppController active context snapshot");
    m_diagnostics.screenGeometrySource = QStringLiteral("QScreen availableGeometry");
    m_diagnostics.safeMargins = m_layoutContext.safeMargins;
    m_diagnostics.devicePixelRatio = m_layoutContext.devicePixelRatio;
    if (m_diagnostics.lastTargetWindowValid && screenGeometry.isValid() && !screenGeometry.isEmpty())
    {
        ++m_diagnostics.validGeometryHandoffCount;
    }
    else
    {
        ++m_diagnostics.invalidGeometryRejectedCount;
    }
}

OverlayLayoutResult OverlayHost::updateWidgetGeometry(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr)
    {
        return {{}, false, false, QStringLiteral("missing_widget")};
    }

    OverlayWidgetDescriptor descriptor;
    descriptor.id = widget->widgetId();
    descriptor.type = widget->widgetType();
    descriptor.layer = widget->zOrderLayer();
    descriptor.geometry = m_settingsStore.geometryPreference(widgetId, widget->geometryPreference());
    descriptor.clickThrough = widget->isClickThrough();
    descriptor.interactiveAllowed = widget->isInteractive();

    OverlayLayoutResult result = m_layoutManager.computeGeometry(descriptor, m_layoutContext);
    if (result.valid)
    {
        widget->updateGeometry(result.geometry);
        if (isDiagnosticWidgetType(widget->widgetType()))
        {
            m_diagnostics.visibleShellGeometryComputed = true;
            m_diagnostics.visibleShellOffscreenRepaired = result.repaired;
            const QRect protectedSubtitleArea(m_layoutContext.targetWindowRect.left(),
                                              m_layoutContext.targetWindowRect.bottom() - 220,
                                              m_layoutContext.targetWindowRect.width(),
                                              220);
            m_diagnostics.visibleShellSubtitleAreaClear =
                !protectedSubtitleArea.isValid() || !result.geometry.intersects(protectedSubtitleArea);
        }
    }
    return result;
}

OverlayLayoutResult OverlayHost::computeDiagnosticGeometry(const OverlayAnchor anchor, const QSize &preferredSize)
{
    OverlayWidgetDescriptor descriptor;
    descriptor.id = QStringLiteral("diagnostic_geometry");
    descriptor.type = OverlayWidgetType::Debug;
    descriptor.layer = OverlayWidgetLayer::Debug;
    descriptor.geometry.anchor = anchor;
    descriptor.geometry.preferredSize = preferredSize;
    descriptor.geometry.margins = QMargins(24, 24, 24, 24);
    OverlayLayoutResult result = m_layoutManager.computeGeometry(descriptor, m_layoutContext);
    if (!result.valid)
    {
        ++m_diagnostics.invalidGeometryRejectedCount;
        return result;
    }

    ++m_diagnostics.lastComputedLayoutCount;
    if (anchor == OverlayAnchor::BottomCenter)
    {
        m_diagnostics.lastBottomCenterRect = result.geometry;
    }
    else if (anchor == OverlayAnchor::RightSide)
    {
        m_diagnostics.lastRightSideRect = result.geometry;
    }
    if (result.repaired)
    {
        ++m_diagnostics.offscreenGeometryRepairedCount;
    }
    return result;
}

bool OverlayHost::setWidgetVisible(const QString &widgetId, const bool visible)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr)
    {
        return false;
    }

    widget->setVisible(visible);
    m_settingsStore.setVisible(widgetId, visible);
    m_diagnostics.visibleWidgetCount = visibleWidgetCount();
    m_diagnostics.visibleHostSurfaceCount = visibleHostSurfaceCount();
    m_diagnostics.manualSessionVisibleWidgetCount = m_diagnostics.visibleWidgetCount;
    return true;
}

bool OverlayHost::showProductionWidget(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || !isProductionWidgetType(widget->widgetType()))
    {
        return false;
    }
    OverlayWidgetDescriptor descriptor;
    descriptor.id = widget->widgetId();
    descriptor.type = widget->widgetType();
    descriptor.layer = widget->zOrderLayer();
    descriptor.geometry = widget->geometryPreference();
    descriptor.clickThrough = widget->isClickThrough();
    descriptor.interactiveAllowed = widget->isInteractive();
    const OverlayInputTransparencyPolicy policy =
        m_inputTransparencyController.policyFor(descriptor, OverlayInputPolicyMode::RuntimeTransparent);
    if (!policy.transparentToInput || !policy.noFocus || policy.interactive)
    {
        return false;
    }
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_INPUT_TRANSPARENCY_APPLIED"),
                                  QJsonObject{{QStringLiteral("widget_id"), widgetId},
                                              {QStringLiteral("click_through"), policy.transparentToInput},
                                              {QStringLiteral("no_focus"), policy.noFocus}});
    PipelineDiagnostics::logEvent(QStringLiteral("OWS_WIDGET_Z_ORDER_APPLIED"),
                                  QJsonObject{{QStringLiteral("widget_id"), widgetId},
                                              {QStringLiteral("layer"), overlayWidgetLayerName(widget->zOrderLayer())}});
    return setWidgetVisible(widgetId, true);
}

bool OverlayHost::hideProductionWidget(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || !isProductionWidgetType(widget->widgetType()))
    {
        return false;
    }
    return setWidgetVisible(widgetId, false);
}

bool OverlayHost::showDiagnosticWidget(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || !isDiagnosticWidgetType(widget->widgetType()))
    {
        return false;
    }

    OverlayWidgetDescriptor descriptor;
    descriptor.id = widget->widgetId();
    descriptor.type = widget->widgetType();
    descriptor.layer = widget->zOrderLayer();
    descriptor.geometry = widget->geometryPreference();
    descriptor.clickThrough = widget->isClickThrough();
    descriptor.interactiveAllowed = widget->isInteractive();
    const OverlayInputTransparencyPolicy policy =
        m_inputTransparencyController.policyFor(descriptor, OverlayInputPolicyMode::RuntimeTransparent);
    m_diagnostics.visibleShellInputTransparent = policy.transparentToInput;
    m_diagnostics.visibleShellNoFocus = policy.noFocus;
    m_diagnostics.visibleShellNonInteractive = !policy.interactive;
    m_diagnostics.visibleShellPolicyNotAppliedToOverlayWindow = !m_diagnostics.inputPolicyAppliedToOverlayWindow;
    m_diagnostics.visibleShellZOrderDebugLayer = widget->zOrderLayer() == OverlayWidgetLayer::Diagnostics
        || widget->zOrderLayer() == OverlayWidgetLayer::Debug;
    m_diagnostics.visibleShellDoesNotOutrankSubtitle =
        static_cast<int>(widget->zOrderLayer()) < static_cast<int>(OverlayWidgetLayer::Subtitle);

    if (!setWidgetVisible(widgetId, true))
    {
        return false;
    }
    ++m_diagnostics.diagnosticWidgetShownCount;
    return true;
}

bool OverlayHost::showDiagnosticSubtitleShell(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || widget->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }
    if (!showDiagnosticWidget(widgetId))
    {
        return false;
    }
    ++m_diagnostics.diagnosticSubtitleShellShownCount;
    return true;
}

bool OverlayHost::hideDiagnosticWidget(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || !isDiagnosticWidgetType(widget->widgetType()))
    {
        return false;
    }

    if (!setWidgetVisible(widgetId, false))
    {
        return false;
    }
    ++m_diagnostics.diagnosticWidgetHiddenCount;
    return true;
}

bool OverlayHost::hideDiagnosticSubtitleShell(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    if (widget == nullptr || widget->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }
    if (!hideDiagnosticWidget(widgetId))
    {
        return false;
    }
    ++m_diagnostics.diagnosticSubtitleShellHiddenCount;
    return true;
}

bool OverlayHost::diagnosticSubtitleShellVisible() const
{
    for (const IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget != nullptr
            && widget->widgetType() == OverlayWidgetType::DiagnosticSubtitleShell
            && widget->isVisible())
        {
            return true;
        }
    }
    return false;
}

void OverlayHost::shutdownDiagnosticSubtitleShell()
{
    for (IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget != nullptr && widget->widgetType() == OverlayWidgetType::DiagnosticSubtitleShell)
        {
            widget->shutdown();
            ++m_diagnostics.diagnosticSubtitleShellShutdownCount;
        }
    }
    m_diagnostics.visibleWidgetCount = visibleWidgetCount();
    m_diagnostics.visibleHostSurfaceCount = visibleHostSurfaceCount();
}

bool OverlayHost::setDiagnosticSubtitleShellMockData(const QString &widgetId,
                                                     const OverlayMockCommittedSubtitle &subtitle)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    if (!shell->setMockCommittedSubtitle(subtitle))
    {
        return false;
    }

    ++m_diagnostics.mockSubtitleDataAcceptedCount;
    m_diagnostics.mockSubtitleDataRenderedCount = shell->mockSubtitleRenderCount();
    m_diagnostics.lastMockSubtitleText = shell->lastMockSubtitleText();
    m_diagnostics.mockSubtitleDataEnteredCommitGate = false;
    m_diagnostics.realSubtitleEventsConsumed = shell->receivedRealSubtitleEvents();
    m_diagnostics.runtimeProgressivePatchHandled = shell->handledProgressivePatchMetadata();
    return true;
}

bool OverlayHost::clearDiagnosticSubtitleShellMockData(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    shell->clearMockCommittedSubtitle();
    ++m_diagnostics.mockSubtitleDataClearedCount;
    m_diagnostics.lastMockSubtitleText.clear();
    return true;
}

int OverlayHost::diagnosticSubtitleShellMockRenderCount(const QString &widgetId) const
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    return shell != nullptr ? shell->mockSubtitleRenderCount() : 0;
}

bool OverlayHost::setDiagnosticSubtitleShellStagedCopy(const QString &widgetId,
                                                       const OverlayStagedCommittedSubtitleCopy &subtitle)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    if (!shell->setStagedCommittedSubtitleCopy(subtitle))
    {
        return false;
    }

    ++m_diagnostics.stagedCommittedSubtitleCopyAcceptedCount;
    m_diagnostics.stagedCommittedSubtitleCopyRenderedCount = shell->stagedCopyRenderCount();
    m_diagnostics.lastStagedSubtitleText = shell->lastStagedSubtitleText();
    m_diagnostics.lastStagedUtteranceId = shell->lastStagedUtteranceId();
    m_diagnostics.lastStagedPatchKind = shell->lastStagedPatchKind();
    m_diagnostics.lastStagedRevision = shell->lastStagedRevision();
    m_diagnostics.stagedCopyEnteredCommitGate = false;
    m_diagnostics.stagedCopyInRuntimePublisherPath = false;
    m_diagnostics.realSubtitleEventsConsumed = shell->receivedRealSubtitleEvents();
    m_diagnostics.runtimeProgressivePatchHandled = shell->handledProgressivePatchMetadata();
    return true;
}

bool OverlayHost::clearDiagnosticSubtitleShellStagedCopy(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    shell->clearStagedCommittedSubtitleCopy();
    ++m_diagnostics.stagedCommittedSubtitleCopyClearedCount;
    m_diagnostics.lastStagedSubtitleText.clear();
    m_diagnostics.lastStagedUtteranceId.clear();
    m_diagnostics.lastStagedPatchKind.clear();
    m_diagnostics.lastStagedRevision = 0;
    return true;
}

int OverlayHost::diagnosticSubtitleShellStagedCopyRenderCount(const QString &widgetId) const
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    return shell != nullptr ? shell->stagedCopyRenderCount() : 0;
}

bool OverlayHost::deliverDiagnosticShadowSubtitleCopy(const QString &widgetId,
                                                      const OverlayStagedCommittedSubtitleCopy &subtitle)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    if (!shell->deliverDiagnosticShadowSubtitleCopy(subtitle))
    {
        return false;
    }

    ++m_diagnostics.shadowSubtitleCopyAcceptedCount;
    m_diagnostics.shadowSubtitleCopyRenderedCount = shell->shadowSubtitleRenderCount();
    m_diagnostics.lastShadowSubtitleText = shell->lastShadowSubtitleText();
    m_diagnostics.lastShadowUtteranceId = shell->lastShadowUtteranceId();
    m_diagnostics.lastShadowPatchKind = shell->lastShadowPatchKind();
    m_diagnostics.lastShadowRevision = shell->lastShadowRevision();
    m_diagnostics.shadowCopyRewiredCommitGate = false;
    m_diagnostics.shadowPathInRuntimePublisherPath = false;
    m_diagnostics.realSubtitleEventsConsumed = shell->receivedRealSubtitleEvents();
    m_diagnostics.runtimeProgressivePatchHandled = shell->handledProgressivePatchMetadata();
    return true;
}

bool OverlayHost::clearDiagnosticShadowSubtitleCopy(const QString &widgetId)
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    if (shell == nullptr || shell->widgetType() != OverlayWidgetType::DiagnosticSubtitleShell)
    {
        return false;
    }

    shell->clearDiagnosticShadowSubtitleCopy();
    ++m_diagnostics.shadowSubtitleCopyClearedCount;
    m_diagnostics.lastShadowSubtitleText.clear();
    m_diagnostics.lastShadowUtteranceId.clear();
    m_diagnostics.lastShadowPatchKind.clear();
    m_diagnostics.lastShadowRevision = 0;
    return true;
}

int OverlayHost::diagnosticShadowSubtitleRenderCount(const QString &widgetId) const
{
    IOverlayWidget *widget = m_registry.widget(widgetId);
    auto *shell = dynamic_cast<OverlaySubtitleWidgetShell *>(widget);
    return shell != nullptr ? shell->shadowSubtitleRenderCount() : 0;
}

int OverlayHost::visibleWidgetCount() const
{
    int count = 0;
    for (const IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget != nullptr && widget->isVisible())
        {
            ++count;
        }
    }
    return count;
}

int OverlayHost::diagnosticVisibleWidgetCount() const
{
    int count = 0;
    for (const IOverlayWidget *widget : m_registry.widgetsInRegistrationOrder())
    {
        if (widget != nullptr && isDiagnosticWidgetType(widget->widgetType()) && widget->isVisible())
        {
            ++count;
        }
    }
    return count;
}

int OverlayHost::visibleHostSurfaceCount() const
{
    return visibleWidgetCount();
}

OverlayWidgetRegistry &OverlayHost::registry()
{
    return m_registry;
}

const OverlayWidgetRegistry &OverlayHost::registry() const
{
    return m_registry;
}

OverlayWidgetLayoutManager &OverlayHost::layoutManager()
{
    return m_layoutManager;
}

OverlayWidgetZOrderManager &OverlayHost::zOrderManager()
{
    return m_zOrderManager;
}

OverlayWidgetSettingsStore &OverlayHost::settingsStore()
{
    return m_settingsStore;
}

InputTransparencyController &OverlayHost::inputTransparencyController()
{
    return m_inputTransparencyController;
}

QStringList OverlayHost::widgetIdsInRegistrationOrder() const
{
    return m_registry.widgetIdsInRegistrationOrder();
}

bool OverlayHost::isProductionWidgetType(const OverlayWidgetType type)
{
    return type == OverlayWidgetType::Subtitle
        || type == OverlayWidgetType::FeedMini
        || type == OverlayWidgetType::QuestAssist
        || type == OverlayWidgetType::Nyra;
}

bool OverlayHost::isCurrentLaunchProductionWidgetType(const OverlayWidgetType type)
{
    return type == OverlayWidgetType::Subtitle
        || type == OverlayWidgetType::FeedMini
        || type == OverlayWidgetType::QuestAssist;
}

bool OverlayHost::isDiagnosticWidgetType(const OverlayWidgetType type)
{
    return type == OverlayWidgetType::DiagnosticShell
        || type == OverlayWidgetType::DiagnosticSubtitleShell
        || type == OverlayWidgetType::Debug
        || type == OverlayWidgetType::Probe;
}
