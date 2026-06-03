#include "translation/translation_context_builder.h"

#include <algorithm>
#include <QRegularExpression>
#include <QSet>
#include <QVector>

#include "core/utility.h"
#include "translation/proper_noun_engine.h"

namespace
{

constexpr int kPromptDialogueLineLimit = 140;
constexpr int kPromptProtectedTermHintLimit = 6;
constexpr int kPromptRelevantDialogueLimit = 2;
constexpr int kPromptContextPayloadLimit = 500;
constexpr int kPromptPrimaryContextLimit = 220;
constexpr int kPromptProtectedTermsLimit = 10;
constexpr int kPromptPreserveTermsLimit = 8;
constexpr int kPromptAllowedLatinTermsLimit = 8;
const QRegularExpression kProtectedTokenPattern(QStringLiteral("\\[\\[(?:NAME|TERM|CTX)_\\d+\\]\\]"));
const QRegularExpression kDialogueReferenceCuePattern(
    QStringLiteral("\\b(?:he|she|it|they|them|him|her|this|that|these|those|there|here|then|again|still|also|who|what|where|why|how|yes|no|okay|ok|wait)\\b"),
    QRegularExpression::CaseInsensitiveOption);

bool isLocalContextSource(const QString &source)
{
    return source.startsWith(QStringLiteral("local"), Qt::CaseInsensitive);
}

bool isAiAssistedContextSource(const QString &source)
{
    return source.startsWith(QStringLiteral("ai-assisted"), Qt::CaseInsensitive);
}

QStringList uniqueTermsInOrder(const QStringList &terms)
{
    QStringList filteredTerms;
    filteredTerms.reserve(terms.size());

    QSet<QString> seen;
    for (const QString &term : terms)
    {
        const QString trimmedTerm = term.trimmed();
        if (trimmedTerm.isEmpty())
        {
            continue;
        }

        const QString key = trimmedTerm.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            filteredTerms.append(trimmedTerm);
        }
    }

    return filteredTerms;
}

QStringList uniqueSortedTerms(QStringList terms)
{
    QStringList filteredTerms = uniqueTermsInOrder(terms);
    filteredTerms.sort(Qt::CaseInsensitive);
    return filteredTerms;
}

int simplifiedWordCount(const QString &text)
{
    const QString simplified = Utility::normalizeDisplayText(text);
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

bool hasStrongTerminalPunctuation(const QString &text)
{
    if (text.isEmpty())
    {
        return false;
    }

    const QChar last = text.back();
    return last == QLatin1Char('.')
        || last == QLatin1Char('!')
        || last == QLatin1Char('?')
        || last == QChar(0x061F)
        || last == QChar(0x2026);
}

bool containsComparableTerm(const QString &text, const QString &term)
{
    const QString normalizedTerm = Utility::normalizeComparableText(term);
    if (normalizedTerm.isEmpty())
    {
        return false;
    }

    const QString normalizedText = QStringLiteral(" %1 ").arg(Utility::normalizeComparableText(text));
    return normalizedText.contains(QStringLiteral(" %1 ").arg(normalizedTerm));
}

int sourceTermMatchIndex(const QString &sourceText, const QString &term)
{
    const QString trimmedTerm = term.trimmed();
    if (trimmedTerm.isEmpty())
    {
        return -1;
    }

    const int directIndex = sourceText.indexOf(trimmedTerm, 0, Qt::CaseInsensitive);
    if (directIndex >= 0)
    {
        return directIndex;
    }

    return containsComparableTerm(sourceText, trimmedTerm) ? (sourceText.size() + 1000) : -1;
}

QString truncateForPrompt(const QString &text, const int limit = kPromptDialogueLineLimit)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.size() <= limit)
    {
        return normalized;
    }

    return QStringLiteral("%1...").arg(normalized.left(qMax(0, limit - 3)).trimmed());
}

QString boundedPromptText(const QString &text, const int limit)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.size() <= limit)
    {
        return normalized;
    }
    return QStringLiteral("%1...").arg(normalized.left(qMax(0, limit - 3)).trimmed());
}

