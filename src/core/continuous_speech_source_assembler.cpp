#include "core/continuous_speech_source_assembler.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSet>

namespace
{
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");
constexpr int kMaxPendingCandidates = 18;
constexpr qint64 kMaxPendingAgeMs = 14000;
constexpr qint64 kMaxChainGapMs = 2200;
constexpr qint64 kFragmentHoldMs = 320;
constexpr qint64 kRiskyFragmentMaxHoldMs = 700;
constexpr int kMaxMergedChars = 1200;
constexpr int kMergeScoreThreshold = 42;
constexpr qint64 kRecentCommitRetentionMs = 30000;
constexpr qint64 kAccidentalDuplicateSuppressMs = 1500;
constexpr qint64 kIntentionalRepeatMinimumMs = 1800;
constexpr qint64 kBoundedSafeHoldMs = 1000;
constexpr qint64 kBoundedNoCommitGapMs = 1500;
constexpr qint64 kBoundedRiskyFragmentHoldMs = 700;
constexpr qint64 kBoundedCommitCooldownMs = 450;
constexpr int kBoundedRecurrenceThreshold = 2;
}

QString ContinuousSpeechSourceAssembler::normalizedText(const QString &text)
{
    QString value = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    value.replace(QRegularExpression(QStringLiteral("[\\x{2026}]+")), QStringLiteral("..."));
    value.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return value.trimmed();
}

QStringList ContinuousSpeechSourceAssembler::normalizedTokens(const QString &text)
{
    return normalizedText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

QString ContinuousSpeechSourceAssembler::normalizedHash(const QString &normalized)
{
    return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
}

bool ContinuousSpeechSourceAssembler::isShortValidUtterance(const QString &normalized)
{
    static const QSet<QString> allowed = {
        QStringLiteral("yes"),
        QStringLiteral("no"),
        QStringLiteral("hello"),
        QStringLiteral("hi"),
        QStringLiteral("hey"),
        QStringLiteral("wait"),
        QStringLiteral("wait"),
        QStringLiteral("go"),
        QStringLiteral("go now"),
        QStringLiteral("stop"),
        QStringLiteral("run"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("thanks"),
        QStringLiteral("thank you"),
        QStringLiteral("help"),
        QStringLiteral("help me"),
        QStringLiteral("open the door"),
        QStringLiteral("sorry"),
        QStringLiteral("good morning"),
        QStringLiteral("goodbye"),
        QStringLiteral("bye"),
        QStringLiteral("move"),
        QStringLiteral("move now"),
        QStringLiteral("now"),
        QStringLiteral("come here"),
        QStringLiteral("stay close and do not fall behind")
    };
    return allowed.contains(normalized);
}

bool ContinuousSpeechSourceAssembler::startsWithConnector(const QString &normalized)
{
    const QString first = normalized.section(QLatin1Char(' '), 0, 0);
    static const QSet<QString> connectors = {
        QStringLiteral("and"), QStringLiteral("but"), QStringLiteral("because"), QStringLiteral("then"),
        QStringLiteral("so"), QStringLiteral("if"), QStringLiteral("when"), QStringLiteral("while"),
        QStringLiteral("until"), QStringLiteral("before"), QStringLiteral("after"), QStringLiteral("that")
    };
    return connectors.contains(first);
}

bool ContinuousSpeechSourceAssembler::endsAsContinuation(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.endsWith(QStringLiteral("...")) || trimmed.endsWith(QLatin1Char(',')))
    {
        return true;
    }
    if (trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('!'))
        || trimmed.endsWith(QLatin1Char('?')))
    {
        return false;
    }
    const QString norm = normalizedText(trimmed);
    const QString last = norm.section(QLatin1Char(' '), -1);
    static const QSet<QString> trailing = {
        QStringLiteral("and"), QStringLiteral("but"), QStringLiteral("because"), QStringLiteral("if"),
        QStringLiteral("when"), QStringLiteral("while"), QStringLiteral("to"), QStringLiteral("the"),
        QStringLiteral("a"), QStringLiteral("an"), QStringLiteral("with"), QStringLiteral("before")
    };
    static const QSet<QString> trailingPhrases = {
        QStringLiteral("called"),
        QStringLiteral("called bio"),
        QStringLiteral("a k a"),
        QStringLiteral("aka"),
        QStringLiteral("with other"),
        QStringLiteral("with other types of"),
        QStringLiteral("other types of"),
        QStringLiteral("types of"),
        QStringLiteral("appear with"),
        QStringLiteral("are called")
    };
    return trailing.contains(last) || trailingPhrases.contains(norm);
}

bool ContinuousSpeechSourceAssembler::isRiskyFragment(const QString &text)
{
    const QString norm = normalizedText(text);
    const QStringList tokens = norm.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (norm.isEmpty() || isShortValidUtterance(norm))
    {
        return false;
    }
    const QString trimmed = text.trimmed();
    const bool hasTerminal = trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('!'))
        || trimmed.endsWith(QLatin1Char('?'));
    const QString first = norm.section(QLatin1Char(' '), 0, 0);
    const bool startsWithSubordinateSentence =
        first == QStringLiteral("if") || first == QStringLiteral("when") || first == QStringLiteral("while");
    const bool endsWithEllipsis = trimmed.endsWith(QStringLiteral("..."));
    if ((startsWithConnector(norm)
         && !(startsWithSubordinateSentence && tokens.size() >= 8))
        || endsAsContinuation(text)
        || endsWithEllipsis)
    {
        return true;
    }
    return tokens.size() < 6 && !hasTerminal;
}

bool ContinuousSpeechSourceAssembler::isMeaningful(const QString &text)
{
    const QString norm = normalizedText(text);
    if (isShortValidUtterance(norm))
    {
        return true;
    }
    return norm.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() >= 3;
}

bool ContinuousSpeechSourceAssembler::isPunctuationOnly(const QString &text)
{
    QString meaningful = text.normalized(QString::NormalizationForm_KC);
    meaningful.remove(QRegularExpression(QStringLiteral("[\\s\\p{P}\\p{S}]+")));
    return meaningful.trimmed().isEmpty();
}

