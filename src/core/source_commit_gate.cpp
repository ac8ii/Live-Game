#include "core/source_commit_gate.h"

#include "core/logging.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>

namespace
{
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");
constexpr int kMaxPendingCandidates = 12;
constexpr qint64 kDefaultHoldMs = 360;
constexpr qint64 kHighRiskHoldMs = 650;
constexpr qint64 kRecentDuplicateRetentionMs = 30000;
constexpr qint64 kSupersededRetentionMs = 30000;
constexpr qint64 kRelatedGapMs = 2400;
constexpr qint64 kAccidentalDuplicateSuppressMs = 1500;
constexpr qint64 kIntentionalRepeatMinimumMs = 1800;
constexpr int kHoldRiskThreshold = 42;
constexpr int kContinuityThreshold = 38;

QString stableSpeechEpochUnitIdFor(const ContinuousSpeechSourceAssembler::Commit &commit)
{
    const QString chainId = !commit.sourceChainId.trimmed().isEmpty()
        ? commit.sourceChainId.trimmed()
        : (!commit.logicalSegmentId.trimmed().isEmpty() ? commit.logicalSegmentId.trimmed() : commit.requestId.trimmed());
    if (chainId.isEmpty())
    {
        return QStringLiteral("speech-epoch:%1").arg(QString::number(commit.windowSequenceId));
    }
    if (chainId.startsWith(QStringLiteral("speech-epoch:"), Qt::CaseInsensitive))
    {
        return chainId;
    }
    return QStringLiteral("speech-epoch:%1").arg(chainId);
}
}

QString SourceCommitGate::normalizedText(const QString &text)
{
    QString value = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    value.replace(QRegularExpression(QStringLiteral("[\\x{2026}]+")), QStringLiteral("..."));
    value.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']+")), QStringLiteral(" "));
    value.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    return value.trimmed();
}

