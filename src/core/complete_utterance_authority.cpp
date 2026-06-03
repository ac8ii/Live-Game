#include "core/complete_utterance_authority.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include "core/logging.h"
#include "core/utility.h"

namespace
{

const QString kLogCategory = QStringLiteral("SubtitleTiming");

QString actionName(const CompleteUtteranceAuthority::Action action)
{
    switch (action)
    {
    case CompleteUtteranceAuthority::Action::Held:
        return QStringLiteral("held");
    case CompleteUtteranceAuthority::Action::Accepted:
        return QStringLiteral("accepted");
    case CompleteUtteranceAuthority::Action::Promoted:
        return QStringLiteral("promoted");
    case CompleteUtteranceAuthority::Action::CorrectionPromoted:
        return QStringLiteral("correction_promoted");
    case CompleteUtteranceAuthority::Action::DowngradeBlocked:
        return QStringLiteral("downgrade_blocked");
    case CompleteUtteranceAuthority::Action::DuplicateIgnored:
        return QStringLiteral("duplicate_ignored");
    }
    return QStringLiteral("unknown");
}

QStringList wordsOf(const QString &text)
{
    return CompleteUtteranceAuthority::normalized(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool hasTerminalPunctuation(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
    {
        return false;
    }
    const QChar last = trimmed.back();
    return last == QLatin1Char('.') || last == QLatin1Char('!') || last == QLatin1Char('?')
        || last == QChar(0x061F) || last == QChar(0x06D4);
}

bool containsAnyMarker(const QString &normalizedText, const QStringList &markers)
{
    for (const QString &marker : markers)
    {
        const QString normalizedMarker = CompleteUtteranceAuthority::normalized(marker);
        if (!normalizedMarker.isEmpty()
            && normalizedText.contains(QStringLiteral(" %1 ").arg(normalizedMarker)))
        {
            return true;
        }
    }
    return false;
}

} // namespace

QString CompleteUtteranceAuthority::normalized(const QString &text)
{
    QString value = Utility::normalizeComparableText(text);
    value.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}\\s]+")), QStringLiteral(" "));
    value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return value.trimmed();
}

QString CompleteUtteranceAuthority::sourceHashFor(const QString &text)
{
    const QString clean = Utility::normalizeDisplayText(text);
    return QString::fromLatin1(QCryptographicHash::hash(clean.toUtf8(), QCryptographicHash::Sha1)
                                   .toHex()
                                   .left(16));
}

int CompleteUtteranceAuthority::wordCount(const QString &text)
{
    return wordsOf(text).size();
}

int CompleteUtteranceAuthority::clauseCount(const QString &text)
{
    const QString clean = Utility::normalizeDisplayText(text);
    if (clean.isEmpty())
    {
        return 0;
    }

    int count = 1;
    count += clean.count(QLatin1Char(','));
    count += clean.count(QLatin1Char(';'));
    count += clean.count(QLatin1Char(':'));
    count += clean.count(QRegularExpression(QStringLiteral("\\s+(but|because|before|after|although|if|when|while|then|and)\\s+"),
                                            QRegularExpression::CaseInsensitiveOption));
    return qBound(1, count, 12);
}

bool CompleteUtteranceAuthority::isStandaloneShortCommand(const QString &text)
{
    const QString clean = Utility::normalizeDisplayText(text);
    const QString comparable = normalized(clean);
    if (comparable.isEmpty())
    {
        return false;
    }
    if (clean.endsWith(QStringLiteral("...")) || clean.contains(QChar(0x2026)))
    {
        return false;
    }

    static const QSet<QString> kCommands = {
        QStringLiteral("run"),
        QStringLiteral("wait"),
        QStringLiteral("stop"),
        QStringLiteral("no"),
        QStringLiteral("yes"),
        QStringLiteral("okay"),
        QStringLiteral("ok"),
        QStringLiteral("help"),
        QStringLiteral("go"),
        QStringLiteral("come"),
        QStringLiteral("move"),
        QStringLiteral("hide"),
        QStringLiteral("duck"),
        QStringLiteral("listen"),
        QStringLiteral("look"),
        QStringLiteral("now"),
        QStringLiteral("quick"),
        QStringLiteral("hurry"),
        QStringLiteral("thanks"),
        QStringLiteral("sorry")
    };

    if (kCommands.contains(comparable))
    {
        return true;
    }

    const QStringList words = comparable.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    static const QSet<QString> kImperativeStarts = {
        QStringLiteral("go"),
        QStringLiteral("run"),
        QStringLiteral("wait"),
        QStringLiteral("stop"),
        QStringLiteral("help"),
        QStringLiteral("open"),
        QStringLiteral("close"),
        QStringLiteral("hold"),
        QStringLiteral("move"),
        QStringLiteral("come"),
        QStringLiteral("take"),
        QStringLiteral("bring"),
        QStringLiteral("reload"),
        QStringLiteral("cover"),
        QStringLiteral("look"),
        QStringLiteral("listen"),
        QStringLiteral("hide"),
        QStringLiteral("attack"),
        QStringLiteral("fall"),
        QStringLiteral("stay"),
        QStringLiteral("light"),
        QStringLiteral("tell")
    };
    if (words.size() <= 4
        && hasTerminalPunctuation(clean)
        && kImperativeStarts.contains(words.value(0)))
    {
        return true;
    }

    return words.size() <= 2
        && hasTerminalPunctuation(clean)
        && (clean.endsWith(QLatin1Char('!')) || clean.endsWith(QLatin1Char('?')))
        && kCommands.contains(words.value(0));
}

