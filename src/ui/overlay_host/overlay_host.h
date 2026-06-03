#pragma once

#include "ui/overlay_host/input_transparency_controller.h"
#include "ui/overlay_host/overlay_host_runtime_diagnostics.h"
#include "ui/overlay_host/overlay_subtitle_widget_shell.h"
#include "ui/overlay_host/overlay_widget_layout_manager.h"
#include "ui/overlay_host/overlay_widget_registry.h"
#include "ui/overlay_host/overlay_widget_settings_store.h"
#include "ui/overlay_host/overlay_widget_z_order_manager.h"

enum class OverlayHostProductionWidgetRegistrationResult
{
    BlockedInFoundationPhase,
    BlockedByPolicy,
    Registered,
    InvalidWidget
};

class OverlayHost final
{
public:
    bool initialize();
    void shutdown();
    bool isInitialized() const;

    void setFeatureFlagEnabledForDiagnostics(bool enabled);
    void setProductionRegistrationPolicyEnabled(bool enabled);
    void confirmPublisherPathUnchangedForDiagnostics(bool unchanged);
    void confirmOverlayWindowCanonicalForDiagnostics(bool canonical);
    void confirmQuestOverlayChangedForDiagnostics(bool changed);
    void beginManualSessionDiagnostics();
    void endManualSessionDiagnostics();
    void updateManualSessionTargetGeometry(const QRect &targetWindowRect,
                                           const QRect &screenGeometry,
                                           qreal devicePixelRatio = 1.0);
    OverlayHostRuntimeDiagnostics runtimeDiagnostics() const;

    OverlayWidgetRegistrationResult registerWidget(IOverlayWidget *widget);
    OverlayHostProductionWidgetRegistrationResult registerProductionWidget(IOverlayWidget *widget);
    OverlayWidgetRegistrationResult registerDiagnosticWidget(IOverlayWidget *widget);
    OverlayWidgetRegistrationResult registerDiagnosticSubtitleShell(IOverlayWidget *widget);
    bool initializeRegisteredWidgets();
    void shutdownRegisteredWidgets();
    void shutdownDiagnosticWidgets();

    void setTargetGeometry(const QRect &targetWindowRect, const QRect &screenGeometry, qreal devicePixelRatio = 1.0);
    OverlayLayoutResult updateWidgetGeometry(const QString &widgetId);
    OverlayLayoutResult computeDiagnosticGeometry(OverlayAnchor anchor, const QSize &preferredSize);
    bool setWidgetVisible(const QString &widgetId, bool visible);
    bool showProductionWidget(const QString &widgetId);
    bool hideProductionWidget(const QString &widgetId);
    bool showDiagnosticWidget(const QString &widgetId);
    bool hideDiagnosticWidget(const QString &widgetId);
    bool showDiagnosticSubtitleShell(const QString &widgetId);
    bool hideDiagnosticSubtitleShell(const QString &widgetId);
    bool diagnosticSubtitleShellVisible() const;
    void shutdownDiagnosticSubtitleShell();
    bool setDiagnosticSubtitleShellMockData(const QString &widgetId,
                                            const OverlayMockCommittedSubtitle &subtitle);
    bool clearDiagnosticSubtitleShellMockData(const QString &widgetId);
    int diagnosticSubtitleShellMockRenderCount(const QString &widgetId) const;
    bool setDiagnosticSubtitleShellStagedCopy(const QString &widgetId,
                                              const OverlayStagedCommittedSubtitleCopy &subtitle);
    bool clearDiagnosticSubtitleShellStagedCopy(const QString &widgetId);
    int diagnosticSubtitleShellStagedCopyRenderCount(const QString &widgetId) const;
    bool deliverDiagnosticShadowSubtitleCopy(const QString &widgetId,
                                             const OverlayStagedCommittedSubtitleCopy &subtitle);
    bool clearDiagnosticShadowSubtitleCopy(const QString &widgetId);
    int diagnosticShadowSubtitleRenderCount(const QString &widgetId) const;
    int visibleWidgetCount() const;
    int diagnosticVisibleWidgetCount() const;
    int visibleHostSurfaceCount() const;

    OverlayWidgetRegistry &registry();
    const OverlayWidgetRegistry &registry() const;
    OverlayWidgetLayoutManager &layoutManager();
    OverlayWidgetZOrderManager &zOrderManager();
    OverlayWidgetSettingsStore &settingsStore();
    InputTransparencyController &inputTransparencyController();

    QStringList widgetIdsInRegistrationOrder() const;

private:
    static bool isProductionWidgetType(OverlayWidgetType type);
    static bool isCurrentLaunchProductionWidgetType(OverlayWidgetType type);
    static bool isDiagnosticWidgetType(OverlayWidgetType type);

    bool m_initialized = false;
    bool m_productionRegistrationPolicyEnabled = false;
    OverlayLayoutContext m_layoutContext;
    OverlayHostRuntimeDiagnostics m_diagnostics;
    OverlayWidgetRegistry m_registry;
    OverlayWidgetLayoutManager m_layoutManager;
    OverlayWidgetZOrderManager m_zOrderManager;
    OverlayWidgetSettingsStore m_settingsStore;
    InputTransparencyController m_inputTransparencyController;
};
