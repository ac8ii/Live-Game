#include "ui/overlay_host/overlay_dual_render_comparison.h"

OverlayDualRenderComparisonResult OverlayDualRenderComparison::compare(
    const OverlayDualRenderComparisonInput &input)
{
    OverlayDualRenderComparisonResult result;
    result.textMatches = input.productionText == input.shadowText;
    result.revisionMatches = input.productionRevision == input.shadowRevision;
    result.patchKindMatches = input.productionPatchKind == input.shadowPatchKind;
    result.geometrySeparated = input.productionGeometry.isValid()
        && input.shadowGeometry.isValid()
        && !input.productionGeometry.intersects(input.shadowGeometry);
    result.subtitleAreaProtected = result.geometrySeparated;
    result.productionPublishCountExpected = input.productionPublishCount == 1;
    result.shadowRenderCountExpected = input.shadowRenderCount == 1;
    result.duplicateProductionOverlayDetected = input.duplicateProductionOverlayDetected;
    result.focusSafe = input.focusSafe;
    result.inputTransparent = input.inputTransparent;
    result.diagnosticOnly = input.diagnosticOnly;
    return result;
}