QStringList CompleteUtteranceAuthority::presentTerms(const QString &text, const QStringList &terms)
{
    QStringList present;
    const QString comparable = normalized(text);
    for (const QString &term : terms)
    {
        const QString normalizedTerm = normalized(term);
        if (!normalizedTerm.isEmpty()
            && comparable.contains(QStringLiteral(" %1 ").arg(normalizedTerm).trimmed()))
        {
            present.append(term.trimmed());
        }
    }
    present.removeAll(QString());
    present.removeDuplicates();
    return present;
}

bool CompleteUtteranceAuthority::containsSubsequence(const QStringList &larger, const QStringList &smaller)
{
    if (smaller.isEmpty() || larger.size() < smaller.size())
    {
        return false;
    }

    int cursor = 0;
    for (const QString &word : larger)
    {
        if (word == smaller.at(cursor))
        {
            ++cursor;
            if (cursor == smaller.size())
            {
                return true;
            }
        }
    }
    return false;
}

bool CompleteUtteranceAuthority::isFullerThan(const QString &candidate,
                                              const QString &previous,
                                              const QStringList &candidateTerms,
                                              const QStringList &previousTerms,
                                              QString *reason)
{
    const QString normalizedCandidate = normalized(candidate);
    const QString normalizedPrevious = normalized(previous);
    const QStringList candidateWords = normalizedCandidate.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList previousWords = normalizedPrevious.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (candidateWords.size() > previousWords.size() + 2)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("word_growth");
        }
        return true;
    }
    if (candidate.size() > previous.size() + 12)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("char_growth");
        }
        return true;
    }
    if (!normalizedPrevious.isEmpty()
        && (normalizedCandidate.startsWith(normalizedPrevious + QLatin1Char(' '))
            || normalizedCandidate.endsWith(QLatin1Char(' ') + normalizedPrevious)
            || containsSubsequence(candidateWords, previousWords))
        && candidateWords.size() >= previousWords.size() + 2)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("contains_previous_with_addition");
        }
        return true;
    }

    static const QStringList kClauseMarkers = {
        QStringLiteral("but"),
        QStringLiteral("because"),
        QStringLiteral("before"),
        QStringLiteral("after"),
        QStringLiteral("although"),
        QStringLiteral("if"),
        QStringLiteral("when"),
        QStringLiteral("while"),
        QStringLiteral("then"),
        QStringLiteral("and")
    };
    if (candidateWords.size() > previousWords.size()
        && containsAnyMarker(QStringLiteral(" %1 ").arg(normalizedCandidate), kClauseMarkers)
        && !containsAnyMarker(QStringLiteral(" %1 ").arg(normalizedPrevious), kClauseMarkers))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("adds_clause_marker");
        }
        return true;
    }

    if (!hasTerminalPunctuation(previous) && hasTerminalPunctuation(candidate)
        && candidateWords.size() >= previousWords.size())
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("completes_unfinished_phrase");
        }
        return true;
    }

    QSet<QString> previousTermSet;
    for (const QString &term : previousTerms)
    {
        previousTermSet.insert(term);
    }
    for (const QString &term : candidateTerms)
    {
        if (!previousTermSet.contains(term))
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("adds_named_or_lore_term");
            }
            return true;
        }
    }

    return false;
}

