#pragma once

#include <QtGlobal>
#include <QString>

#include "core/types.h"

struct OverlayLogicalState
{
    QString overlayUnitId;
    QString utteranceId;
    QString progressiveChainId;
    qint64 sourceRevision = -1;
    QString logicalText;
    quint64 logicalTextHash = 0;
    QString paragraphPrefixText;
    QString paragraphOwnerKey;
    qint64 paragraphEpoch = -1;
};

struct OverlayPatchInput
{
    ProgressivePatchScope scope = ProgressivePatchScope::LogicalUtterance;
    QString overlayUnitId;
    QString utteranceId;
    QString progressiveChainId;
    qint64 sourceRevision = -1;
    qint64 baseRevision = -1;
    quint64 baseLogicalHash = 0;
    int stablePrefixLength = 0;
    int mutableTailStart = 0;
    int stablePrefixGraphemes = -1;
    QString patchKind;
    QString targetText;
    QString appendSuffix;
    QString replacementTail;
    QString paragraphOwnerKey;
    QString joiner;
};

struct OverlayPatchResult
{
    QString logicalText;
    QString renderedText;
    QString appendSuffix;
    QString replacementTail;
    QString action;
    QString reason;
    int stablePrefixLength = 0;
    int mutableTailStart = 0;
    bool baseVerified = false;
    bool baseMismatchFallback = false;
    bool paragraphRebaseApplied = false;
    bool paragraphRebaseSkipped = false;
    bool implicitParagraphRebaseBlocked = false;
    bool exactTargetApplied = false;
    bool invalidBoundaryFallback = false;
};

quint64 overlayLogicalTextHash(const QString &text);
bool overlayIsGraphemeBoundary(const QString &text, int offset);
int overlayCommonPrefixGraphemes(const QString &left, const QString &right);
OverlayPatchResult applyOverlayProgressivePatch(const OverlayLogicalState &state,
                                                const OverlayPatchInput &input);