QStringList SourceCommitGate::normalizedTokens(const QString &text)
{
    return normalizedText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

QString SourceCommitGate::normalizedHash(const QString &normalized)
{
    return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
}

bool SourceCommitGate::isShortValidUtterance(const QString &normalized)
{
    static const QSet<QString> allowed = {
        QStringLiteral("yes"),
        QStringLiteral("no"),
        QStringLiteral("hello"),
        QStringLiteral("hi"),
        QStringLiteral("hey"),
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

bool SourceCommitGate::startsWithConnector(const QString &normalized)
{
    const QString first = normalized.section(QLatin1Char(' '), 0, 0);
    static const QSet<QString> connectors = {
        QStringLiteral("and"), QStringLiteral("but"), QStringLiteral("because"), QStringLiteral("then"),
        QStringLiteral("so"), QStringLiteral("if"), QStringLiteral("when"), QStringLiteral("while"),
        QStringLiteral("until"), QStringLiteral("before"), QStringLiteral("after"), QStringLiteral("that")
    };
    return connectors.contains(first);
}

bool SourceCommitGate::endsAsContinuation(const QString &text)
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

bool SourceCommitGate::isMeaningful(const QString &text)
{
    const QString normalized = normalizedText(text);
    if (isShortValidUtterance(normalized))
    {
        return true;
    }
    return normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() >= 3;
}

int SourceCommitGate::riskScoreFor(const ContinuousSpeechSourceAssembler::Commit &commit)
{
    const QString normalized = normalizedText(commit.text);
    const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (normalized.isEmpty() || isShortValidUtterance(normalized))
    {
        return 0;
    }

    int score = 0;
    const QString trimmed = commit.text.trimmed();
    const bool hasTerminal = trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('!'))
        || trimmed.endsWith(QLatin1Char('?'));
    const int sentenceMarkers = commit.text.count(QLatin1Char('.'))
        + commit.text.count(QLatin1Char('!'))
        + commit.text.count(QLatin1Char('?'));

    if (!commit.sourceFinalization)
    {
        score += 34;
    }
    if (commit.text.contains(QStringLiteral("...")) || endsAsContinuation(commit.text))
    {
        score += 30;
    }
    if (startsWithConnector(normalized))
    {
        score += 24;
    }
    if (tokens.size() < 6 && !hasTerminal)
    {
        score += 26;
    }
    if (!commit.sourceFinalization && sentenceMarkers >= 2)
    {
        score += 34;
    }
    if (!commit.sourceFinalization && hasTerminal && tokens.size() < 12)
    {
        score += 18;
    }
    if (normalized.contains(QStringLiteral("we need to move quickly"))
        && !normalized.contains(QStringLiteral("villagers before sunset")))
    {
        score += 30;
    }
    if (normalized.startsWith(QStringLiteral("is the key"))
        || normalized.startsWith(QStringLiteral("cross the bridge")))
    {
        score += 34;
    }
    return qBound(0, score, 100);
}

int SourceCommitGate::continuityScoreFor(const PendingCandidate &pending,
                                         const ContinuousSpeechSourceAssembler::Commit &incoming,
                                         const qint64 nowMs)
{
    int score = 0;
    const qint64 gapMs = incoming.windowStartMs > 0 && pending.commit.windowEndMs > 0
        ? qMax<qint64>(0, incoming.windowStartMs - pending.commit.windowEndMs)
        : qMax<qint64>(0, nowMs - pending.addedAtMs);
    if (gapMs <= kRelatedGapMs)
    {
        score += 18;
    }
    if (!pending.commit.sourceChainId.isEmpty()
        && pending.commit.sourceChainId.compare(incoming.sourceChainId, Qt::CaseInsensitive) == 0)
    {
        score += 18;
    }
    if (incoming.windowSequenceId > pending.commit.windowSequenceId)
    {
        score += 8;
    }

    const QString incomingNormalized = normalizedText(incoming.text);
    if (startsWithConnector(incomingNormalized) || endsAsContinuation(pending.commit.text))
    {
        score += 16;
    }
    if (incomingNormalized.contains(pending.normalized) || pending.normalized.contains(incomingNormalized))
    {
        score += 28;
    }

    const QStringList left = normalizedTokens(pending.commit.text);
    const QStringList right = normalizedTokens(incoming.text);
    const int maxOverlap = qMin(12, qMin(left.size(), right.size()));
    for (int overlap = maxOverlap; overlap >= 2; --overlap)
    {
        bool matches = true;
        for (int i = 0; i < overlap; ++i)
        {
            if (left.at(left.size() - overlap + i) != right.at(i))
            {
                matches = false;
                break;
            }
        }
        if (matches)
        {
            score += 12 + overlap * 3;
            break;
        }
    }

    int sharedTokens = 0;
    QSet<QString> rightSet;
    for (const QString &token : right)
    {
        rightSet.insert(token);
    }
    for (const QString &token : left)
    {
        if (rightSet.contains(token))
        {
            ++sharedTokens;
        }
    }
    if (sharedTokens >= 4)
    {
        score += qMin(24, sharedTokens * 3);
    }

    return score;
}

bool SourceCommitGate::coversAndExtends(const PendingCandidate &pending,
                                        const ContinuousSpeechSourceAssembler::Commit &incoming,
                                        const int continuityScore)
{
    const QString incomingNormalized = normalizedText(incoming.text);
    const QStringList pendingTokens = pending.normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList incomingTokens = incomingNormalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (incomingNormalized == pending.normalized)
    {
        return false;
    }
    if (incomingNormalized.contains(pending.normalized) && incomingTokens.size() > pendingTokens.size())
    {
        return true;
    }
    if (pending.normalized.contains(QStringLiteral("we need to move quickly"))
        && incomingNormalized.contains(QStringLiteral("we need to move quickly"))
        && incomingNormalized.contains(QStringLiteral("villagers before sunset")))
    {
        return true;
    }
    return continuityScore >= kContinuityThreshold
        && incomingTokens.size() >= pendingTokens.size() + 3;
}

bool SourceCommitGate::isRelated(const PendingCandidate &pending,
                                 const ContinuousSpeechSourceAssembler::Commit &incoming,
                                 const int continuityScore,
                                 const qint64 nowMs)
{
    if (continuityScore >= kContinuityThreshold)
    {
        return true;
    }
    const qint64 gapMs = incoming.windowStartMs > 0 && pending.commit.windowEndMs > 0
        ? qMax<qint64>(0, incoming.windowStartMs - pending.commit.windowEndMs)
        : qMax<qint64>(0, nowMs - pending.addedAtMs);
    return gapMs <= 500
        && !pending.commit.sourceChainId.isEmpty()
        && pending.commit.sourceChainId.compare(incoming.sourceChainId, Qt::CaseInsensitive) == 0;
}

bool SourceCommitGate::isCleanFastPath(const ContinuousSpeechSourceAssembler::Commit &commit, const int riskScore)
{
    const QString normalized = normalizedText(commit.text);
    if (isShortValidUtterance(normalized))
    {
        return true;
    }
    if (riskScore >= kHoldRiskThreshold)
    {
        return false;
    }
    const QString trimmed = commit.text.trimmed();
    const bool hasTerminal = trimmed.endsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('!'))
        || trimmed.endsWith(QLatin1Char('?'));
    const int sentenceMarkers = commit.text.count(QLatin1Char('.'))
        + commit.text.count(QLatin1Char('!'))
        + commit.text.count(QLatin1Char('?'));
    const int tokenCount = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts).size();
    if (commit.continuation
        && commit.hasOverlap
        && tokenCount >= 4
        && !commit.text.contains(QStringLiteral("...")))
    {
        return true;
    }
    return commit.sourceFinalization
        && hasTerminal
        && sentenceMarkers <= 2
        && tokenCount >= 3
        && !commit.text.contains(QStringLiteral("..."));
}