bool CompleteUtteranceAuthority::isLikelyCorrection(const QString &candidate,
                                                    const QString &previous,
                                                    const QStringList &candidateTerms,
                                                    const QStringList &previousTerms,
                                                    QString *reason)
{
    const QStringList candidateWords = wordsOf(candidate);
    const QStringList previousWords = wordsOf(previous);
    if (candidateWords.isEmpty() || previousWords.isEmpty())
    {
        return false;
    }
    if (qAbs(candidateWords.size() - previousWords.size()) > 2
        || qAbs(candidate.size() - previous.size()) > 20)
    {
        return false;
    }

    int shared = 0;
    QSet<QString> previousSet;
    for (const QString &word : previousWords)
    {
        previousSet.insert(word);
    }
    for (const QString &word : candidateWords)
    {
        if (previousSet.contains(word))
        {
            ++shared;
        }
    }
    const double sharedRatio = static_cast<double>(shared) / static_cast<double>(qMax(1, previousWords.size()));
    if (sharedRatio >= 0.65)
    {
        if (candidateTerms.size() > previousTerms.size())
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("proper_name_correction");
            }
            return true;
        }
        if (normalized(candidate) != normalized(previous))
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("same_meaning_spelling_correction");
            }
            return true;
        }
    }
    return false;
}

bool CompleteUtteranceAuthority::isDangerouslyShort(const SourceCandidate &candidate, QString *reason)
{
    const QString text = Utility::normalizeDisplayText(candidate.sourceText);
    const int words = wordCount(text);
    if (words > 3 || isStandaloneShortCommand(text))
    {
        return false;
    }

    const bool longAudioForFewWords = candidate.audioDurationMs >= 1300;
    const bool activeOrLikelyContinues = candidate.rolling
        || candidate.continuation
        || !candidate.finalCandidate
        || longAudioForFewWords
        || !hasTerminalPunctuation(text);
    if (!activeOrLikelyContinues)
    {
        return false;
    }

    if (reason != nullptr)
    {
        *reason = hasTerminalPunctuation(text)
            ? QStringLiteral("short_non_command_recent_or_long_audio")
            : QStringLiteral("short_non_command_no_terminal");
    }
    return true;
}

bool CompleteUtteranceAuthority::shouldUseDeepDialogueMode(const QString &sourceText, const QStringList &terms)
{
    const QString normalizedSource = QStringLiteral(" %1 ").arg(normalized(sourceText));
    if (sourceText.size() >= 120 || wordCount(sourceText) >= 22 || clauseCount(sourceText) >= 3)
    {
        return true;
    }
    if (!presentTerms(sourceText, terms).isEmpty())
    {
        return true;
    }
    if (sourceText.contains(QStringLiteral("[[NAME_"), Qt::CaseInsensitive)
        || sourceText.contains(QStringLiteral("[[TERM_"), Qt::CaseInsensitive))
    {
        return true;
    }
    const QRegularExpression properNounPattern(QStringLiteral("\\b[A-Z][a-z]{2,}\\b"));
    int properNounCount = 0;
    auto properIt = properNounPattern.globalMatch(sourceText);
    while (properIt.hasNext())
    {
        const QString token = properIt.next().captured(0);
        if (token != QStringLiteral("The") && token != QStringLiteral("This") && token != QStringLiteral("That"))
        {
            ++properNounCount;
        }
        if (properNounCount >= 2)
        {
            return true;
        }
    }

    static const QStringList kDeepMarkers = {
        QStringLiteral("because"),
        QStringLiteral("although"),
        QStringLiteral("if"),
        QStringLiteral("when"),
        QStringLiteral("before"),
        QStringLiteral("after"),
        QStringLiteral("never meant"),
        QStringLiteral("designed to"),
        QStringLiteral("inherited"),
        QStringLiteral("betrayal"),
        QStringLiteral("memory"),
        QStringLiteral("kingdom"),
        QStringLiteral("ruins"),
        QStringLiteral("save"),
        QStringLiteral("disappeared")
    };
    for (const QString &marker : kDeepMarkers)
    {
        if (normalizedSource.contains(QStringLiteral(" %1 ").arg(normalized(marker))))
        {
            return true;
        }
    }
    return false;
}

