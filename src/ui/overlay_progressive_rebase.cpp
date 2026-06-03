#include "ui/overlay_progressive_rebase.h"

#include <QTextBoundaryFinder>

namespace
{
QString normalizedKind(const QString &kind)
{
    return kind.trimmed().toLower();
}

bool hasCompatibleBase(const OverlayLogicalState &state, const OverlayPatchInput &input)
{
    if (input.baseRevision >= 0 && state.sourceRevision >= 0 && input.baseRevision != state.sourceRevision)
    {
        return false;
    }
    if (input.baseLogicalHash != 0 && state.logicalTextHash != 0 && input.baseLogicalHash != state.logicalTextHash)
    {
        return false;
    }
    return true;
}

bool sameOwner(const OverlayLogicalState &state, const OverlayPatchInput &input)
{
    return !input.overlayUnitId.trimmed().isEmpty()
        && input.overlayUnitId.trimmed() == state.overlayUnitId.trimmed()
        && !input.progressiveChainId.trimmed().isEmpty()
        && input.progressiveChainId.trimmed() == state.progressiveChainId.trimmed()
        && !input.paragraphOwnerKey.trimmed().isEmpty()
        && input.paragraphOwnerKey.trimmed() == state.paragraphOwnerKey.trimmed();
}

int safePrefixLength(const QString &left, const QString &right)
{
    const int limit = qMin(left.size(), right.size());
    int index = 0;
    while (index < limit && left.at(index) == right.at(index))
    {
        ++index;
    }
    while (index > 0 && (!overlayIsGraphemeBoundary(left, index) || !overlayIsGraphemeBoundary(right, index)))
    {
        --index;
    }
    return index;
}
}

quint64 overlayLogicalTextHash(const QString &text)
{
    return static_cast<quint64>(qHash(text, 0x9e3779b9U));
}

bool overlayIsGraphemeBoundary(const QString &text, const int offset)
{
    if (offset < 0 || offset > text.size())
    {
        return false;
    }
    if (offset == 0 || offset == text.size())
    {
        return true;
    }

    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    finder.setPosition(offset);
    return finder.isAtBoundary();
}

int overlayCommonPrefixGraphemes(const QString &left, const QString &right)
{
    return safePrefixLength(left, right);
}

OverlayPatchResult applyOverlayProgressivePatch(const OverlayLogicalState &state,
                                                const OverlayPatchInput &input)
{
    OverlayPatchResult result;
    result.logicalText = input.targetText;
    result.renderedText = input.targetText;
    result.appendSuffix = input.appendSuffix;
    result.replacementTail = input.replacementTail;
    result.stablePrefixLength = qBound(0, input.stablePrefixLength, input.targetText.size());
    result.mutableTailStart = qBound(0, input.mutableTailStart, input.targetText.size());

    const QString kind = normalizedKind(input.patchKind);
    const bool visualPatch = kind == QStringLiteral("append_suffix")
        || kind == QStringLiteral("replace_tail")
        || kind == QStringLiteral("final_cleanup");
    const bool hasParagraphPrefix = !state.paragraphPrefixText.isEmpty();

    if (input.scope == ProgressivePatchScope::LogicalUtterance)
    {
        if (visualPatch && hasParagraphPrefix)
        {
            result.implicitParagraphRebaseBlocked = true;
            result.paragraphRebaseSkipped = true;
        }
    }
    else if (input.scope == ProgressivePatchScope::ParagraphComposite)
    {
        if (sameOwner(state, input) && hasCompatibleBase(state, input))
        {
            result.renderedText = state.paragraphPrefixText + input.joiner + input.targetText;
            result.paragraphRebaseApplied = true;
        }
        else
        {
            result.paragraphRebaseSkipped = true;
        }
    }

    if (kind == QStringLiteral("initial") || !visualPatch)
    {
        result.action = QStringLiteral("exact_target");
        result.reason = QStringLiteral("initial_or_non_visual_patch");
        result.exactTargetApplied = true;
        result.logicalText = input.targetText;
        return result;
    }

    result.baseVerified = hasCompatibleBase(state, input);
    if (!result.baseVerified)
    {
        result.baseMismatchFallback = true;
    }

    const QString currentLogical = state.logicalText;
    if (kind == QStringLiteral("append_suffix") || kind == QStringLiteral("final_cleanup"))
    {
        if (!currentLogical.isEmpty()
            && result.baseVerified
            && !input.appendSuffix.isEmpty()
            && overlayIsGraphemeBoundary(currentLogical, currentLogical.size()))
        {
            const QString appended = currentLogical + input.appendSuffix;
            if (appended == input.targetText)
            {
                result.logicalText = appended;
                result.renderedText = result.paragraphRebaseApplied
                    ? state.paragraphPrefixText + input.joiner + appended
                    : appended;
                result.stablePrefixLength = currentLogical.size();
                result.mutableTailStart = currentLogical.size();
                result.action = QStringLiteral("append_suffix");
                result.reason = QStringLiteral("base_verified");
                return result;
            }
        }

        const int prefixLength = safePrefixLength(currentLogical, input.targetText);
        result.stablePrefixLength = prefixLength;
        result.mutableTailStart = prefixLength;
        result.appendSuffix = input.targetText.mid(prefixLength);
        result.logicalText = input.targetText;
        result.renderedText = result.paragraphRebaseApplied
            ? state.paragraphPrefixText + input.joiner + input.targetText
            : input.targetText;
        result.action = QStringLiteral("exact_target");
        result.reason = result.baseMismatchFallback ? QStringLiteral("base_mismatch") : QStringLiteral("append_metadata_not_exact");
        result.exactTargetApplied = true;
        return result;
    }

    if (kind == QStringLiteral("replace_tail"))
    {
        const int requestedTailStart = input.mutableTailStart > 0 ? input.mutableTailStart : input.stablePrefixLength;
        if (!overlayIsGraphemeBoundary(currentLogical, requestedTailStart))
        {
            result.invalidBoundaryFallback = true;
        }
        else if (result.baseVerified && requestedTailStart >= 0 && requestedTailStart <= currentLogical.size())
        {
            const QString stablePrefix = currentLogical.left(requestedTailStart);
            const QString replaced = stablePrefix + input.replacementTail;
            if (replaced == input.targetText)
            {
                result.logicalText = replaced;
                result.renderedText = result.paragraphRebaseApplied
                    ? state.paragraphPrefixText + input.joiner + replaced
                    : replaced;
                result.stablePrefixLength = requestedTailStart;
                result.mutableTailStart = requestedTailStart;
                result.action = QStringLiteral("replace_tail");
                result.reason = QStringLiteral("base_verified");
                return result;
            }
        }

        const int prefixLength = safePrefixLength(currentLogical, input.targetText);
        result.stablePrefixLength = prefixLength;
        result.mutableTailStart = prefixLength;
        result.replacementTail = input.targetText.mid(prefixLength);
        result.logicalText = input.targetText;
        result.renderedText = result.paragraphRebaseApplied
            ? state.paragraphPrefixText + input.joiner + input.targetText
            : input.targetText;
        result.action = QStringLiteral("exact_target");
        result.reason = result.invalidBoundaryFallback
            ? QStringLiteral("invalid_grapheme_boundary")
            : (result.baseMismatchFallback ? QStringLiteral("base_mismatch") : QStringLiteral("replace_metadata_not_exact"));
        result.exactTargetApplied = true;
        return result;
    }

    result.action = QStringLiteral("exact_target");
    result.reason = QStringLiteral("unknown_visual_patch");
    result.exactTargetApplied = true;
    return result;
}