bool ContinuousSpeechSourceAssembler::isFillerOnly(const QString &normalized)
{
    const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty())
    {
        return true;
    }

    static const QSet<QString> fillers = {
        QStringLiteral("uh"),
        QStringLiteral("um"),
        QStringLiteral("umm"),
        QStringLiteral("er"),
        QStringLiteral("ah"),
        QStringLiteral("hmm")
    };
    for (const QString &token : tokens)
    {
        if (!fillers.contains(token))
        {
            return false;
        }
    }
    return true;
}

bool ContinuousSpeechSourceAssembler::hasDuplicatePhrasePattern(const QString &text)
{
    const QStringList tokens = normalizedTokens(text);
    if (tokens.size() < 6)
    {
        return false;
    }

    static const QSet<QString> weakRepeatedNgrams = {
        QStringLiteral("of the"),
        QStringLiteral("in the"),
        QStringLiteral("to the"),
        QStringLiteral("on the"),
        QStringLiteral("and the"),
        QStringLiteral("for the")
    };

    for (int ngramSize = 3; ngramSize >= 2; --ngramSize)
    {
        QSet<QString> seen;
        for (int i = 0; i + ngramSize <= tokens.size(); ++i)
        {
            const QString ngram = tokens.mid(i, ngramSize).join(QLatin1Char(' '));
            if (weakRepeatedNgrams.contains(ngram))
            {
                continue;
            }
            if (seen.contains(ngram))
            {
                return true;
            }
            seen.insert(ngram);
        }
    }
    return false;
}

bool ContinuousSpeechSourceAssembler::hasBrokenOverlapPhrase(const QString &text)
{
    static const QRegularExpression brokenMindEasePattern(
        QStringLiteral("\\b(?:put|puts|putting|set|sets)\\s+my\\s+mind\\s+ease\\b"),
        QRegularExpression::CaseInsensitiveOption);
    return brokenMindEasePattern.match(normalizedText(text)).hasMatch();
}

bool ContinuousSpeechSourceAssembler::isSemanticallySafeBoundedCandidate(const QString &text)
{
    const QString normalized = normalizedText(text);
    if (normalized.isEmpty() || isPunctuationOnly(text) || isFillerOnly(normalized))
    {
        return false;
    }
    if (isShortValidUtterance(normalized))
    {
        return true;
    }

    const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString meaningfulChars = text.normalized(QString::NormalizationForm_KC);
    meaningfulChars.remove(QRegularExpression(QStringLiteral("[\\s\\p{P}\\p{S}]+")));
    return tokens.size() >= 2 || meaningfulChars.size() >= 8;
}