bool CompleteUtteranceAuthority::isDeepDialogueOutputStructurallyComplete(const QString &sourceText,
                                                                          const QString &outputText,
                                                                          const QStringList &protectedTerms,
                                                                          QString *reason)
{
    const int sourceWords = wordCount(sourceText);
    const int outputWords = Utility::normalizeDisplayText(outputText).split(QLatin1Char(' '), Qt::SkipEmptyParts).size();
    const int sourceClauses = clauseCount(sourceText);
    if (sourceWords >= 22 && outputWords < qMax(8, sourceWords / 3))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("deep_output_too_short");
        }
        return false;
    }
    if (sourceClauses >= 3 && outputWords < sourceClauses * 3)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("deep_output_missing_clause_capacity");
        }
        return false;
    }
    const QString outputComparable = normalized(outputText);
    if (outputComparable.contains(QStringLiteral("summary"))
        || outputComparable.contains(QStringLiteral("summarized"))
        || outputComparable.contains(QStringLiteral("ملخص")))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("summary_marker_detected");
        }
        return false;
    }
    const QStringList sourceTerms = presentTerms(sourceText, protectedTerms);
    const QStringList outputTerms = presentTerms(outputText, protectedTerms);
    for (const QString &term : sourceTerms)
    {
        if (!outputTerms.contains(term))
        {
            if (reason != nullptr)
            {
                *reason = QStringLiteral("protected_term_missing:%1").arg(term);
            }
            return false;
        }
    }
    if (reason != nullptr)
    {
        *reason = QStringLiteral("deep_output_structurally_complete");
    }
    return true;
}

void CompleteUtteranceAuthority::appendRecentSnippet(QStringList *snippets, const QString &text)
{
    if (snippets == nullptr)
    {
        return;
    }
    const QString clean = Utility::normalizeDisplayText(text);
    if (clean.isEmpty())
    {
        return;
    }
    snippets->removeAll(clean);
    snippets->prepend(clean.left(180));
    while (snippets->size() > 4)
    {
        snippets->removeLast();
    }
}

