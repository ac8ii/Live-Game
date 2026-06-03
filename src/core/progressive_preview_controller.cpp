#include "core/progressive_preview_controller.h"

#include <QDateTime>

#include "core/utility.h"

namespace
{

constexpr int kMinimumPreviewChars = 18;
constexpr int kMinimumPreviewWords = 3;
constexpr int kTerminalPreviewChars = 12;
constexpr int kTerminalPreviewWords = 2;
constexpr int kStrongPreviewChars = 28;
constexpr int kStrongPreviewWords = 5;
constexpr int kPreviewUpdateMinimumSpacingMs = 420;
constexpr int kMeaningfulGrowthMinimumChars = 6;
constexpr int kMeaningfulGrowthMinimumWords = 1;
constexpr int kMeaningfulTerminalCompletionMinimumChars = 4;
constexpr int kMeaningfulTerminalCompletionMinimumWords = 1;
constexpr int kMaximumPreviewRevisionsPerChain = 4;

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString normalizedChainKey(const QString &logicalRequestId)
{
    return logicalRequestId.trimmed().toCaseFolded();
}

bool isStrongTerminalPunctuation(const QChar character)
{
    return character == QLatin1Char('.')
        || character == QLatin1Char('!')
        || character == QLatin1Char('?')
        || character == QChar(0x061F)
        || character == QChar(0x2026);
}

bool endsWithEllipsis(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.endsWith(QStringLiteral("...")) || normalized.endsWith(QChar(0x2026));
}

bool isSoftContinuationPunctuation(const QChar character)
{
    return character == QLatin1Char(',')
        || character == QLatin1Char(':')
        || character == QLatin1Char(';')
        || character == QLatin1Char('-')
        || character == QChar(0x060C)
        || character == QChar(0x061B)
        || character == QChar(0x2013)
        || character == QChar(0x2014);
}

int simplifiedWordCount(const QString &text)
{
    const QString simplified = Utility::normalizeDisplayText(text);
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

QString firstComparableWord(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    const int separatorIndex = comparable.indexOf(QLatin1Char(' '));
    return separatorIndex < 0 ? comparable : comparable.left(separatorIndex);
}

bool isReactionCueWord(const QString &word)
{
    static const QStringList kReactionCueWords{
        QStringLiteral("ah"),
        QStringLiteral("aha"),
        QStringLiteral("eh"),
        QStringLiteral("fine"),
        QStringLiteral("hey"),
        QStringLiteral("hm"),
        QStringLiteral("hmm"),
        QStringLiteral("huh"),
        QStringLiteral("impossible"),
        QStringLiteral("no"),
        QStringLiteral("oh"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("uh"),
        QStringLiteral("um"),
        QStringLiteral("really"),
        QStringLiteral("right"),
        QStringLiteral("sure"),
        QStringLiteral("wait"),
        QStringLiteral("what"),
        QStringLiteral("whoa"),
        QStringLiteral("wow"),
        QStringLiteral("yes")
    };
    return kReactionCueWords.contains(word);
}

bool isDiscourseStarterWord(const QString &word)
{
    static const QStringList kDiscourseStarterWords{
        QStringLiteral("actually"),
        QStringLiteral("and"),
        QStringLiteral("anyway"),
        QStringLiteral("because"),
        QStringLiteral("but"),
        QStringLiteral("hey"),
        QStringLiteral("let"),
        QStringLiteral("lets"),
        QStringLiteral("listen"),
        QStringLiteral("look"),
        QStringLiteral("now"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("plus"),
        QStringLiteral("so"),
        QStringLiteral("still"),
        QStringLiteral("then"),
        QStringLiteral("wait"),
        QStringLiteral("well"),
        QStringLiteral("while")
    };
    return kDiscourseStarterWords.contains(word);
}

struct PreviewTraits
{
    int charCount = 0;
    int wordCount = 0;
    bool startsJoinPunctuation = false;
    bool endsStrongTerminal = false;
    bool endsSoftContinuation = false;
    bool tiny = false;
    bool reactionLike = false;
    bool discourseStarter = false;
    bool continuationLike = false;
};

PreviewTraits describePreviewText(const QString &text)
{
    PreviewTraits traits;
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return traits;
    }

    traits.charCount = normalized.size();
    traits.wordCount = simplifiedWordCount(normalized);

    const QChar first = normalized.front();
    const QChar last = normalized.back();
    const QString firstWord = firstComparableWord(normalized);
    traits.startsJoinPunctuation = !first.isLetterOrNumber();
    traits.endsStrongTerminal = isStrongTerminalPunctuation(last);
    traits.endsSoftContinuation = isSoftContinuationPunctuation(last);
    traits.tiny = traits.charCount < 10 || traits.wordCount <= 2;
    traits.discourseStarter = isDiscourseStarterWord(firstWord);
    traits.continuationLike = traits.startsJoinPunctuation || traits.discourseStarter;
    traits.reactionLike = traits.wordCount <= 3
        && isReactionCueWord(firstWord)
        && !traits.endsStrongTerminal
        && traits.charCount <= 18;
    return traits;
}

bool isPreviewWorthyText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const PreviewTraits traits = describePreviewText(normalized);
    if (traits.tiny || traits.reactionLike)
    {
        return false;
    }

    if (traits.charCount >= kStrongPreviewChars || traits.wordCount >= kStrongPreviewWords)
    {
        return true;
    }

    if (traits.endsStrongTerminal
        && traits.charCount >= kTerminalPreviewChars
        && traits.wordCount >= kTerminalPreviewWords)
    {
        return true;
    }

    return traits.charCount >= kMinimumPreviewChars
        && traits.wordCount >= kMinimumPreviewWords;
}

QStringList previewWords(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

QString joinPreviewWords(const QStringList &words, const int count)
{
    if (count <= 0 || words.isEmpty())
    {
        return QString();
    }

    return Utility::normalizeDisplayText(words.mid(0, qMin(count, words.size())).join(QLatin1Char(' ')));
}

QString trimTrailingUnstableTail(const QString &text, const int minimumWords)
{
    QString candidate = Utility::normalizeDisplayText(text);
    while (!candidate.isEmpty())
    {
        const PreviewTraits traits = describePreviewText(candidate);
        if ((!traits.endsSoftContinuation && !endsWithEllipsis(candidate))
            || simplifiedWordCount(candidate) <= minimumWords)
        {
            break;
        }

        QStringList words = previewWords(candidate);
        if (words.size() <= minimumWords)
        {
            break;
        }

        words.removeLast();
        candidate = Utility::normalizeDisplayText(words.join(QLatin1Char(' ')));
    }

    return candidate;
}

QString buildHeldBackPreviewPrefix(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return QString();
    }

    const PreviewTraits traits = describePreviewText(normalized);
    if (traits.tiny || traits.reactionLike)
    {
        return QString();
    }

    QString candidate = normalized;
    if (!traits.endsStrongTerminal)
    {
        QStringList words = previewWords(normalized);
        int holdBackWords = 1;
        if (traits.endsSoftContinuation || traits.continuationLike || traits.wordCount >= 7)
        {
            holdBackWords = 2;
        }

        if (words.size() <= holdBackWords)
        {
            return QString();
        }

        candidate = joinPreviewWords(words, words.size() - holdBackWords);
    }

    return trimTrailingUnstableTail(candidate, 2);
}

QString buildStablePrefixFromAgreement(const QString &previousText, const QString &currentText)
{
    const QStringList previousWords = previewWords(previousText);
    const QStringList currentWords = previewWords(currentText);
    if (previousWords.isEmpty() || currentWords.isEmpty())
    {
        return QString();
    }

    int commonWordCount = 0;
    while (commonWordCount < previousWords.size()
           && commonWordCount < currentWords.size()
           && previousWords.at(commonWordCount) == currentWords.at(commonWordCount))
    {
        ++commonWordCount;
    }

    if (commonWordCount <= 0)
    {
        return QString();
    }

    const PreviewTraits currentTraits = describePreviewText(Utility::normalizeDisplayText(currentText));
    int committedWordCount = commonWordCount;
    if (!currentTraits.endsStrongTerminal && committedWordCount > 2)
    {
        --committedWordCount;
    }

    if (committedWordCount <= 0)
    {
        return QString();
    }

    return trimTrailingUnstableTail(joinPreviewWords(currentWords, committedWordCount), 2);
}

QString comparableContinuationSuffix(const QString &previousText, const QString &currentText)
{
    const QString previousComparable = Utility::normalizeComparableText(previousText);
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    if (previousComparable.isEmpty()
        || currentComparable.isEmpty()
        || currentComparable.size() <= previousComparable.size()
        || !currentComparable.startsWith(previousComparable))
    {
        return QString();
    }

    return currentComparable.mid(previousComparable.size()).trimmed();
}

bool hasMeaningfulContinuationGrowth(const QString &previousText, const QString &currentText)
{
    const QString previousComparable = Utility::normalizeComparableText(previousText);
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    if (previousComparable.isEmpty()
        || currentComparable.isEmpty()
        || previousComparable == currentComparable)
    {
        return false;
    }

    const QString normalizedCurrent = Utility::normalizeDisplayText(currentText);
    const QString normalizedPrevious = Utility::normalizeDisplayText(previousText);
    const PreviewTraits currentTraits = describePreviewText(normalizedCurrent);
    const PreviewTraits previousTraits = describePreviewText(normalizedPrevious);
    const int deltaChars = currentTraits.charCount - previousTraits.charCount;
    const int deltaWords = currentTraits.wordCount - previousTraits.wordCount;
    const bool completionGain = !normalizedCurrent.isEmpty()
        && isStrongTerminalPunctuation(normalizedCurrent.back())
        && (normalizedPrevious.isEmpty() || !isStrongTerminalPunctuation(normalizedPrevious.back()))
        && (deltaChars >= kMeaningfulTerminalCompletionMinimumChars
            || deltaWords >= kMeaningfulTerminalCompletionMinimumWords);
    if (completionGain)
    {
        return true;
    }

    return deltaChars >= kMeaningfulGrowthMinimumChars
        || deltaWords >= kMeaningfulGrowthMinimumWords;
}

}

void ProgressivePreviewController::reset()
{
    m_chainStates.clear();
}

void ProgressivePreviewController::resetChain(const QString &logicalRequestId)
{
    const QString chainKey = normalizedChainKey(logicalRequestId);
    if (!chainKey.isEmpty())
    {
        m_chainStates.remove(chainKey);
    }
}

ProgressivePreviewController::PreviewDecision ProgressivePreviewController::evaluateInterim(const PreviewInput &input)
{
    PreviewDecision decision;
    const QString chainKey = normalizedChainKey(input.logicalRequestId);
    if (chainKey.isEmpty())
    {
        decision.reason = QStringLiteral("invalid_chain");
        return decision;
    }

    const QString normalizedText = Utility::normalizeDisplayText(input.sourceText);
    const QString comparableText = Utility::normalizeComparableText(normalizedText);
    if (normalizedText.isEmpty() || comparableText.isEmpty())
    {
        decision.reason = QStringLiteral("empty_source");
        return decision;
    }

    ChainState &state = m_chainStates[chainKey];
    if (input.sourceRevision > 0
        && state.lastObservedRevision > 0
        && input.sourceRevision < state.lastObservedRevision)
    {
        decision.reason = QStringLiteral("stale_revision");
        return decision;
    }

    const QString previousObservedText = state.lastObservedText;
    const qint64 nowMs = input.observedAtMs > 0 ? input.observedAtMs : currentWallClockMs();
    state.observedStableSinceMs = nowMs;
    state.lastObservedText = normalizedText;
    state.lastObservedComparableText = comparableText;
    state.lastObservedAtMs = nowMs;
    state.lastObservedRevision = qMax(state.lastObservedRevision, input.sourceRevision);

    QString previewCandidate;
    QString previewReason;
    if (!previousObservedText.isEmpty())
    {
        previewCandidate = buildStablePrefixFromAgreement(previousObservedText, normalizedText);
        if (!previewCandidate.isEmpty())
        {
            previewReason = QStringLiteral("stable_prefix_local_agreement");
        }
    }

    const bool hasQueuedPreview = !state.lastQueuedComparableText.isEmpty();
    if (!hasQueuedPreview && previewCandidate.isEmpty())
    {
        previewCandidate = buildHeldBackPreviewPrefix(normalizedText);
        if (!previewCandidate.isEmpty())
        {
            previewReason = QStringLiteral("stable_prefix_holdback_tail");
        }
    }

    if (previewCandidate.isEmpty() || !isPreviewWorthyText(previewCandidate))
    {
        decision.reason = QStringLiteral("source_not_preview_worthy");
        return decision;
    }

    const QString candidateComparable = Utility::normalizeComparableText(previewCandidate);
    if (candidateComparable.isEmpty())
    {
        decision.reason = QStringLiteral("empty_preview_candidate");
        return decision;
    }

    if (!hasQueuedPreview)
    {
        state.lastQueuedText = previewCandidate;
        state.lastQueuedComparableText = candidateComparable;
        state.lastQueuedAtMs = nowMs;
        state.queuedRevisionCount = 1;
        decision.shouldEmit = true;
        decision.previewText = previewCandidate;
        decision.reason = previewReason.isEmpty()
            ? QStringLiteral("progressive_initial_phrase")
            : previewReason;
        return decision;
    }

    if (candidateComparable == state.lastQueuedComparableText)
    {
        decision.reason = QStringLiteral("duplicate_preview_source");
        return decision;
    }

    if (!hasMeaningfulContinuationGrowth(state.lastQueuedText, previewCandidate))
    {
        decision.reason = QStringLiteral("no_meaningful_growth");
        return decision;
    }

    const qint64 spacingMs = state.lastQueuedAtMs > 0 ? qMax<qint64>(0, nowMs - state.lastQueuedAtMs) : kPreviewUpdateMinimumSpacingMs;
    const PreviewTraits queuedTraits = describePreviewText(state.lastQueuedText);
    const PreviewTraits candidateTraits = describePreviewText(previewCandidate);
    const bool completionGain = !queuedTraits.endsStrongTerminal && candidateTraits.endsStrongTerminal;
    if (spacingMs < kPreviewUpdateMinimumSpacingMs && !completionGain)
    {
        decision.reason = QStringLiteral("preview_spacing_guard");
        return decision;
    }

    if (state.queuedRevisionCount >= kMaximumPreviewRevisionsPerChain && !completionGain)
    {
        decision.reason = QStringLiteral("preview_revision_budget");
        return decision;
    }

    state.lastQueuedText = previewCandidate;
    state.lastQueuedComparableText = candidateComparable;
    state.lastQueuedAtMs = nowMs;
    ++state.queuedRevisionCount;
    decision.shouldEmit = true;
    decision.previewText = previewCandidate;
    decision.reason = completionGain
        ? QStringLiteral("stable_prefix_terminal_commit")
        : (previewReason.isEmpty()
               ? QStringLiteral("progressive_extension")
               : previewReason);
    return decision;
}