bool isShortOrFragmentaryLine(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const int wordCount = simplifiedWordCount(normalized);
    if (wordCount <= 4 || normalized.size() <= 20)
    {
        return true;
    }

    return (normalized.endsWith(QStringLiteral("..."))
            || normalized.endsWith(QChar(0x2026))
            || !hasStrongTerminalPunctuation(normalized))
        && wordCount <= 6
        && normalized.size() <= 36;
}

QStringList orderedTokenOutputsForPrompt(const PreparedTranslationContext &context)
{
    QStringList orderedTerms;
    QSet<QString> seenTerms;
    QSet<QString> consumedTokens;

    auto tokenIterator = kProtectedTokenPattern.globalMatch(context.preparedText);
    while (tokenIterator.hasNext())
    {
        const QString token = tokenIterator.next().captured(0);
        const QString mappedTerm = context.tokenOutputs.value(token).trimmed();
        if (mappedTerm.isEmpty())
        {
            continue;
        }

        consumedTokens.insert(token);
        const QString key = mappedTerm.toCaseFolded();
        if (!seenTerms.contains(key))
        {
            seenTerms.insert(key);
            orderedTerms.append(mappedTerm);
        }
    }

    QStringList remainingTokens = context.tokenOutputs.keys();
    remainingTokens.sort(Qt::CaseInsensitive);
    for (const QString &token : remainingTokens)
    {
        if (consumedTokens.contains(token))
        {
            continue;
        }

        const QString mappedTerm = context.tokenOutputs.value(token).trimmed();
        if (mappedTerm.isEmpty())
        {
            continue;
        }

        const QString key = mappedTerm.toCaseFolded();
        if (!seenTerms.contains(key))
        {
            seenTerms.insert(key);
            orderedTerms.append(mappedTerm);
        }
    }

    return orderedTerms;
}

QStringList prioritizedPromptTerms(const PreparedTranslationContext &context,
                                   const QStringList &terms,
                                   const QStringList &prefixTerms = {})
{
    struct MatchedTerm
    {
        int index = -1;
        QString term;
    };

    QStringList prioritized = uniqueTermsInOrder(prefixTerms);
    QSet<QString> seen;
    for (const QString &term : prioritized)
    {
        seen.insert(term.toCaseFolded());
    }

    QVector<MatchedTerm> matchedTerms;
    QStringList remainingTerms;
    for (const QString &term : uniqueTermsInOrder(terms))
    {
        const QString key = term.toCaseFolded();
        if (seen.contains(key))
        {
            continue;
        }

        const int matchIndex = sourceTermMatchIndex(context.sourceText, term);
        if (matchIndex >= 0)
        {
            matchedTerms.append(MatchedTerm{matchIndex, term});
            continue;
        }

        remainingTerms.append(term);
    }

    std::sort(matchedTerms.begin(), matchedTerms.end(), [](const MatchedTerm &left, const MatchedTerm &right) {
        if (left.index == right.index)
        {
            if (left.term.size() == right.term.size())
            {
                return left.term.compare(right.term, Qt::CaseInsensitive) < 0;
            }

            return left.term.size() > right.term.size();
        }

        return left.index < right.index;
    });
    remainingTerms.sort(Qt::CaseInsensitive);

    for (const MatchedTerm &matched : matchedTerms)
    {
        const QString key = matched.term.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            prioritized.append(matched.term);
        }
    }

    for (const QString &term : remainingTerms)
    {
        const QString key = term.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            prioritized.append(term);
        }
    }

    return prioritized;
}