CompleteUtteranceAuthority::SourceDecision CompleteUtteranceAuthority::observeSource(const SourceCandidate &candidate)
{
    SourceDecision decision;
    decision.utteranceId = candidate.utteranceId.trimmed().isEmpty()
        ? (candidate.epochId.trimmed().isEmpty() ? QStringLiteral("utterance:unknown") : candidate.epochId.trimmed())
        : candidate.utteranceId.trimmed();
    decision.epochId = candidate.epochId.trimmed();
    decision.sourceText = Utility::normalizeDisplayText(candidate.sourceText);
    decision.sourceHash = candidate.sourceHash.trimmed().isEmpty()
        ? sourceHashFor(decision.sourceText)
        : candidate.sourceHash.trimmed();
    decision.finalCandidate = candidate.finalCandidate;
    decision.deepDialogueMode = shouldUseDeepDialogueMode(decision.sourceText,
                                                          candidate.protectedTerms
                                                          + candidate.preserveTerms
                                                          + candidate.allowedLatinTerms);

    UtteranceState &state = m_states[decision.utteranceId];
    if (state.snapshot.utteranceId.isEmpty())
    {
        state.snapshot.utteranceId = decision.utteranceId;
        state.snapshot.epochId = candidate.epochId;
    }

    const QString priorLastSttText = state.snapshot.lastSttText;
    state.snapshot.lastSttText = decision.sourceText;
    state.snapshot.lastSttArrivalMs = candidate.observedAtMs;
    if (candidate.lastAudioActivityMs > 0)
    {
        state.snapshot.lastAudioActivityMs = candidate.lastAudioActivityMs;
    }

    QString shortReason;
    if (isDangerouslyShort(candidate, &shortReason)
        && state.snapshot.currentBestSourceText.isEmpty())
    {
        decision.action = Action::Held;
        decision.reason = shortReason;
        decision.completenessLevel = QStringLiteral("held_fragment");
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_FRAGMENT_HELD utterance_id=%1 epoch_id=%2 source_revision=%3 words=%4 chars=%5 reason=%6 text='%7'")
                    .arg(decision.utteranceId,
                         candidate.epochId,
                         QString::number(candidate.sourceRevision),
                         QString::number(wordCount(decision.sourceText)),
                         QString::number(decision.sourceText.size()),
                         decision.reason,
                         decision.sourceText.left(120)));
        return decision;
    }

    if (isStandaloneShortCommand(decision.sourceText))
    {
        decision.standaloneShort = true;
        decision.completeEnoughForBaseTranslation = true;
        decision.completeEnoughForFinalTranslation = candidate.finalCandidate;
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_SHORT_STANDALONE_ACCEPTED utterance_id=%1 source_revision=%2 text='%3'")
                    .arg(decision.utteranceId,
                         QString::number(candidate.sourceRevision),
                         decision.sourceText.left(120)));
    }

    const QString previous = state.snapshot.currentBestSourceText;
    const QStringList allTerms = candidate.protectedTerms + candidate.preserveTerms + candidate.allowedLatinTerms;
    const QStringList candidateTerms = presentTerms(decision.sourceText, allTerms);
    const QStringList previousTerms = presentTerms(previous, allTerms);

    if (previous.isEmpty())
    {
        QString fullerReason;
        if (!priorLastSttText.trimmed().isEmpty()
            && isFullerThan(decision.sourceText, priorLastSttText, candidateTerms, presentTerms(priorLastSttText, allTerms), &fullerReason))
        {
            decision.action = Action::Promoted;
            decision.fullerPromoted = true;
            decision.previousBestText = priorLastSttText;
            decision.reason = QStringLiteral("fuller_than_held_fragment:%1").arg(fullerReason);
        }
        else
        {
            decision.action = Action::Accepted;
            decision.reason = decision.standaloneShort ? QStringLiteral("standalone_short") : QStringLiteral("first_complete_candidate");
        }
        decision.shouldTranslate = true;
    }
    else if (normalized(previous) == normalized(decision.sourceText))
    {
        decision.action = Action::DuplicateIgnored;
        decision.reason = QStringLiteral("same_source_text");
        decision.sourceText = previous;
        decision.sourceHash = state.snapshot.currentBestSourceHash;
        decision.sourceRevision = state.snapshot.currentBestSourceRevision;
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_SOURCE_DUPLICATE_IGNORED utterance_id=%1 source_revision=%2 best_revision=%3")
                    .arg(decision.utteranceId,
                         QString::number(candidate.sourceRevision),
                         QString::number(state.snapshot.currentBestSourceRevision)));
        return decision;
    }
    else
    {
        QString fullerReason;
        QString correctionReason;
        if (isLikelyCorrection(decision.sourceText, previous, candidateTerms, previousTerms, &correctionReason))
        {
            decision.action = Action::CorrectionPromoted;
            decision.shouldTranslate = true;
            decision.correctionPromoted = true;
            decision.reason = correctionReason;
            decision.forcedRetranslate = state.snapshot.visibleRevision > 0 || state.snapshot.translatedRevision > 0;
        }
        else if (isFullerThan(decision.sourceText, previous, candidateTerms, previousTerms, &fullerReason))
        {
            decision.action = Action::Promoted;
            decision.shouldTranslate = true;
            decision.fullerPromoted = true;
            decision.reason = fullerReason;
            decision.forcedRetranslate = state.snapshot.translatedRevision > 0
                || state.snapshot.provisionalTranslationSent
                || state.snapshot.finalTranslationSent;
            decision.staleOlderTranslationShouldDemote = decision.forcedRetranslate;
        }
        else if (wordCount(decision.sourceText) + 2 < wordCount(previous)
                 || decision.sourceText.size() + 12 < previous.size())
        {
            decision.action = Action::DowngradeBlocked;
            decision.reason = QStringLiteral("shorter_than_current_best");
            decision.previousBestText = previous;
            decision.sourceText = previous;
            decision.sourceHash = state.snapshot.currentBestSourceHash;
            decision.sourceRevision = state.snapshot.currentBestSourceRevision;
            logInfo(kLogCategory,
                    QStringLiteral("COMPLETE_UTTERANCE_SOURCE_DOWNGRADE_BLOCKED utterance_id=%1 candidate_revision=%2 best_revision=%3 reason=%4 candidate_words=%5 best_words=%6")
                        .arg(decision.utteranceId,
                             QString::number(candidate.sourceRevision),
                             QString::number(state.snapshot.currentBestSourceRevision),
                             decision.reason,
                             QString::number(wordCount(candidate.sourceText)),
                             QString::number(state.snapshot.currentBestSourceWords)));
            return decision;
        }
        else
        {
            decision.action = Action::Held;
            decision.reason = QStringLiteral("not_fuller_than_current_best");
            decision.previousBestText = previous;
            logInfo(kLogCategory,
                    QStringLiteral("COMPLETE_UTTERANCE_FRAGMENT_HELD utterance_id=%1 source_revision=%2 best_revision=%3 reason=%4")
                        .arg(decision.utteranceId,
                             QString::number(candidate.sourceRevision),
                             QString::number(state.snapshot.currentBestSourceRevision),
                             decision.reason));
            return decision;
        }
    }

    decision.previousBestText = previous;
    decision.previousBestRevision = state.snapshot.currentBestSourceRevision;
    decision.sourceRevision = state.snapshot.currentBestSourceRevision + 1;
    if (decision.sourceRevision <= 0)
    {
        decision.sourceRevision = qMax(1, candidate.sourceRevision);
    }
    decision.sourceHash = sourceHashFor(decision.sourceText);
    decision.completeEnoughForBaseTranslation = true;
    decision.completeEnoughForFinalTranslation = candidate.finalCandidate || decision.standaloneShort;
    decision.completenessLevel = decision.completeEnoughForFinalTranslation
        ? QStringLiteral("final")
        : QStringLiteral("provisional_fuller");
    decision.deepDialogueMode = shouldUseDeepDialogueMode(decision.sourceText, allTerms);

    state.snapshot.currentBestSourceText = decision.sourceText;
    state.snapshot.currentBestSourceHash = decision.sourceHash;
    state.snapshot.currentBestSourceRevision = decision.sourceRevision;
    state.snapshot.currentBestSourceChars = decision.sourceText.size();
    state.snapshot.currentBestSourceWords = wordCount(decision.sourceText);
    state.snapshot.currentBestClauseCount = clauseCount(decision.sourceText);
    state.snapshot.isFinalCandidate = candidate.finalCandidate;
    state.snapshot.isCompleteEnoughForBaseTranslation = decision.completeEnoughForBaseTranslation;
    state.snapshot.isCompleteEnoughForFinalTranslation = decision.completeEnoughForFinalTranslation;
    state.snapshot.deepDialogueMode = decision.deepDialogueMode;
    state.normalizedBest = normalized(decision.sourceText);
    appendRecentSnippet(&state.recentAcceptedSnippets, decision.sourceText);

    if (decision.fullerPromoted)
    {
        state.snapshot.pendingFullerRevision = decision.sourceRevision;
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_FULLER_SOURCE_PROMOTED utterance_id=%1 old_revision=%2 new_revision=%3 reason=%4 forced_retranslate=%5 old_words=%6 new_words=%7")
                    .arg(decision.utteranceId,
                         QString::number(decision.previousBestRevision),
                         QString::number(decision.sourceRevision),
                         decision.reason,
                         decision.forcedRetranslate ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(wordCount(previous)),
                         QString::number(wordCount(decision.sourceText))));
        if (decision.forcedRetranslate)
        {
            logInfo(kLogCategory,
                    QStringLiteral("COMPLETE_UTTERANCE_FORCED_RETRANSLATE_FULLER_SOURCE utterance_id=%1 source_revision=%2 previous_revision=%3")
                        .arg(decision.utteranceId,
                             QString::number(decision.sourceRevision),
                             QString::number(decision.previousBestRevision)));
        }
    }
    else if (decision.correctionPromoted)
    {
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_CORRECTION_PROMOTED utterance_id=%1 old_revision=%2 new_revision=%3 reason=%4")
                    .arg(decision.utteranceId,
                         QString::number(decision.previousBestRevision),
                         QString::number(decision.sourceRevision),
                         decision.reason));
    }
    else if (!decision.standaloneShort)
    {
        logInfo(kLogCategory,
                QStringLiteral("COMPLETE_UTTERANCE_SOURCE_ACCEPTED utterance_id=%1 source_revision=%2 action=%3 words=%4 clauses=%5 deep=%6")
                    .arg(decision.utteranceId,
                         QString::number(decision.sourceRevision),
                         actionName(decision.action),
                         QString::number(state.snapshot.currentBestSourceWords),
                         QString::number(state.snapshot.currentBestClauseCount),
                         decision.deepDialogueMode ? QStringLiteral("true") : QStringLiteral("false")));
    }

    return decision;
}