bool ContinuousSpeechSourceAssembler::isBoundedHoldReason(const QString &reason)
{
    return reason.contains(QStringLiteral("continuation"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("overlap"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("seed"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("churn"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("risky"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("waiting_for_finalization"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("hold_fragment"), Qt::CaseInsensitive)
        || reason.contains(QStringLiteral("unsafe_fragment"), Qt::CaseInsensitive);
}

QString ContinuousSpeechSourceAssembler::boundedReasonFor(const QString &reason, const bool riskyFragment)
{
    if (riskyFragment || reason.contains(QStringLiteral("risky"), Qt::CaseInsensitive))
    {
        return QStringLiteral("bounded_risky_fragment_commit");
    }
    if (reason.contains(QStringLiteral("churn"), Qt::CaseInsensitive))
    {
        return QStringLiteral("bounded_churn_progress_commit");
    }
    if (reason.contains(QStringLiteral("overlap"), Qt::CaseInsensitive))
    {
        return QStringLiteral("bounded_overlap_progress_commit");
    }
    if (reason.contains(QStringLiteral("seed"), Qt::CaseInsensitive))
    {
        return QStringLiteral("bounded_seed_commit");
    }
    return QStringLiteral("bounded_continuation_commit");
}

int ContinuousSpeechSourceAssembler::continuityScore(const PendingCandidate &left,
                                                     const PendingCandidate &right,
                                                     const qint64 nowMs)
{
    int score = 0;
    const qint64 gapMs = right.windowStartMs > 0 && left.windowEndMs > 0
        ? qMax<qint64>(0, right.windowStartMs - left.windowEndMs)
        : qMax<qint64>(0, nowMs - left.addedAtMs);
    if (gapMs <= kMaxChainGapMs)
    {
        score += 22;
    }
    if (!left.chainId.isEmpty() && left.chainId == right.chainId)
    {
        score += 20;
    }
    else if (gapMs <= kMaxChainGapMs)
    {
        score += 14;
    }
    if (right.windowSequenceId > left.windowSequenceId)
    {
        score += 8;
    }
    if (startsWithConnector(right.normalized) || endsAsContinuation(left.text))
    {
        score += 18;
    }
    if (left.text.contains(QStringLiteral("...")) || right.text.contains(QStringLiteral("...")))
    {
        score += 8;
    }

    const QStringList l = normalizedTokens(left.text);
    const QStringList r = normalizedTokens(right.text);
    const int maxOverlap = qMin(10, qMin(l.size(), r.size()));
    for (int overlap = maxOverlap; overlap >= 2; --overlap)
    {
        bool matches = true;
        for (int i = 0; i < overlap; ++i)
        {
            if (l.at(l.size() - overlap + i) != r.at(i))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            score += 10 + overlap * 3;
            break;
        }
    }

    return score;
}

QString ContinuousSpeechSourceAssembler::mergeTexts(const QString &left, const QString &right)
{
    const QString cleanLeft = left.simplified();
    const QString cleanRight = right.simplified();
    const QString leftNorm = normalizedText(cleanLeft);
    const QString rightNorm = normalizedText(cleanRight);
    if (leftNorm.isEmpty())
    {
        return cleanRight;
    }
    if (rightNorm.isEmpty() || leftNorm == rightNorm || leftNorm.contains(rightNorm))
    {
        return cleanLeft;
    }
    if (rightNorm.contains(leftNorm))
    {
        return cleanRight;
    }

    const QString directAppend = QStringLiteral("%1 %2").arg(cleanLeft, cleanRight).simplified();
    if (hasDuplicatePhrasePattern(directAppend) || hasBrokenOverlapPhrase(directAppend))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[SOURCE_MERGE_SUSPECT] reason=direct_append_would_duplicate_or_break_overlap previous_source='%1' current_source='%2' emitted_source='%3'")
                    .arg(cleanLeft.left(160),
                         cleanRight.left(160),
                         directAppend.left(160)));
        if (!hasDuplicatePhrasePattern(cleanRight) && !hasBrokenOverlapPhrase(cleanRight))
        {
            return cleanRight;
        }
        return QString();
    }

    const QStringList l = cleanLeft.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList r = cleanRight.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList ln = normalizedTokens(cleanLeft);
    const QStringList rn = normalizedTokens(cleanRight);
    const int maxOverlap = qMin(12, qMin(ln.size(), rn.size()));
    for (int overlap = maxOverlap; overlap >= 2; --overlap)
    {
        bool matches = true;
        for (int i = 0; i < overlap; ++i)
        {
            if (ln.at(ln.size() - overlap + i) != rn.at(i))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            QStringList merged = l;
            for (int i = overlap; i < r.size(); ++i)
            {
                merged.append(r.at(i));
            }
            const QString overlappedMerge = merged.join(QLatin1Char(' ')).simplified();
            if (hasDuplicatePhrasePattern(overlappedMerge) || hasBrokenOverlapPhrase(overlappedMerge))
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[SOURCE_MERGE_SUSPECT] reason=overlap_merge_would_duplicate_or_break_overlap previous_source='%1' current_source='%2' emitted_source='%3'")
                            .arg(cleanLeft.left(160),
                                 cleanRight.left(160),
                                 overlappedMerge.left(160)));
                return QString();
            }
            return overlappedMerge;
        }
    }

    return directAppend;
}

bool ContinuousSpeechSourceAssembler::nearDuplicate(const QString &left, const QString &right)
{
    const QString l = normalizedText(left);
    const QString r = normalizedText(right);
    if (l.isEmpty() || r.isEmpty())
    {
        return false;
    }
    return l == r || l.contains(r) || r.contains(l);
}

void ContinuousSpeechSourceAssembler::prune(const qint64 nowMs)
{
    while (!m_pending.isEmpty()
           && (m_pending.size() > kMaxPendingCandidates
               || (nowMs - m_pending.front().addedAtMs) > kMaxPendingAgeMs))
    {
        const PendingCandidate expired = m_pending.takeFirst();
        ++m_pendingInterimExpired;
        if (isMeaningful(expired.text) && !isRiskyFragment(expired.text))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_TIMEOUT_FLUSH chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=prune_meaningful")
                        .arg(expired.chainId)
                        .arg(expired.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - expired.addedAtMs)
                        .arg(expired.text.size())
                        .arg(normalizedHash(expired.normalized)));
        }
        else
        {
            ++m_pendingInterimLost;
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_UNSAFE_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=expired_fragment")
                        .arg(expired.chainId)
                        .arg(expired.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - expired.addedAtMs)
                        .arg(expired.text.size())
                        .arg(normalizedHash(expired.normalized)));
        }
    }

    for (auto it = m_recentCommitted.begin(); it != m_recentCommitted.end();)
    {
        if ((nowMs - it.value().committedAtMs) > kRecentCommitRetentionMs)
        {
            it = m_recentCommitted.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

bool ContinuousSpeechSourceAssembler::recentlyCommittedDuplicate(const PendingCandidate &candidate,
                                                                 const qint64 nowMs,
                                                                 qint64 *ageMs) const
{
    const auto it = m_recentCommitted.constFind(candidate.normalized);
    if (it == m_recentCommitted.cend())
    {
        return false;
    }

    const RecentCommit &recent = it.value();
    const qint64 age = qMax<qint64>(0, nowMs - recent.committedAtMs);
    if (ageMs != nullptr)
    {
        *ageMs = age;
    }
    if (age > kAccidentalDuplicateSuppressMs)
    {
        return false;
    }

    const bool sameChain = !candidate.chainId.isEmpty()
        && candidate.chainId.compare(recent.chainId, Qt::CaseInsensitive) == 0;
    const bool adjacentRevision = candidate.windowSequenceId <= 0
        || recent.windowSequenceId <= 0
        || qAbs(candidate.windowSequenceId - recent.windowSequenceId) <= 1;
    const bool overlappingWindow = candidate.windowStartMs > 0
        && recent.windowEndMs > 0
        && candidate.windowStartMs <= recent.windowEndMs + kAccidentalDuplicateSuppressMs;

    return sameChain && (adjacentRevision || overlappingWindow);
}

bool ContinuousSpeechSourceAssembler::hasPriorCommittedOccurrence(const PendingCandidate &candidate,
                                                                  const qint64 nowMs,
                                                                  qint64 *ageMs) const
{
    const auto it = m_recentCommitted.constFind(candidate.normalized);
    if (it == m_recentCommitted.cend())
    {
        return false;
    }
    const qint64 age = qMax<qint64>(0, nowMs - it.value().committedAtMs);
    if (ageMs != nullptr)
    {
        *ageMs = age;
    }
    return age <= kRecentCommitRetentionMs && age >= kIntentionalRepeatMinimumMs;
}

bool ContinuousSpeechSourceAssembler::stripLeadingCommittedTail(PendingCandidate *candidate, const qint64 nowMs)
{
    if (candidate == nullptr)
    {
        return false;
    }

    const QString text = candidate->text.simplified();
    const int firstBoundary = text.indexOf(QRegularExpression(QStringLiteral("[.!?]")));
    if (firstBoundary <= 0 || firstBoundary >= text.size() - 1)
    {
        return false;
    }

    const QString lead = text.left(firstBoundary + 1).simplified();
    QString rest = text.mid(firstBoundary + 1).simplified();
    const QString leadNormalized = normalizedText(lead);
    if (leadNormalized.isEmpty()
        || isShortValidUtterance(leadNormalized)
        || normalizedTokens(lead).size() > 4
        || !isMeaningful(rest))
    {
        return false;
    }

    for (auto it = m_recentCommitted.cbegin(); it != m_recentCommitted.cend(); ++it)
    {
        if ((nowMs - it.value().committedAtMs) > kRecentCommitRetentionMs)
        {
            continue;
        }
        const QString prior = normalizedText(it.value().text);
        if (!prior.endsWith(leadNormalized))
        {
            continue;
        }

        candidate->text = rest;
        candidate->normalized = normalizedText(candidate->text);
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_STRIP_COMMITTED_LEAD chain=%1 seq=%2 age_ms=%3 lead_len=%4 source_len=%5 normalized_hash=%6 reason=leading_tail_already_committed")
                    .arg(candidate->chainId,
                         QString::number(candidate->windowSequenceId),
                         QString::number(qMax<qint64>(0, nowMs - it.value().committedAtMs)),
                         QString::number(lead.size()),
                         QString::number(candidate->text.size()),
                         normalizedHash(candidate->normalized)));
        return true;
    }

    return false;
}

bool ContinuousSpeechSourceAssembler::stripProvenBoundaryOverlap(PendingCandidate *candidate, const qint64 nowMs)
{
    if (candidate == nullptr || !candidate->hasOverlap)
    {
        return false;
    }

    const QStringList candidateTokens = normalizedTokens(candidate->text);
    if (candidateTokens.size() < 4)
    {
        return false;
    }

    int bestOverlap = 0;
    RecentCommit bestRecent;
    for (auto it = m_recentCommitted.cbegin(); it != m_recentCommitted.cend(); ++it)
    {
        const RecentCommit &recent = it.value();
        if ((nowMs - recent.committedAtMs) > kRecentCommitRetentionMs)
        {
            continue;
        }
        if (!candidate->chainId.isEmpty()
            && !recent.chainId.isEmpty()
            && candidate->chainId.compare(recent.chainId, Qt::CaseInsensitive) != 0)
        {
            continue;
        }
        const bool adjacent = candidate->previousWindowSequenceId <= 0
            || recent.windowSequenceId <= 0
            || candidate->previousWindowSequenceId == recent.windowSequenceId
            || qAbs(candidate->windowSequenceId - recent.windowSequenceId) <= 2;
        const bool overlappingWindow = candidate->windowStartMs > 0
            && recent.windowEndMs > 0
            && candidate->windowStartMs <= recent.windowEndMs + kAccidentalDuplicateSuppressMs;
        if (!adjacent && !overlappingWindow)
        {
            continue;
        }

        const QStringList recentTokens = normalizedTokens(recent.text);
        const int maxOverlap = qMin(10, qMin(recentTokens.size(), candidateTokens.size()));
        for (int overlap = maxOverlap; overlap >= 3; --overlap)
        {
            bool matches = true;
            for (int i = 0; i < overlap; ++i)
            {
                if (recentTokens.at(recentTokens.size() - overlap + i) != candidateTokens.at(i))
                {
                    matches = false;
                    break;
                }
            }
            if (matches && overlap > bestOverlap)
            {
                bestOverlap = overlap;
                bestRecent = recent;
            }
            if (matches)
            {
                break;
            }
        }
    }

    if (bestOverlap < 3)
    {
        PipelineDiagnostics::logEvent(QStringLiteral("source_overlap_dedupe"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(candidate->windowSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(candidate->previousWindowSequenceId)},
                                          {QStringLiteral("source_text_length"), candidate->text.size()},
                                          {QStringLiteral("reason"), QStringLiteral("no_proven_overlap_dedupe")}
                                      });
        return false;
    }

    QStringList readableTokens = candidate->text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (readableTokens.size() <= bestOverlap)
    {
        return false;
    }
    const int beforeLength = candidate->text.size();
    readableTokens = readableTokens.mid(bestOverlap);
    candidate->text = readableTokens.join(QLatin1Char(' ')).simplified();
    candidate->normalized = normalizedText(candidate->text);
    candidate->overlapRemovedChars = qMax(0, beforeLength - candidate->text.size());

    logInfo(kLatencyCategory,
            QStringLiteral("SOURCE_ASSEMBLER_OVERLAP_DEDUPE chain=%1 seq=%2 parent_seq=%3 overlap_tokens=%4 before_chars=%5 after_chars=%6 reason=boundary_overlap")
                .arg(candidate->chainId,
                     QString::number(candidate->windowSequenceId),
                     QString::number(candidate->previousWindowSequenceId),
                     QString::number(bestOverlap),
                     QString::number(beforeLength),
                     QString::number(candidate->text.size())));
    PipelineDiagnostics::logEvent(QStringLiteral("source_overlap_dedupe"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(candidate->windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(candidate->previousWindowSequenceId)},
                                      {QStringLiteral("source_text_length"), beforeLength},
                                      {QStringLiteral("translated_text_length"), candidate->text.size()},
                                      {QStringLiteral("reason"), QStringLiteral("stt_overlap_dedupe")},
                                      {QStringLiteral("overlap_removed_chars"), candidate->overlapRemovedChars},
                                      {QStringLiteral("previous_sequence_id"), QString::number(bestRecent.windowSequenceId)}
                                  });
    return true;
}

void ContinuousSpeechSourceAssembler::rememberCommitted(const PendingCandidate &candidate, const qint64 nowMs)
{
    RecentCommit recent;
    recent.text = candidate.text;
    recent.chainId = candidate.chainId;
    recent.committedAtMs = nowMs;
    recent.windowSequenceId = candidate.windowSequenceId;
    recent.windowEndMs = candidate.windowEndMs;
    m_recentCommitted.insert(candidate.normalized, recent);
}

void ContinuousSpeechSourceAssembler::resetHeldCandidate()
{
    m_heldCandidate = HeldCandidateState{};
}

QString ContinuousSpeechSourceAssembler::relationToLastCommittedText(const QString &normalized) const
{
    if (m_lastCommittedSourceContextNormalized.isEmpty())
    {
        return QStringLiteral("no_prior_commit");
    }
    if (normalized == m_lastCommittedSourceContextNormalized)
    {
        return QStringLiteral("identical_to_last_commit");
    }
    if (m_lastCommittedSourceContextNormalized.contains(normalized))
    {
        return QStringLiteral("pure_overlap_already_committed");
    }
    if (normalized.contains(m_lastCommittedSourceContextNormalized))
    {
        return QStringLiteral("continuation_extends_last_commit");
    }
    return QStringLiteral("unrelated_to_last_commit");
}

QString ContinuousSpeechSourceAssembler::progressDeltaText(const PendingCandidate &candidate) const
{
    if (m_lastCommittedSourceContextNormalized.isEmpty()
        || candidate.normalized == m_lastCommittedSourceContextNormalized
        || !candidate.normalized.startsWith(m_lastCommittedSourceContextNormalized))
    {
        return QString();
    }
    if (candidate.normalized.size() <= m_lastCommittedSourceContextNormalized.size()
        || candidate.normalized.at(m_lastCommittedSourceContextNormalized.size()) != QLatin1Char(' '))
    {
        return QString();
    }

    QString suffix = candidate.normalized.mid(m_lastCommittedSourceContextNormalized.size()).trimmed();
    if (suffix.startsWith(QLatin1Char(' ')))
    {
        suffix = suffix.trimmed();
    }
    return isSemanticallySafeBoundedCandidate(suffix) ? suffix : QString();
}

ContinuousSpeechSourceAssembler::Commit ContinuousSpeechSourceAssembler::makeCommit(const PendingCandidate &candidate,
                                                                                    const QString &reason,
                                                                                    const qint64 nowMs)
{
    Commit commit;
    commit.text = candidate.text.simplified();
    commit.requestId = candidate.requestId;
    commit.logicalSegmentId = QStringLiteral("%1:source:%2").arg(candidate.chainId).arg(++m_commitIndex);
    commit.sourceChainId = candidate.chainId;
    commit.normalizedHash = normalizedHash(candidate.normalized);
    commit.reason = reason;
    commit.sourceRevision = m_commitIndex;
    commit.windowSequenceId = candidate.windowSequenceId;
    commit.windowStartMs = candidate.windowStartMs;
    commit.windowEndMs = candidate.windowEndMs;
    commit.segmentOpenedAtMs = candidate.segmentOpenedAtMs;
    commit.segmentEmittedAtMs = candidate.segmentEmittedAtMs;
    commit.completedAtMs = candidate.completedAtMs;
    commit.holdMs = qMax<qint64>(0, nowMs - candidate.addedAtMs);
    commit.sourceFinalization = candidate.finalization;
    commit.continuation = candidate.continuation;
    commit.hasOverlap = candidate.hasOverlap;
    commit.previousWindowSequenceId = candidate.previousWindowSequenceId;
    commit.overlapRemovedChars = candidate.overlapRemovedChars;
    rememberCommitted(candidate, nowMs);
    m_lastSuccessfulCommitMs = nowMs;
    m_lastCommittedSourceContextNormalized = candidate.normalized;
    if (!reason.startsWith(QStringLiteral("bounded_"), Qt::CaseInsensitive))
    {
        resetHeldCandidate();
    }
    return commit;
}

ContinuousSpeechSourceAssembler::Commit ContinuousSpeechSourceAssembler::makeBoundedCommit(const PendingCandidate &candidate,
                                                                                           const QString &emittedText,
                                                                                           const QString &reason,
                                                                                           const qint64 nowMs)
{
    PendingCandidate emitted = candidate;
    emitted.text = emittedText.simplified();
    emitted.normalized = normalizedText(emitted.text);
    Commit commit = makeCommit(emitted, reason, nowMs);
    m_lastCommittedSourceContextNormalized = candidate.normalized;
    m_lastEmittedBoundedNormalized = emitted.normalized;
    m_lastBoundedCommitMs = nowMs;
    return commit;
}

void ContinuousSpeechSourceAssembler::removePendingDuplicate(const PendingCandidate &candidate)
{
    for (int index = 0; index < m_pending.size();)
    {
        const PendingCandidate pending = m_pending.at(index);
        if (pending.normalized == candidate.normalized
            && pending.chainId.compare(candidate.chainId, Qt::CaseInsensitive) == 0)
        {
            m_pending.removeAt(index);
            continue;
        }
        ++index;
    }
}

bool ContinuousSpeechSourceAssembler::maybeEmitBoundedCommit(const PendingCandidate &candidate,
                                                             const QString &holdReason,
                                                             const qint64 nowMs,
                                                             const int continuityScore,
                                                             Outcome *outcome)
{
    if (outcome == nullptr || !isBoundedHoldReason(holdReason))
    {
        return false;
    }

    const bool sameHeld = !m_heldCandidate.normalized.isEmpty()
        && m_heldCandidate.chainId.compare(candidate.chainId, Qt::CaseInsensitive) == 0
        && (m_heldCandidate.normalized == candidate.normalized
            || candidate.normalized.contains(m_heldCandidate.normalized)
            || m_heldCandidate.normalized.contains(candidate.normalized));
    if (!sameHeld)
    {
        resetHeldCandidate();
        m_heldCandidate.firstSeenMs = nowMs;
        m_heldCandidate.recurrenceCount = 1;
    }
    else
    {
        ++m_heldCandidate.recurrenceCount;
    }

    m_heldCandidate.rawText = candidate.text;
    m_heldCandidate.normalized = candidate.normalized;
    m_heldCandidate.chainId = candidate.chainId;
    m_heldCandidate.lastSeenMs = nowMs;
    m_heldCandidate.lastNoCommitReason = holdReason;
    m_heldCandidate.relationToLastCommittedText = relationToLastCommittedText(candidate.normalized);
    m_heldCandidate.overlap = candidate.hasOverlap || holdReason.contains(QStringLiteral("overlap"), Qt::CaseInsensitive);
    m_heldCandidate.continuation = candidate.continuation || holdReason.contains(QStringLiteral("continuation"), Qt::CaseInsensitive);
    m_heldCandidate.churn = holdReason.contains(QStringLiteral("churn"), Qt::CaseInsensitive);
    m_heldCandidate.riskyFragment = isRiskyFragment(candidate.text) || holdReason.contains(QStringLiteral("risky"), Qt::CaseInsensitive);

    const qint64 holdAgeMs = qMax<qint64>(0, nowMs - m_heldCandidate.firstSeenMs);
    logInfo(kLatencyCategory,
            QStringLiteral("[SOURCE_STABILIZER_HELD] reason=%1 hold_age_ms=%2 recurrence_count=%3 text_len=%4 normalized_len=%5 relation=%6 overlap=%7 continuation=%8 churn=%9 risky_fragment=%10")
                .arg(holdReason,
                     QString::number(holdAgeMs),
                     QString::number(m_heldCandidate.recurrenceCount),
                     QString::number(candidate.text.size()),
                     QString::number(candidate.normalized.size()),
                     m_heldCandidate.relationToLastCommittedText,
                     m_heldCandidate.overlap ? QStringLiteral("true") : QStringLiteral("false"),
                     m_heldCandidate.continuation ? QStringLiteral("true") : QStringLiteral("false"),
                     m_heldCandidate.churn ? QStringLiteral("true") : QStringLiteral("false"),
                     m_heldCandidate.riskyFragment ? QStringLiteral("true") : QStringLiteral("false")));

    const bool semanticallySafe = isSemanticallySafeBoundedCandidate(candidate.text);
    const qint64 noCommitGapMs = m_lastSuccessfulCommitMs > 0 ? qMax<qint64>(0, nowMs - m_lastSuccessfulCommitMs) : holdAgeMs;
    const bool agedSafe = holdAgeMs >= kBoundedSafeHoldMs && semanticallySafe;
    const bool recurrentSafe = m_heldCandidate.recurrenceCount >= kBoundedRecurrenceThreshold && semanticallySafe;
    const bool noCommitWhileSttArriving = noCommitGapMs >= kBoundedNoCommitGapMs && semanticallySafe;
    const bool riskyExpired = m_heldCandidate.riskyFragment
        && holdAgeMs >= kBoundedRiskyFragmentHoldMs
        && semanticallySafe;
    if (!agedSafe && !recurrentSafe && !noCommitWhileSttArriving && !riskyExpired)
    {
        return false;
    }

    if (m_lastBoundedCommitMs > 0 && (nowMs - m_lastBoundedCommitMs) < kBoundedCommitCooldownMs)
    {
        return false;
    }
    if (candidate.normalized == m_lastCommittedSourceContextNormalized
        || (!m_lastCommittedSourceContextNormalized.isEmpty()
            && m_lastCommittedSourceContextNormalized.contains(candidate.normalized)))
    {
        return false;
    }

    QString emittedText = progressDeltaText(candidate);
    if (emittedText.isEmpty())
    {
        emittedText = candidate.text;
    }
    const QString emittedNormalized = normalizedText(emittedText);
    if (emittedNormalized.isEmpty()
        || emittedNormalized == m_lastEmittedBoundedNormalized
        || !isSemanticallySafeBoundedCandidate(emittedText))
    {
        return false;
    }

    const QString boundedReason = boundedReasonFor(holdReason, m_heldCandidate.riskyFragment);
    removePendingDuplicate(candidate);
    Commit commit = makeBoundedCommit(candidate, emittedText, boundedReason, nowMs);
    outcome->commits.append(commit);
    outcome->reason = boundedReason;
    logInfo(kLatencyCategory,
            QStringLiteral("[SOURCE_STABILIZER_BOUNDED_COMMIT] reason=%1 hold_age_ms=%2 recurrence_count=%3 text_len=%4 emitted_text_preview='%5' score=%6")
                .arg(boundedReason,
                     QString::number(holdAgeMs),
                     QString::number(m_heldCandidate.recurrenceCount),
                     QString::number(candidate.text.size()),
                     emittedText.simplified().left(160),
                     QString::number(continuityScore)));
    PipelineDiagnostics::logEvent(QStringLiteral("source_text_committed"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(candidate.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(candidate.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(qMax<qint64>(0, candidate.windowEndMs - candidate.windowStartMs))},
                                      {QStringLiteral("source_text_length"), commit.text.size()},
                                      {QStringLiteral("queue_depth"), m_pending.size()},
                                      {QStringLiteral("reason"), boundedReason},
                                      {QStringLiteral("overlap_removed_chars"), candidate.overlapRemovedChars}
                                  });
    return true;
}

ContinuousSpeechSourceAssembler::Outcome ContinuousSpeechSourceAssembler::process(const SttResult &result,
                                                                                  const QString &sourceText,
                                                                                  const qint64 nowMs)
{
    Outcome outcome;
    prune(nowMs);

    PendingCandidate candidate;
    candidate.text = sourceText.simplified();
    candidate.requestId = result.requestId;
    candidate.normalized = normalizedText(candidate.text);
    candidate.chainId = !result.speechEpochId.trimmed().isEmpty()
        ? result.speechEpochId.trimmed()
        : (result.logicalSegmentId.trimmed().isEmpty() ? result.requestId : result.logicalSegmentId.trimmed());
    candidate.windowSequenceId = result.windowSequenceId;
    candidate.windowStartMs = result.windowStartMs;
    candidate.windowEndMs = result.windowEndMs;
    candidate.segmentOpenedAtMs = result.segmentOpenedAtMs;
    candidate.segmentEmittedAtMs = result.segmentEmittedAtMs;
    candidate.completedAtMs = result.completedAtMs;
    candidate.addedAtMs = nowMs;
    candidate.sourceRevision = result.segmentRevision;
    candidate.finalization = result.finalizationWindow;
    candidate.continuation = result.continuation;
    candidate.hasOverlap = result.hasOverlap;
    candidate.previousWindowSequenceId = result.previousWindowSequenceId;
    outcome.pendingCount = m_pending.size();

    if (candidate.normalized.isEmpty())
    {
        outcome.reason = QStringLiteral("empty");
        return outcome;
    }

    const auto logPendingAdd = [this, &candidate](const QString &reason, int score) {
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_PENDING_ADD chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=%6 score=%7")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized))
                    .arg(reason)
                    .arg(score));
    };
    const auto isShortUtteranceSequence = [](const QString &text) {
        const QStringList parts = text.split(QRegularExpression(QStringLiteral("[.!?]+")), Qt::SkipEmptyParts);
        if (parts.isEmpty() || parts.size() > 3)
        {
            return false;
        }
        for (const QString &part : parts)
        {
            QString normalized = part.normalized(QString::NormalizationForm_KC).toCaseFolded();
            normalized.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
            normalized.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
            normalized = normalized.trimmed();
            if (!isShortValidUtterance(normalized))
            {
                return false;
            }
        }
        return true;
    };

    stripProvenBoundaryOverlap(&candidate, nowMs);
    stripLeadingCommittedTail(&candidate, nowMs);

    qint64 duplicateAgeMs = -1;
    if (recentlyCommittedDuplicate(candidate, nowMs, &duplicateAgeMs))
    {
        outcome.duplicateSuppressed = true;
        outcome.reason = QStringLiteral("duplicate_recent_commit");
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_DUPLICATE chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=recent_commit")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(duplicateAgeMs)
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized)));
        return outcome;
    }
    qint64 repeatAgeMs = -1;
    if (hasPriorCommittedOccurrence(candidate, nowMs, &repeatAgeMs))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_REPEAT_OCCURRENCE chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=sequence_separated_repeat")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(repeatAgeMs)
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized)));
    }

    int bestIndex = -1;
    int bestScore = 0;
    for (int i = 0; i < m_pending.size(); ++i)
    {
        const int score = continuityScore(m_pending.at(i), candidate, nowMs);
        if (score > bestScore)
        {
            bestScore = score;
            bestIndex = i;
        }
    }
    outcome.continuityScore = bestScore;

    if (bestIndex >= 0 && bestScore >= kMergeScoreThreshold)
    {
        const PendingCandidate bestPending = m_pending.at(bestIndex);
        const bool candidateHasTerminal = candidate.text.trimmed().endsWith(QLatin1Char('.'))
            || candidate.text.trimmed().endsWith(QLatin1Char('!'))
            || candidate.text.trimmed().endsWith(QLatin1Char('?'));
        const bool candidateLooksComplete = candidate.finalization
            && !candidate.text.contains(QStringLiteral("..."))
            && isMeaningful(candidate.text)
            && (candidateHasTerminal || normalizedTokens(candidate.text).size() >= 8)
            && (!startsWithConnector(candidate.normalized) || normalizedTokens(candidate.text).size() >= 8);
        const bool candidateShortSequence = isShortUtteranceSequence(candidate.text);
        if ((bestPending.text.contains(QStringLiteral("...")) && candidateLooksComplete)
            || (isRiskyFragment(bestPending.text) && candidateShortSequence))
        {
            m_pending.removeAt(bestIndex);
            ++m_pendingInterimResolved;
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_DUPLICATE chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=%7 score=%8")
                        .arg(bestPending.chainId)
                        .arg(bestPending.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - bestPending.addedAtMs)
                        .arg(bestPending.text.size())
                        .arg(normalizedHash(bestPending.normalized))
                        .arg(candidateShortSequence ? QStringLiteral("superseded_by_short_utterance_sequence") : QStringLiteral("superseded_ellipsis_context"))
                        .arg(bestScore));
        }
        else
        {
        PendingCandidate merged = m_pending.takeAt(bestIndex);
        merged.text = mergeTexts(merged.text, candidate.text).left(kMaxMergedChars).simplified();
        merged.normalized = normalizedText(merged.text);
        merged.windowSequenceId = qMax(merged.windowSequenceId, candidate.windowSequenceId);
        merged.windowEndMs = qMax(merged.windowEndMs, candidate.windowEndMs);
        merged.sourceRevision = qMax(merged.sourceRevision, candidate.sourceRevision);
        merged.finalization = merged.finalization || candidate.finalization;
        merged.continuation = merged.continuation || candidate.continuation;
        merged.hasOverlap = merged.hasOverlap || candidate.hasOverlap;
        merged.previousWindowSequenceId = candidate.previousWindowSequenceId;
        merged.overlapRemovedChars += candidate.overlapRemovedChars;
        ++m_pendingInterimResolved;
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_MERGE chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=continuity score=%7 final_len=%8")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(nowMs - merged.addedAtMs)
                    .arg(candidate.text.size())
                    .arg(normalizedHash(merged.normalized))
                    .arg(bestScore)
                    .arg(merged.text.size()));
        candidate = merged;
        }
    }

    if (candidate.normalized.isEmpty())
    {
        outcome.unsafeSuppressed = true;
        outcome.reason = QStringLiteral("suspect_merge_suppressed");
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_UNSAFE_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=0 normalized_hash=%4 reason=suspect_merge_suppressed")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(normalizedHash(candidate.normalized)));
        return outcome;
    }

    const bool risky = isRiskyFragment(candidate.text);
    const QString candidateTrimmed = candidate.text.trimmed();
    const bool candidateHasTerminal = candidateTrimmed.endsWith(QLatin1Char('.'))
        || candidateTrimmed.endsWith(QLatin1Char('!'))
        || candidateTrimmed.endsWith(QLatin1Char('?'));
    const bool cleanCompleteNonFinal = !candidate.finalization
        && candidateHasTerminal
        && !candidate.text.contains(QStringLiteral("..."))
        && !risky
        && normalizedTokens(candidate.text).size() >= 6;
    if (risky && candidate.finalization && !isShortValidUtterance(candidate.normalized))
    {
        m_pending.append(candidate);
        ++m_pendingInterimWaits;
        outcome.held = true;
        outcome.reason = QStringLiteral("risky_finalization_waiting_for_context");
        logPendingAdd(outcome.reason, bestScore);
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_HOLD_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=risky_finalization_waiting_for_context score=%6")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized))
                    .arg(bestScore));
        maybeEmitBoundedCommit(candidate, outcome.reason, nowMs, bestScore, &outcome);
        return outcome;
    }

    const bool rollingContinuationCommit =
        candidate.continuation
        && candidate.hasOverlap
        && isMeaningful(candidate.text)
        && !risky
        && normalizedTokens(candidate.text).size() >= 4;
    if (!candidate.finalization
        && !rollingContinuationCommit
        && !isShortValidUtterance(candidate.normalized)
        && !cleanCompleteNonFinal)
    {
        m_pending.append(candidate);
        ++m_pendingInterimWaits;
        outcome.held = true;
        outcome.reason = QStringLiteral("waiting_for_finalization");
        logPendingAdd(outcome.reason, bestScore);
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_HOLD_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=waiting_for_finalization score=%6")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized))
                    .arg(bestScore));
        maybeEmitBoundedCommit(candidate, outcome.reason, nowMs, bestScore, &outcome);
        return outcome;
    }

    const bool shouldHold = risky && !candidate.finalization;
    if (shouldHold)
    {
        m_pending.append(candidate);
        ++m_pendingInterimWaits;
        outcome.held = true;
        outcome.reason = QStringLiteral("hold_fragment");
        logPendingAdd(outcome.reason, bestScore);
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_HOLD_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=risky_interim score=%6")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized))
                    .arg(bestScore));
        maybeEmitBoundedCommit(candidate, outcome.reason, nowMs, bestScore, &outcome);
        return outcome;
    }

    if (risky && !isMeaningful(candidate.text))
    {
        m_pending.append(candidate);
        ++m_pendingInterimWaits;
        outcome.held = true;
        outcome.reason = QStringLiteral("hold_unsafe_fragment");
        logPendingAdd(outcome.reason, bestScore);
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_HOLD_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=unsafe_fragment score=%6")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized))
                    .arg(bestScore));
        maybeEmitBoundedCommit(candidate, outcome.reason, nowMs, bestScore, &outcome);
        return outcome;
    }

    if (!isMeaningful(candidate.text))
    {
        outcome.unsafeSuppressed = true;
        outcome.reason = QStringLiteral("too_fragmentary");
        logInfo(kLatencyCategory,
                QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_UNSAFE_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=0 source_len=%4 normalized_hash=%5 reason=too_fragmentary")
                    .arg(candidate.chainId)
                    .arg(candidate.windowSequenceId)
                    .arg(m_pending.size())
                    .arg(candidate.text.size())
                    .arg(normalizedHash(candidate.normalized)));
        return outcome;
    }

    outcome.commits.append(makeCommit(candidate, bestScore >= kMergeScoreThreshold ? QStringLiteral("merged_commit") : QStringLiteral("direct_commit"), nowMs));
    outcome.reason = outcome.commits.constFirst().reason;
    PipelineDiagnostics::logEvent(QStringLiteral("source_text_committed"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(candidate.windowSequenceId)},
                                      {QStringLiteral("parent_sequence_id"), QString::number(candidate.previousWindowSequenceId)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(qMax<qint64>(0, candidate.windowEndMs - candidate.windowStartMs))},
                                      {QStringLiteral("source_text_length"), outcome.commits.constFirst().text.size()},
                                      {QStringLiteral("queue_depth"), m_pending.size()},
                                      {QStringLiteral("reason"), outcome.reason},
                                      {QStringLiteral("overlap_removed_chars"), candidate.overlapRemovedChars}
                                  });
    logInfo(kLatencyCategory,
            QStringLiteral("SOURCE_ASSEMBLER_COMMIT chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason='%7' score=%8 final_len=%9")
                .arg(candidate.chainId)
                .arg(candidate.windowSequenceId)
                .arg(m_pending.size())
                .arg(outcome.commits.constFirst().holdMs)
                .arg(candidate.text.size())
                .arg(normalizedHash(candidate.normalized))
                .arg(outcome.reason)
                .arg(bestScore)
                .arg(outcome.commits.constFirst().text.size()));
    return outcome;
}