QStringList currentLinePromptTerms(const PreparedTranslationContext &context,
                                   const QStringList &terms,
                                   const QStringList &prefixTerms = {})
{
    struct MatchedTerm
    {
        int index = -1;
        QString term;
    };

    QStringList relevantTerms = uniqueTermsInOrder(prefixTerms);
    QSet<QString> seen;
    for (const QString &term : relevantTerms)
    {
        seen.insert(term.toCaseFolded());
    }

    QVector<MatchedTerm> matchedTerms;
    for (const QString &term : uniqueTermsInOrder(terms))
    {
        const QString key = term.toCaseFolded();
        if (seen.contains(key))
        {
            continue;
        }

        const int matchIndex = sourceTermMatchIndex(context.sourceText, term);
        if (matchIndex >= 0)
        {
            matchedTerms.append(MatchedTerm{matchIndex, term});
        }
    }

    std::sort(matchedTerms.begin(), matchedTerms.end(), [](const MatchedTerm &left, const MatchedTerm &right) {
        if (left.index == right.index)
        {
            if (left.term.size() == right.term.size())
            {
                return left.term.compare(right.term, Qt::CaseInsensitive) < 0;
            }

            return left.term.size() > right.term.size();
        }

        return left.index < right.index;
    });

    for (const MatchedTerm &matched : matchedTerms)
    {
        const QString key = matched.term.toCaseFolded();
        if (!seen.contains(key))
        {
            seen.insert(key);
            relevantTerms.append(matched.term);
        }
    }

    return relevantTerms;
}

const QSet<QString> &dialogueStopWords()
{
    static const QSet<QString> stopWords{
        QStringLiteral("about"),
        QStringLiteral("after"),
        QStringLiteral("again"),
        QStringLiteral("around"),
        QStringLiteral("before"),
        QStringLiteral("could"),
        QStringLiteral("every"),
        QStringLiteral("from"),
        QStringLiteral("have"),
        QStringLiteral("into"),
        QStringLiteral("just"),
        QStringLiteral("like"),
        QStringLiteral("more"),
        QStringLiteral("need"),
        QStringLiteral("over"),
        QStringLiteral("some"),
        QStringLiteral("than"),
        QStringLiteral("that"),
        QStringLiteral("their"),
        QStringLiteral("there"),
        QStringLiteral("these"),
        QStringLiteral("they"),
        QStringLiteral("this"),
        QStringLiteral("those"),
        QStringLiteral("what"),
        QStringLiteral("when"),
        QStringLiteral("where"),
        QStringLiteral("which"),
        QStringLiteral("with"),
        QStringLiteral("would"),
        QStringLiteral("your")
    };

    return stopWords;
}

QStringList limitedTerms(QStringList terms, const int limit)
{
    if (limit > 0 && terms.size() > limit)
    {
        terms = terms.mid(0, limit);
    }

    return terms;
}

QStringList comparableDialogueTokens(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    if (comparable.isEmpty())
    {
        return {};
    }

    QStringList tokens;
    QSet<QString> seen;
    const QStringList rawTokens = comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &token : rawTokens)
    {
        if (token.size() < 4 || dialogueStopWords().contains(token))
        {
            continue;
        }

        if (!seen.contains(token))
        {
            seen.insert(token);
            tokens.append(token);
        }
    }

    return tokens;
}

int sharedComparableTokenCount(const QString &left, const QString &right)
{
    const QStringList leftTokens = comparableDialogueTokens(left);
    const QStringList rightTokens = comparableDialogueTokens(right);
    if (leftTokens.isEmpty() || rightTokens.isEmpty())
    {
        return 0;
    }

    QSet<QString> rightSet;
    rightSet.reserve(rightTokens.size());
    for (const QString &token : rightTokens)
    {
        rightSet.insert(token);
    }

    int matches = 0;
    for (const QString &token : leftTokens)
    {
        if (rightSet.contains(token))
        {
            ++matches;
        }
    }

    return matches;
}

int sharedProtectedTermCount(const QString &text, const QStringList &terms)
{
    int matches = 0;
    for (const QString &term : terms)
    {
        if (containsComparableTerm(text, term))
        {
            ++matches;
        }
    }

    return matches;
}

bool hasDialogueReferenceCue(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return !normalized.isEmpty() && kDialogueReferenceCuePattern.match(normalized).hasMatch();
}

