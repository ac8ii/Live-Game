#pragma once

#include <QRect>
#include <QString>

struct OverlayDualRenderComparisonInput
{
    QString productionText;
    QString shadowText;
    int productionRevision = 0;
    int shadowRevision = 0;
    QString productionPatchKind;
    QString shadowPatchKind;
    QRect productionGeometry;
    QRect shadowGeometry;
    int productionPublishCount = 0;
    int shadowRenderCount = 0;
    bool duplicateProductionOverlayDetected = false;
    bool focusSafe = false;
    bool inputTransparent = false;
    bool diagnosticOnly = true;
};

struct OverlayDualRenderComparisonResult
{
    bool textMatches = false;
    bool revisionMatches = false;
    bool patchKindMatches = false;
    bool geometrySeparated = false;
    bool subtitleAreaProtected = false;
    bool productionPublishCountExpected = false;
    bool shadowRenderCountExpected = false;
    bool duplicateProductionOverlayDetected = false;
    bool focusSafe = false;
    bool inputTransparent = false;
    bool diagnosticOnly = false;
};

class OverlayDualRenderComparison final
{
public:
    static OverlayDualRenderComparisonResult compare(const OverlayDualRenderComparisonInput &input);
};
