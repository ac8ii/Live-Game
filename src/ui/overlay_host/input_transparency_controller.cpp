#include "ui/overlay_host/input_transparency_controller.h"

OverlayInputTransparencyPolicy InputTransparencyController::policyFor(const OverlayWidgetDescriptor &descriptor,
                                                                       const OverlayInputPolicyMode mode) const
{
    OverlayInputTransparencyPolicy policy;
    policy.topmost = true;

    switch (mode)
    {
    case OverlayInputPolicyMode::RuntimeTransparent:
        policy.transparentToInput = true;
        policy.noFocus = true;
        policy.interactive = false;
        break;
    case OverlayInputPolicyMode::InteractiveTemporarilyAllowed:
        policy.transparentToInput = !descriptor.interactiveAllowed;
        policy.noFocus = true;
        policy.interactive = descriptor.interactiveAllowed;
        break;
    case OverlayInputPolicyMode::DebugInteractive:
        policy.transparentToInput = false;
        policy.noFocus = false;
        policy.interactive = true;
        break;
    }

    return policy;
}

bool InputTransparencyController::defaultRuntimePolicyIsTransparentNoFocus(const OverlayWidgetDescriptor &descriptor) const
{
    const OverlayInputTransparencyPolicy policy = policyFor(descriptor, OverlayInputPolicyMode::RuntimeTransparent);
    return policy.transparentToInput && policy.noFocus && policy.topmost && !policy.interactive;
}