QList<RecentDialogueContextItem> selectRelevantDialogueItems(const PreparedTranslationContext &context,
                                                             const SessionIntelligenceSnapshot &session)
{
    QList<RecentDialogueContextItem> selectedItems;
    if (session.recentDialogue.isEmpty())
    {
        return selectedItems;
    }

    const QString currentSource = Utility::normalizeDisplayText(context.sourceText);
    const QString currentComparable = Utility::normalizeComparableText(currentSource);
    if (currentComparable.isEmpty())
    {
        return selectedItems;
    }

    const QStringList relevantProtectedTerms = currentLinePromptTerms(
        context,
        context.protectedProperNouns + context.contextProtectedTerms + context.contextPreserveTerms,
        orderedTokenOutputsForPrompt(context));
    const bool cueDrivenCurrentLine = isShortOrFragmentaryLine(currentSource)
        || hasDialogueReferenceCue(currentSource);

    struct ScoredItem
    {
        RecentDialogueContextItem item;
        int score = 0;
    };

    QVector<ScoredItem> candidates;
    candidates.reserve(session.recentDialogue.size());
    for (const RecentDialogueContextItem &item : session.recentDialogue)
    {
        const QString priorSource = Utility::normalizeDisplayText(item.sourceText);
        const QString priorComparable = Utility::normalizeComparableText(priorSource);
        if (priorComparable.isEmpty() || priorComparable == currentComparable)
        {
            continue;
        }

        const int sharedProtectedTerms = sharedProtectedTermCount(priorSource, relevantProtectedTerms);
        const int sharedTokens = sharedComparableTokenCount(currentSource, priorSource);
        if (sharedProtectedTerms <= 0 && sharedTokens <= 0)
        {
            continue;
        }

        int score = (sharedProtectedTerms * 8) + (sharedTokens * 5);
        if (cueDrivenCurrentLine)
        {
            score += 2;
        }
        if (score > 0)
        {
            candidates.append(ScoredItem{item, score});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const ScoredItem &left, const ScoredItem &right) {
        if (left.score == right.score)
        {
            if (left.item.displayedAtMs == right.item.displayedAtMs)
            {
                return left.item.sourceText.compare(right.item.sourceText, Qt::CaseInsensitive) < 0;
            }

            return left.item.displayedAtMs > right.item.displayedAtMs;
        }

        return left.score > right.score;
    });

    const int minimumScore = cueDrivenCurrentLine ? 5 : 6;
    if (candidates.isEmpty() || candidates.first().score < minimumScore)
    {
        QList<RecentDialogueContextItem> recentItems = session.recentDialogue;
        std::sort(recentItems.begin(), recentItems.end(), [](const RecentDialogueContextItem &left,
                                                             const RecentDialogueContextItem &right) {
            return left.displayedAtMs > right.displayedAtMs;
        });
        for (const RecentDialogueContextItem &item : recentItems)
        {
            const QString priorComparable = Utility::normalizeComparableText(item.sourceText);
            if (priorComparable.isEmpty() || priorComparable == currentComparable)
            {
                continue;
            }
            selectedItems.prepend(item);
            if (selectedItems.size() >= kPromptRelevantDialogueLimit)
            {
                break;
            }
        }
        return selectedItems;
    }

    const int selectionCount = qMin(kPromptRelevantDialogueLimit, candidates.size());
    for (int index = 0; index < selectionCount; ++index)
    {
        selectedItems.append(candidates.at(index).item);
    }

    std::sort(selectedItems.begin(), selectedItems.end(), [](const RecentDialogueContextItem &left,
                                                             const RecentDialogueContextItem &right) {
        if (left.displayedAtMs == right.displayedAtMs)
        {
            return left.sourceText.compare(right.sourceText, Qt::CaseInsensitive) < 0;
        }

        return left.displayedAtMs < right.displayedAtMs;
    });

    return selectedItems;
}

QString normalizedComparableListKey(const QStringList &terms)
{
    QStringList normalizedTerms;
    QSet<QString> seen;
    for (const QString &term : terms)
    {
        const QString normalized = Utility::normalizeComparableText(term);
        if (normalized.isEmpty() || seen.contains(normalized))
        {
            continue;
        }

        seen.insert(normalized);
        normalizedTerms.append(normalized);
    }

    return normalizedTerms.join(QStringLiteral("|"));
}

}

TranslationContextBuilder::TranslationContextBuilder(const GamingContextEngine *contextEngine,
                                                     const ProperNounEngine *properNounEngine)
    : m_contextEngine(contextEngine)
    , m_properNounEngine(properNounEngine)
{
}