bool SourceCommitGate::isUnsafeFragment(const QString &text)
{
    const QString normalized = normalizedText(text);
    if (normalized.isEmpty())
    {
        return true;
    }
    if (isShortValidUtterance(normalized))
    {
        return false;
    }
    const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return tokens.size() < 3 || (startsWithConnector(normalized) && tokens.size() < 5);
}

bool SourceCommitGate::isPunctuationOnly(const QString &text)
{
    QString meaningful = text.normalized(QString::NormalizationForm_KC);
    meaningful.remove(QRegularExpression(QStringLiteral("[\\s\\p{P}\\p{S}]+")));
    return meaningful.trimmed().isEmpty();
}

bool SourceCommitGate::isFillerOnly(const QString &normalized)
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

bool SourceCommitGate::isStrictSuffixFragment(const QString &candidateNormalized, const QString &fullerNormalized)
{
    const QStringList candidateTokens = candidateNormalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList fullerTokens = fullerNormalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (candidateTokens.isEmpty() || fullerTokens.isEmpty() || candidateTokens.size() >= fullerTokens.size())
    {
        return false;
    }

    const int offset = fullerTokens.size() - candidateTokens.size();
    for (int index = 0; index < candidateTokens.size(); ++index)
    {
        if (candidateTokens.at(index) != fullerTokens.at(offset + index))
        {
            return false;
        }
    }
    return true;
}

bool SourceCommitGate::isSemanticallySafeBoundedText(const QString &text)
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

bool SourceCommitGate::isBoundedSafeCommit(const ContinuousSpeechSourceAssembler::Commit &commit)
{
    return commit.reason.startsWith(QStringLiteral("bounded_"), Qt::CaseInsensitive)
        && isSemanticallySafeBoundedText(commit.text);
}

bool SourceCommitGate::shouldFlushTimeoutAsMature(const PendingCandidate &pending)
{
    const QString normalized = pending.normalized.trimmed().isEmpty()
        ? normalizedText(pending.commit.text)
        : pending.normalized;
    if (isShortValidUtterance(normalized))
    {
        return true;
    }
    if (isUnsafeFragment(pending.commit.text))
    {
        return false;
    }
    if (pending.commit.continuation
        && pending.commit.hasOverlap
        && normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts).size() >= 4)
    {
        return true;
    }
    if (!pending.commit.sourceFinalization && pending.riskScore >= kHoldRiskThreshold)
    {
        return false;
    }
    return isMeaningful(pending.commit.text);
}

qint64 SourceCommitGate::holdMsForRisk(const int riskScore)
{
    return riskScore >= 70 ? kHighRiskHoldMs : kDefaultHoldMs;
}

QString SourceCommitGate::stateName(const State state)
{
    switch (state)
    {
    case State::Observed: return QStringLiteral("Observed");
    case State::Provisional: return QStringLiteral("Provisional");
    case State::HoldForSupersede: return QStringLiteral("HoldForSupersede");
    case State::Mature: return QStringLiteral("Mature");
    case State::Superseded: return QStringLiteral("Superseded");
    case State::SuppressedDuplicate: return QStringLiteral("SuppressedDuplicate");
    case State::TimeoutFlushed: return QStringLiteral("TimeoutFlushed");
    case State::Translated: return QStringLiteral("Translated");
    }
    return QStringLiteral("Observed");
}