QVector<ContinuousSpeechSourceAssembler::Commit> ContinuousSpeechSourceAssembler::flushExpired(const qint64 nowMs)
{
    QVector<Commit> commits;
    for (int i = 0; i < m_pending.size();)
    {
        const PendingCandidate pending = m_pending.at(i);
        if ((nowMs - pending.addedAtMs) < kFragmentHoldMs)
        {
            ++i;
            continue;
        }
        const bool risky = isRiskyFragment(pending.text);
        if (risky && (nowMs - pending.addedAtMs) < kRiskyFragmentMaxHoldMs)
        {
            ++i;
            continue;
        }
        m_pending.removeAt(i);
        const QString normalized = pending.normalized;
        const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const QString trimmed = pending.text.trimmed();
        const bool hasTerminal = trimmed.endsWith(QLatin1Char('.'))
            || trimmed.endsWith(QLatin1Char('!'))
            || trimmed.endsWith(QLatin1Char('?'));
        const int sentenceMarkers = pending.text.count(QLatin1Char('.'))
            + pending.text.count(QLatin1Char('!'))
            + pending.text.count(QLatin1Char('?'));
        const bool timeoutFlushSafe = isShortValidUtterance(normalized)
            || (hasTerminal && sentenceMarkers <= 1 && tokens.size() >= 6 && !startsWithConnector(normalized));
        if (isMeaningful(pending.text)
            && !risky
            && timeoutFlushSafe
            && !recentlyCommittedDuplicate(pending, nowMs))
        {
            commits.append(makeCommit(pending, QStringLiteral("timeout_flush"), nowMs));
            ++m_pendingInterimExpired;
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_FLUSH chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=timeout_flush stage=emit")
                        .arg(pending.chainId)
                        .arg(pending.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - pending.addedAtMs)
                        .arg(pending.text.size())
                        .arg(normalizedHash(pending.normalized)));
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_TIMEOUT_FLUSH chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=bounded_delay_elapsed")
                        .arg(pending.chainId)
                        .arg(pending.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - pending.addedAtMs)
                        .arg(pending.text.size())
                        .arg(normalizedHash(pending.normalized)));
        }
        else
        {
            ++m_pendingInterimLost;
            logInfo(kLatencyCategory,
                    QStringLiteral("SOURCE_ASSEMBLER_SUPPRESS_UNSAFE_FRAGMENT chain=%1 seq=%2 pending_count=%3 age_ms=%4 source_len=%5 normalized_hash=%6 reason=%7")
                        .arg(pending.chainId)
                        .arg(pending.windowSequenceId)
                        .arg(m_pending.size())
                        .arg(nowMs - pending.addedAtMs)
                        .arg(pending.text.size())
                        .arg(normalizedHash(pending.normalized))
                        .arg(risky ? QStringLiteral("timeout_risky_fragment") : QStringLiteral("timeout_unsafe")));
        }
    }
    return commits;
}

void ContinuousSpeechSourceAssembler::reset()
{
    m_pending.clear();
    m_recentCommitted.clear();
    resetHeldCandidate();
    m_lastCommittedSourceContextNormalized.clear();
    m_lastEmittedBoundedNormalized.clear();
    m_lastSuccessfulCommitMs = 0;
    m_lastBoundedCommitMs = 0;
    m_commitIndex = 0;
    m_pendingInterimWaits = 0;
    m_pendingInterimResolved = 0;
    m_pendingInterimExpired = 0;
    m_pendingInterimLost = 0;
}

qint64 ContinuousSpeechSourceAssembler::pendingInterimWaits() const { return m_pendingInterimWaits; }
qint64 ContinuousSpeechSourceAssembler::pendingInterimResolved() const { return m_pendingInterimResolved; }
qint64 ContinuousSpeechSourceAssembler::pendingInterimExpired() const { return m_pendingInterimExpired; }
qint64 ContinuousSpeechSourceAssembler::pendingInterimLost() const { return m_pendingInterimLost; }