PreparedTranslationContext TranslationContextBuilder::buildPreparedContext(const QString &transcript,
                                                                          const GameContextSnapshot &gameContext) const
{
    PreparedTranslationContext context = m_contextEngine != nullptr
        ? m_contextEngine->prepareForTranslation(transcript)
        : PreparedTranslationContext{};
    if (context.sourceText.isEmpty())
    {
        context.sourceText = transcript;
    }
    if (context.preparedText.isEmpty())
    {
        context.preparedText = transcript;
    }

    context.activeGameId = gameContext.activeGameId;
    context.activeGameDisplayName = gameContext.activeGameDisplayName;
    context.gameContextSource = gameContext.contextSource;
    context.contextProtectedTerms = uniqueSortedTerms(gameContext.protectedTerms);
    context.contextPreserveTerms = uniqueSortedTerms(gameContext.preserveTerms);
    context.allowedLatinTerms = uniqueSortedTerms(gameContext.allowedLatinTerms);

    if (m_properNounEngine != nullptr)
    {
        m_properNounEngine->protectContext(&context);
    }
    if (context.preparedText.trimmed().isEmpty())
    {
        context.preparedText = context.sourceText;
    }

    return context;
}

TranslationRequest TranslationContextBuilder::buildTranslationRequest(const TranslationRequestBuildInput &input) const
{
    TranslationRequest request;
    request.requestId = input.requestId;
    request.logicalRequestId = input.logicalRequestId;
    request.turnId = input.turnId;
    request.segmentLineageId = input.segmentLineageId;
    request.speakerId = input.speakerId;
    request.speakerSlot = input.speakerSlot;
    request.sourceRevision = input.sourceRevision;
    request.preview = input.earlyPreview;
    request.chainSequence = input.sequence;
    request.createdAtMs = input.createdAtMs;
    request.segmentOpenedAtMs = input.segmentOpenedAtMs;
    request.segmentEmittedAtMs = input.segmentEmittedAtMs;
    request.windowEndMs = input.windowEndMs;
    request.sttCompletedAtMs = input.sttCompletedAtMs;
    request.sourceGateUnitId = input.sourceGateUnitId;
    request.sourceGateCandidateId = input.sourceGateCandidateId;
    request.sourceGateSupersededCandidateId = input.sourceGateSupersededCandidateId;
    request.subtitleUnitId = input.subtitleUnitId;
    request.sourceGateLogicalUnitId = input.sourceGateLogicalUnitId;
    request.revisionId = input.revisionId;
    request.revisionKind = input.revisionKind;
    request.sourceMaturity = input.sourceMaturity;
    request.supersedesRevisionId = input.supersedesRevisionId;
    request.speechEpochId = input.speechEpochId;
    request.sourceSequenceId = input.sourceSequenceId;
    request.commitKind = input.commitKind;
    request.isBounded = input.isBounded;
    request.sourceTextHash = input.sourceTextHash;
    request.utteranceId = input.utteranceId;
    request.authoritySourceRevision = input.authoritySourceRevision;
    request.authoritySourceHash = input.authoritySourceHash;
    request.completenessLevel = input.completenessLevel;
    request.provisionalSource = input.provisionalSource;
    request.deepDialogueMode = input.deepDialogueMode;
    request.standaloneShortSource = input.standaloneShortSource;
    request.parentSourceSequenceId = input.parentSourceSequenceId;
    request.replacesSourceSequenceId = input.replacesSourceSequenceId;
    request.sourceConfidence = input.sourceConfidence;
    request.sourceQualityReasons = input.sourceQualityReasons;
    request.sourceNoiseRisk = input.sourceNoiseRisk;
    request.sourceArtifactRisk = input.sourceArtifactRisk;
    request.sourceArtifactFlags = input.sourceArtifactFlags;
    request.preparedText = input.context.preparedText;
    request.contextHint = boundedPromptText(buildPrimaryTranslationContextHint(input.context),
                                            kPromptPrimaryContextLimit);
    request.dialogueContextBlock = boundedPromptText(
        buildRecentDialogueContextBlock(input.context, input.intelligence.session),
        qMax(0, kPromptContextPayloadLimit - request.contextHint.size()));
    request.glossaryPrompt = input.context.glossaryPrompt;

    const QStringList tokenDrivenTerms = orderedTokenOutputsForPrompt(input.context);
    request.protectedTerms = limitedTerms(
        currentLinePromptTerms(input.context,
                               input.context.tokenOutputs.values()
                                   + input.context.protectedProperNouns
                                   + input.context.contextProtectedTerms
                                   + input.context.contextPreserveTerms,
                               tokenDrivenTerms),
        kPromptProtectedTermsLimit);
    request.preserveTerms = limitedTerms(currentLinePromptTerms(input.context,
                                                               input.context.contextPreserveTerms),
                                         kPromptPreserveTermsLimit);
    request.allowedLatinTerms = limitedTerms(currentLinePromptTerms(input.context,
                                                                    input.context.allowedLatinTerms),
                                             kPromptAllowedLatinTermsLimit);
    if (input.gameMemoryPromptContextEnabled
        && !input.gameMemoryPromptPayloadText.trimmed().isEmpty())
    {
        request.gameMemoryPromptContextEnabled = true;
        request.gameMemoryPromptPayloadText = input.gameMemoryPromptPayloadText.trimmed();
        request.gameMemoryPromptPayloadEmittedCount =
            qMax(0, input.gameMemoryPromptPayloadEmittedCount);
    }
    request.targetLanguage = input.targetLanguage;
    request.model = input.model;
    request.modelExplicitlyProvided = input.modelExplicitlyProvided;
    request.timeoutMs = input.timeoutMs;
    return request;
}