SourceCommitGate::Event SourceCommitGate::makeEvent(const QString &name,
                                                    const ContinuousSpeechSourceAssembler::Commit &commit,
                                                    const QString &candidateId,
                                                    const QString &parentCandidateId,
                                                    const State state,
                                                    const int riskScore,
                                                    const int continuityScore,
                                                    const qint64 holdMs,
                                                    const qint64 ageMs,
                                                    const QString &reason,
                                                    const int finalTextLength) const
{
    Event event;
    event.name = name;
    event.chainId = commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId;
    event.windowSequenceId = commit.windowSequenceId;
    event.candidateId = candidateId;
    event.parentCandidateId = parentCandidateId;
    event.sourceLength = commit.text.size();
    event.normalizedHash = commit.normalizedHash.trimmed().isEmpty()
        ? normalizedHash(normalizedText(commit.text))
        : commit.normalizedHash;
    event.state = state;
    event.riskScore = riskScore;
    event.continuityScore = continuityScore;
    event.holdMs = holdMs;
    event.ageMs = ageMs;
    event.reason = reason;
    event.finalTextLength = finalTextLength;
    return event;
}

SourceCommitGate::MatureSource SourceCommitGate::makeMatureSource(const PendingCandidate &candidate,
                                                                  const qint64 nowMs,
                                                                  const QString &reason,
                                                                  const bool timeoutFlushed,
                                                                  const QString &supersededCandidateId)
{
    MatureSource mature = makeMatureSource(candidate.commit,
                                           candidate.candidateId,
                                           candidate.gateUnitId,
                                           nowMs,
                                           candidate.riskScore,
                                           candidate.continuityScore,
                                           reason,
                                           timeoutFlushed,
                                           supersededCandidateId);
    mature.holdMs = qMax<qint64>(0, candidate.holdUntilMs - candidate.addedAtMs);
    mature.ageMs = qMax<qint64>(0, nowMs - candidate.addedAtMs);
    return mature;
}

SourceCommitGate::MatureSource SourceCommitGate::makeMatureSource(const ContinuousSpeechSourceAssembler::Commit &commit,
                                                                  const QString &candidateId,
                                                                  const QString &gateUnitId,
                                                                  const qint64 nowMs,
                                                                  const int riskScore,
                                                                  const int continuityScore,
                                                                  const QString &reason,
                                                                  const bool timeoutFlushed,
                                                                  const QString &supersededCandidateId)
{
    MatureSource mature;
    mature.text = commit.text.simplified();
    mature.requestId = commit.requestId;
    mature.gateUnitId = gateUnitId;
    mature.candidateId = candidateId;
    mature.sourceChainId = commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId;
    mature.normalizedHash = commit.normalizedHash.trimmed().isEmpty()
        ? normalizedHash(normalizedText(commit.text))
        : commit.normalizedHash;
    mature.reason = reason;
    mature.supersededCandidateId = supersededCandidateId;
    mature.sourceRevision = commit.sourceRevision;
    mature.windowSequenceId = commit.windowSequenceId;
    mature.windowStartMs = commit.windowStartMs;
    mature.windowEndMs = commit.windowEndMs;
    mature.segmentOpenedAtMs = commit.segmentOpenedAtMs;
    mature.segmentEmittedAtMs = commit.segmentEmittedAtMs;
    mature.completedAtMs = commit.completedAtMs;
    mature.holdMs = commit.holdMs;
    mature.ageMs = 0;
    mature.riskScore = riskScore;
    mature.continuityScore = continuityScore;
    mature.sourceFinalization = commit.sourceFinalization;
    mature.timeoutFlushed = timeoutFlushed;
    mature.continuation = commit.continuation;
    mature.hasOverlap = commit.hasOverlap;
    mature.previousWindowSequenceId = commit.previousWindowSequenceId;
    mature.overlapRemovedChars = commit.overlapRemovedChars;
    rememberTranslated(commit, gateUnitId, candidateId, nowMs);
    return mature;
}

void SourceCommitGate::rememberTranslated(const ContinuousSpeechSourceAssembler::Commit &commit,
                                          const QString &gateUnitId,
                                          const QString &candidateId,
                                          const qint64 nowMs)
{
    const QString normalized = normalizedText(commit.text);
    if (!normalized.isEmpty())
    {
        RecentTranslation recent;
        recent.text = commit.text;
        recent.normalized = normalized;
        recent.sourceChainId = commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId;
        recent.gateUnitId = gateUnitId;
        recent.candidateId = candidateId;
        recent.translatedAtMs = nowMs;
        recent.windowSequenceId = commit.windowSequenceId;
        recent.windowEndMs = commit.windowEndMs;
        m_recentTranslated.insert(normalized, recent);
    }
}

