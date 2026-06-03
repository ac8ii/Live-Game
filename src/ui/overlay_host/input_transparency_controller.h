#pragma once

#include "ui/overlay_host/overlay_widget_descriptor.h"

enum class OverlayInputPolicyMode
{
    RuntimeTransparent,
    InteractiveTemporarilyAllowed,
    DebugInteractive
};

struct OverlayInputTransparencyPolicy
{
    bool transparentToInput = true;
    bool noFocus = true;
    bool topmost = true;
    bool interactive = false;
};

class InputTransparencyController final
{
public:
    OverlayInputTransparencyPolicy policyFor(const OverlayWidgetDescriptor &descriptor,
                                             OverlayInputPolicyMode mode = OverlayInputPolicyMode::RuntimeTransparent) const;
    bool defaultRuntimePolicyIsTransparentNoFocus(const OverlayWidgetDescriptor &descriptor) const;
};