QString TranslationContextBuilder::buildConsistencyKey(const TranslationRequestBuildInput &input) const
{
    const QStringList tokenDrivenTerms = orderedTokenOutputsForPrompt(input.context);
    const QStringList protectedTerms = limitedTerms(
        currentLinePromptTerms(input.context,
                               input.context.tokenOutputs.values()
                                   + input.context.protectedProperNouns
                                   + input.context.contextProtectedTerms
                                   + input.context.contextPreserveTerms,
                               tokenDrivenTerms),
        kPromptProtectedTermsLimit);
    const QStringList preserveTerms = limitedTerms(currentLinePromptTerms(input.context,
                                                                          input.context.contextPreserveTerms),
                                                   kPromptPreserveTermsLimit);
    const QStringList allowedLatinTerms = limitedTerms(currentLinePromptTerms(input.context,
                                                                          input.context.allowedLatinTerms),
                                                       kPromptAllowedLatinTermsLimit);

    QStringList dialogueSources;
    const QList<RecentDialogueContextItem> dialogueItems = selectRelevantDialogueItems(input.context,
                                                                                       input.intelligence.session);
    dialogueSources.reserve(dialogueItems.size());
    for (const RecentDialogueContextItem &item : dialogueItems)
    {
        const QString normalized = Utility::normalizeComparableText(item.sourceText);
        if (!normalized.isEmpty())
        {
            dialogueSources.append(normalized);
        }
    }

    const QString memoryKey = input.gameMemoryPromptContextEnabled
        ? Utility::normalizeComparableText(input.gameMemoryPromptPayloadText)
        : QString();

    return QStringLiteral("lang=%1||game=%2||source=%3||prepared=%4||protected=%5||preserve=%6||latin=%7||dialogue=%8||memory=%9")
        .arg(Utility::normalizeComparableText(input.targetLanguage),
             Utility::normalizeComparableText(input.context.activeGameId),
             Utility::normalizeComparableText(input.context.sourceText),
             Utility::normalizeComparableText(input.context.preparedText),
             normalizedComparableListKey(protectedTerms),
             normalizedComparableListKey(preserveTerms),
             normalizedComparableListKey(allowedLatinTerms),
             normalizedComparableListKey(dialogueSources),
             memoryKey);
}