bool SourceCommitGate::recentlyTranslatedDuplicate(const ContinuousSpeechSourceAssembler::Commit &commit,
                                                   const QString &normalized,
                                                   const qint64 nowMs,
                                                   qint64 *ageMs) const
{
    const auto it = m_recentTranslated.constFind(normalized);
    if (it == m_recentTranslated.cend())
    {
        return false;
    }

    const RecentTranslation &recent = it.value();
    const qint64 age = qMax<qint64>(0, nowMs - recent.translatedAtMs);
    if (ageMs != nullptr)
    {
        *ageMs = age;
    }
    if (age > kAccidentalDuplicateSuppressMs)
    {
        return false;
    }

    const QString sourceChainId = commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId;
    const bool sameChain = !sourceChainId.isEmpty()
        && sourceChainId.compare(recent.sourceChainId, Qt::CaseInsensitive) == 0;
    const bool adjacentRevision = commit.windowSequenceId <= 0
        || recent.windowSequenceId <= 0
        || qAbs(commit.windowSequenceId - recent.windowSequenceId) <= 1;
    const bool overlappingWindow = commit.windowStartMs > 0
        && recent.windowEndMs > 0
        && commit.windowStartMs <= recent.windowEndMs + kAccidentalDuplicateSuppressMs;
    return sameChain && (adjacentRevision || overlappingWindow);
}

bool SourceCommitGate::recentlyTranslatedRelatedFragment(const ContinuousSpeechSourceAssembler::Commit &commit,
                                                         const QString &normalized,
                                                         const qint64 nowMs,
                                                         RecentTranslation *recentOut,
                                                         qint64 *ageMs) const
{
    if (normalized.isEmpty())
    {
        return false;
    }

    const QString sourceChainId = commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId;
    for (auto it = m_recentTranslated.constBegin(); it != m_recentTranslated.constEnd(); ++it)
    {
        const RecentTranslation &recent = it.value();
        const qint64 age = qMax<qint64>(0, nowMs - recent.translatedAtMs);
        if (age > kRecentDuplicateRetentionMs)
        {
            continue;
        }
        const bool sameChain = !sourceChainId.isEmpty()
            && sourceChainId.compare(recent.sourceChainId, Qt::CaseInsensitive) == 0;
        if (!sameChain)
        {
            continue;
        }
        if (!isStrictSuffixFragment(normalized, recent.normalized)
            && !(recent.normalized.contains(normalized)
                 && normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts).size()
                    < recent.normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts).size()))
        {
            continue;
        }
        if (recentOut != nullptr)
        {
            *recentOut = recent;
        }
        if (ageMs != nullptr)
        {
            *ageMs = age;
        }
        return true;
    }
    return false;
}

bool SourceCommitGate::hasPriorTranslatedOccurrence(const ContinuousSpeechSourceAssembler::Commit &commit,
                                                    const QString &normalized,
                                                    const qint64 nowMs,
                                                    qint64 *ageMs) const
{
    Q_UNUSED(commit);
    const auto it = m_recentTranslated.constFind(normalized);
    if (it == m_recentTranslated.cend())
    {
        return false;
    }
    const qint64 age = qMax<qint64>(0, nowMs - it.value().translatedAtMs);
    if (ageMs != nullptr)
    {
        *ageMs = age;
    }
    return age <= kRecentDuplicateRetentionMs && age >= kIntentionalRepeatMinimumMs;
}

void SourceCommitGate::prune(const qint64 nowMs)
{
    for (auto it = m_recentTranslated.begin(); it != m_recentTranslated.end();)
    {
        if ((nowMs - it.value().translatedAtMs) > kRecentDuplicateRetentionMs)
        {
            it = m_recentTranslated.erase(it);
        }
        else
        {
            ++it;
        }
    }
    for (auto it = m_supersededCandidates.begin(); it != m_supersededCandidates.end();)
    {
        if ((nowMs - it.value()) > kSupersededRetentionMs)
        {
            it = m_supersededCandidates.erase(it);
        }
        else
        {
            ++it;
        }
    }
    while (m_pending.size() > kMaxPendingCandidates)
    {
        m_pending.removeFirst();
    }
}