void CompleteUtteranceAuthority::markTranslationRequested(const QString &utteranceId,
                                                          const int sourceRevision,
                                                          const bool finalRequest)
{
    const QString key = utteranceId.trimmed();
    if (key.isEmpty())
    {
        return;
    }
    UtteranceState &state = m_states[key];
    state.snapshot.utteranceId = key;
    state.snapshot.translatedRevision = qMax(state.snapshot.translatedRevision, sourceRevision);
    if (finalRequest)
    {
        state.snapshot.finalTranslationSent = true;
    }
    else
    {
        state.snapshot.provisionalTranslationSent = true;
    }
}

CompleteUtteranceAuthority::TranslationResultDecision
CompleteUtteranceAuthority::observeTranslationResult(const QString &utteranceId,
                                                     const int sourceRevision,
                                                     const QString &sourceHash,
                                                     const bool provisional) const
{
    TranslationResultDecision decision;
    const QString key = utteranceId.trimmed();
    const auto it = m_states.constFind(key);
    if (key.isEmpty() || it == m_states.cend())
    {
        decision.accepted = true;
        decision.reason = QStringLiteral("no_authority_state");
        return decision;
    }

    const StateSnapshot &state = it->snapshot;
    if (sourceRevision < state.currentBestSourceRevision)
    {
        decision.stale = true;
        decision.reason = QStringLiteral("older_than_fuller_source");
        logInfo(kLogCategory,
                QStringLiteral("TRANSLATION_RESULT_STALE_BY_FULLER_SOURCE utterance_id=%1 result_revision=%2 best_revision=%3 provisional=%4")
                    .arg(key,
                         QString::number(sourceRevision),
                         QString::number(state.currentBestSourceRevision),
                         provisional ? QStringLiteral("true") : QStringLiteral("false")));
        return decision;
    }
    if (!sourceHash.trimmed().isEmpty()
        && !state.currentBestSourceHash.trimmed().isEmpty()
        && sourceRevision == state.currentBestSourceRevision
        && sourceHash.compare(state.currentBestSourceHash, Qt::CaseInsensitive) != 0)
    {
        decision.stale = true;
        decision.reason = QStringLiteral("source_hash_mismatch");
        logInfo(kLogCategory,
                QStringLiteral("TRANSLATION_RESULT_STALE_BY_FULLER_SOURCE utterance_id=%1 result_revision=%2 best_revision=%3 reason=source_hash_mismatch")
                    .arg(key,
                         QString::number(sourceRevision),
                         QString::number(state.currentBestSourceRevision)));
        return decision;
    }
    if (provisional && state.visibleRevision >= state.currentBestSourceRevision && state.finalTranslationSent)
    {
        decision.stale = true;
        decision.reason = QStringLiteral("provisional_after_final");
        return decision;
    }

    decision.accepted = true;
    decision.reason = QStringLiteral("current_best_revision");
    return decision;
}