QString TranslationContextBuilder::buildTerminologyHint(const PreparedTranslationContext &context,
                                                        const ProductBehaviorPolicy &policy) const
{
    const QStringList preservedTerms = limitedTerms(
        currentLinePromptTerms(context,
                               context.tokenOutputs.values()
                                   + context.contextProtectedTerms
                                   + context.contextPreserveTerms,
                               orderedTokenOutputsForPrompt(context)),
        kPromptProtectedTermsLimit);

    QStringList lines;
    if (!preservedTerms.isEmpty())
    {
        lines.append(preservedTerms.join(QStringLiteral(", ")));
    }

    switch (policy.preferences.terminologyPriority)
    {
    case TerminologyPriority::Readability:
        lines.append(QStringLiteral("Preference: keep protected terms exact, but favor readable Arabic around them."));
        break;
    case TerminologyPriority::Balanced:
        lines.append(QStringLiteral("Preference: balance natural Arabic with terminology preservation."));
        break;
    case TerminologyPriority::PreserveLore:
        lines.append(QStringLiteral("Preference: keep lore terms, factions, and world terminology maximally unchanged."));
        break;
    }

    if (policy.preserveLoreBias)
    {
        lines.append(QStringLiteral("Mode bias: preserve lore-heavy wording conservatively."));
    }
    else if (policy.readabilityBias)
    {
        lines.append(QStringLiteral("Mode bias: prefer natural subtitle phrasing when terms stay safe."));
    }

    return lines.join(QLatin1Char('\n')).trimmed();
}

QString TranslationContextBuilder::buildPrimaryTranslationContextHint(const PreparedTranslationContext &context) const
{
    const QString gameLabel = !context.activeGameDisplayName.trimmed().isEmpty()
        ? context.activeGameDisplayName.trimmed()
        : context.activeGameId.trimmed();

    QString sourceLabel;
    if (isLocalContextSource(context.gameContextSource))
    {
        sourceLabel = QStringLiteral("profile-backed");
    }
    else if (isAiAssistedContextSource(context.gameContextSource))
    {
        sourceLabel = QStringLiteral("AI-assisted");
    }
    else if (!context.gameContextSource.trimmed().isEmpty()
             && context.gameContextSource.compare(QStringLiteral("unknown"), Qt::CaseInsensitive) != 0)
    {
        sourceLabel = context.gameContextSource.trimmed();
    }

    QStringList lines;
    if (!gameLabel.isEmpty())
    {
        Q_UNUSED(sourceLabel);
        lines.append(QStringLiteral("Game: %1.").arg(gameLabel));
    }

    const QStringList relevantProtectedTerms = currentLinePromptTerms(context,
                                                                      context.protectedProperNouns
                                                                          + context.contextProtectedTerms
                                                                          + context.contextPreserveTerms,
                                                                      orderedTokenOutputsForPrompt(context));
    if (!relevantProtectedTerms.isEmpty())
    {
        lines.append(QStringLiteral("Current terms: %1")
                         .arg(relevantProtectedTerms.mid(0, kPromptProtectedTermHintLimit).join(QStringLiteral(", "))));
    }

    if (isShortOrFragmentaryLine(context.sourceText))
    {
        lines.append(QStringLiteral("Short/partial source: keep Arabic brief and do not guess missing speech."));
    }
    else if (!gameLabel.isEmpty() || !relevantProtectedTerms.isEmpty())
    {
        lines.append(QStringLiteral("Context is advisory only; current source wins."));
    }

    return boundedPromptText(lines.join(QLatin1Char('\n')).trimmed(), kPromptPrimaryContextLimit);
}

QString TranslationContextBuilder::buildRecentDialogueContextBlock(const PreparedTranslationContext &context,
                                                                   const SessionIntelligenceSnapshot &session) const
{
    const QList<RecentDialogueContextItem> relevantItems = selectRelevantDialogueItems(context, session);
    if (relevantItems.isEmpty())
    {
        return QString();
    }

    QStringList lines;
    lines.append(QStringLiteral("Recent accepted dialogue for pronouns/tone/terms only:"));
    for (const RecentDialogueContextItem &item : relevantItems)
    {
        lines.append(QStringLiteral("Source: %1").arg(truncateForPrompt(item.sourceText, 100)));
        if (!item.translatedText.trimmed().isEmpty())
        {
            lines.append(QStringLiteral("Arabic: %1").arg(truncateForPrompt(item.translatedText, 100)));
        }
    }
    lines.append(QStringLiteral("Ignore if unrelated; do not add story details."));
    return boundedPromptText(lines.join(QLatin1Char('\n')).trimmed(), kPromptContextPayloadLimit);
}