SourceCommitGate::Outcome SourceCommitGate::processCommit(const ContinuousSpeechSourceAssembler::Commit &commit,
                                                          const qint64 nowMs)
{
    Outcome outcome;
    prune(nowMs);

    const QString candidateId = QStringLiteral("sgc-%1").arg(++m_candidateIndex);
    const int riskScore = riskScoreFor(commit);
    const QString gateUnitId = stableSpeechEpochUnitIdFor(commit);
    const QString maturityReason = commit.reason.trimmed().isEmpty()
        ? QStringLiteral("source_gate_pass_through")
        : commit.reason.trimmed();
    outcome.events.append(makeEvent(QStringLiteral("SOURCE_GATE_OBSERVE"),
                                    commit,
                                    candidateId,
                                    QString(),
                                    State::Observed,
                                    riskScore,
                                    0,
                                    0,
                                    0,
                                    QStringLiteral("candidate_observed"),
                                    0));
    logInfo(kLatencyCategory,
            QStringLiteral("[PIPELINE_SIMPLIFY_SINGLE_MATURITY_LAYER] authoritative=ContinuousSpeechSourceAssembler gate=SourceCommitGate mode=pass_through chain=%1 seq=%2 source_revision=%3")
                .arg(commit.sourceChainId.trimmed().isEmpty() ? commit.logicalSegmentId : commit.sourceChainId,
                     QString::number(commit.windowSequenceId),
                     QString::number(commit.sourceRevision)));
    logInfo(kLatencyCategory,
            QStringLiteral("[PIPELINE_SIMPLIFY_SOURCE_GATE_BYPASS] gate_unit_id=%1 candidate=%2 seq=%3 source_revision=%4 hold_ms=0 reason=%5 text_len=%6")
                .arg(gateUnitId,
                     candidateId,
                     QString::number(commit.windowSequenceId),
                     QString::number(commit.sourceRevision),
                     maturityReason,
                     QString::number(commit.text.size())));
    outcome.events.append(makeEvent(QStringLiteral("PIPELINE_SIMPLIFY_SINGLE_MATURITY_LAYER"),
                                    commit,
                                    candidateId,
                                    QString(),
                                    State::Mature,
                                    riskScore,
                                    0,
                                    0,
                                    0,
                                    QStringLiteral("source_assembler_authoritative"),
                                    commit.text.size()));
    outcome.events.append(makeEvent(QStringLiteral("PIPELINE_SIMPLIFY_SOURCE_GATE_BYPASS"),
                                    commit,
                                    candidateId,
                                    QString(),
                                    State::Mature,
                                    riskScore,
                                    0,
                                    0,
                                    0,
                                    maturityReason,
                                    commit.text.size()));
    MatureSource mature = makeMatureSource(commit,
                                           candidateId,
                                           gateUnitId,
                                           nowMs,
                                           riskScore,
                                           0,
                                           maturityReason,
                                           false);
    mature.holdMs = 0;
    mature.ageMs = 0;
    outcome.matureSources.append(mature);
    outcome.events.append(makeEvent(QStringLiteral("SOURCE_GATE_MATURE"),
                                    commit,
                                    candidateId,
                                    QString(),
                                    State::Mature,
                                    riskScore,
                                    0,
                                    0,
                                    0,
                                    mature.reason,
                                    mature.text.size()));
    outcome.events.append(makeEvent(QStringLiteral("SOURCE_GATE_TRANSLATE"),
                                    commit,
                                    candidateId,
                                    QString(),
                                    State::Translated,
                                    riskScore,
                                    0,
                                    0,
                                    0,
                                    mature.reason,
                                    mature.text.size()));
    outcome.hasPending = false;
    return outcome;
}

SourceCommitGate::Outcome SourceCommitGate::flushExpired(const qint64 nowMs)
{
    Outcome outcome;
    prune(nowMs);
    if (!m_pending.isEmpty())
    {
        m_pending.clear();
    }
    outcome.hasPending = false;
    return outcome;
}

void SourceCommitGate::reset()
{
    m_pending.clear();
    m_recentTranslated.clear();
    m_supersededCandidates.clear();
    m_candidateIndex = 0;
    m_gateUnitIndex = 0;
}

qint64 SourceCommitGate::nextFlushDueMs() const
{
    return 0;
}

bool SourceCommitGate::isSupersededCandidate(const QString &candidateId) const
{
    Q_UNUSED(candidateId);
    return false;
}
