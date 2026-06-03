#include "non_replaying_typewriter_composer.h"

NonReplayingTypewriterPatch NonReplayingTypewriterComposer::compose(const NonReplayingTypewriterInput &input) const
{
    NonReplayingTypewriterPatch patch;
    patch.displayText = input.newCandidate;

    if (input.candidateRevision > 0
        && input.previousRevision > 0
        && input.candidateRevision < input.previousRevision)
    {
        patch.kind = ProgressivePatchKind::RejectedStale;
        patch.reason = QStringLiteral("typewriter_rejected_stale_update");
        return patch;
    }

    if (input.previousDisplayed.isEmpty())
    {
        if (input.existingUtterance)
        {
            patch.kind = ProgressivePatchKind::DeferredMajorRewrite;
            patch.accepted = false;
            patch.stablePrefixLength = 0;
            patch.mutableTailStart = 0;
            patch.reason = QStringLiteral("typewriter_unexpected_initial_for_existing_utterance");
            return patch;
        }
        patch.kind = ProgressivePatchKind::Initial;
        patch.accepted = !input.newCandidate.trimmed().isEmpty();
        patch.stablePrefixLength = input.newCandidate.size();
        patch.mutableTailStart = 0;
        patch.appendSuffix = input.newCandidate;
        patch.reason = QStringLiteral("typewriter_initial_text");
        return patch;
    }

    if (input.previousDisplayed == input.newCandidate)
    {
        patch.kind = ProgressivePatchKind::NoChange;
        patch.displayText = input.previousDisplayed;
        patch.stablePrefixLength = input.stablePrefixLength;
        patch.mutableTailStart = input.previousDisplayed.size();
        patch.accepted = false;
        patch.reason = QStringLiteral("typewriter_no_change");
        return patch;
    }

    if (input.newCandidate.startsWith(input.previousDisplayed))
    {
        QString suffix = input.newCandidate.mid(input.previousDisplayed.size());
        if (suffix == input.newCandidate && !input.previousDisplayed.isEmpty())
        {
            suffix.clear();
        }
        const bool suffixReplaysPrefix = !input.previousDisplayed.isEmpty()
            && !suffix.isEmpty()
            && suffix.startsWith(input.previousDisplayed);
        if (suffixReplaysPrefix)
        {
            patch.prefixReplayBlocked = true;
            if (!input.finalUpdate)
            {
                patch.kind = ProgressivePatchKind::DeferredMajorRewrite;
                patch.displayText = input.previousDisplayed;
                patch.stablePrefixLength = input.stablePrefixLength;
                patch.mutableTailStart = input.stablePrefixLength;
                patch.reason = QStringLiteral("typewriter_prefix_replay_blocked");
                return patch;
            }
        }
        patch.kind = ProgressivePatchKind::AppendSuffix;
        patch.accepted = true;
        patch.appendSuffix = suffix;
        patch.stablePrefixLength = input.previousDisplayed.size();
        patch.mutableTailStart = input.previousDisplayed.size();
        patch.reason = QStringLiteral("typewriter_append_suffix");
        if (patch.appendSuffix.isEmpty()
            || patch.appendSuffix == input.newCandidate
            || (!input.previousDisplayed.isEmpty()
                && input.previousDisplayed + patch.appendSuffix != input.newCandidate))
        {
            patch.kind = ProgressivePatchKind::DeferredMajorRewrite;
            patch.accepted = false;
            patch.displayText = input.previousDisplayed;
            patch.appendSuffix.clear();
            patch.stablePrefixLength = input.stablePrefixLength;
            patch.mutableTailStart = input.stablePrefixLength;
            patch.reason = QStringLiteral("typewriter_prefix_replay_blocked");
            patch.prefixReplayBlocked = true;
        }
        return patch;
    }

    const int prefix = safeWordBoundaryPrefix(input.previousDisplayed,
                                              commonPrefixLength(input.previousDisplayed, input.newCandidate));
    const int minTailReplacePrefix = qMax(4, input.previousDisplayed.size() / 2);
    if (prefix >= minTailReplacePrefix)
    {
        patch.kind = ProgressivePatchKind::ReplaceTail;
        patch.accepted = true;
        patch.stablePrefixLength = prefix;
        patch.mutableTailStart = prefix;
        patch.replacementTail = input.newCandidate.mid(prefix);
        patch.reason = QStringLiteral("typewriter_replace_mutable_tail");
        return patch;
    }

    if (!input.finalUpdate)
    {
        patch.kind = ProgressivePatchKind::DeferredMajorRewrite;
        patch.displayText = input.previousDisplayed;
        patch.stablePrefixLength = input.stablePrefixLength;
        patch.mutableTailStart = input.stablePrefixLength;
        patch.reason = QStringLiteral("typewriter_defer_major_rewrite_until_final");
        return patch;
    }

    patch.kind = ProgressivePatchKind::ReplaceTail;
    patch.accepted = true;
    patch.stablePrefixLength = 0;
    patch.mutableTailStart = 0;
    patch.replacementTail = input.newCandidate;
    patch.reason = QStringLiteral("typewriter_replace_mutable_tail");
    return patch;
}

int NonReplayingTypewriterComposer::commonPrefixLength(const QString &a, const QString &b)
{
    const int limit = qMin(a.size(), b.size());
    int i = 0;
    while (i < limit && a.at(i) == b.at(i))
    {
        ++i;
    }
    return i;
}

int NonReplayingTypewriterComposer::safeWordBoundaryPrefix(const QString &text, const int prefixLength)
{
    int safe = qBound(0, prefixLength, text.size());
    while (safe > 0 && !text.at(safe - 1).isSpace())
    {
        --safe;
    }
    return safe > 0 ? safe : prefixLength;
}