void CompleteUtteranceAuthority::markVisible(const QString &utteranceId,
                                             const int sourceRevision,
                                             const bool finalPresentation)
{
    const QString key = utteranceId.trimmed();
    if (key.isEmpty())
    {
        return;
    }
    UtteranceState &state = m_states[key];
    state.snapshot.utteranceId = key;
    state.snapshot.visibleRevision = qMax(state.snapshot.visibleRevision, sourceRevision);
    if (finalPresentation)
    {
        state.snapshot.finalTranslationSent = true;
        logInfo(kLogCategory,
                QStringLiteral("DISPLAY_FINAL_REVISION_VISIBLE utterance_id=%1 source_revision=%2 best_revision=%3")
                    .arg(key,
                         QString::number(sourceRevision),
                         QString::number(state.snapshot.currentBestSourceRevision)));
    }
}

CompleteUtteranceAuthority::StateSnapshot CompleteUtteranceAuthority::snapshot(const QString &utteranceId) const
{
    return m_states.value(utteranceId.trimmed()).snapshot;
}

QStringList CompleteUtteranceAuthority::recentAcceptedSourceSnippets(const int limit) const
{
    QStringList snippets;
    const int boundedLimit = qBound(1, limit, 4);
    for (auto it = m_states.cbegin(); it != m_states.cend(); ++it)
    {
        for (const QString &snippet : it->recentAcceptedSnippets)
        {
            if (!snippet.trimmed().isEmpty())
            {
                snippets.append(snippet.trimmed());
            }
        }
    }
    snippets.removeDuplicates();
    return snippets.mid(0, boundedLimit);
}

void CompleteUtteranceAuthority::reset()
{
    m_states.clear();
}
