#include "core/stt_sanity_guard.h"

#include <QSet>
#include <QRegularExpression>

#include "core/utility.h"

namespace
{

bool containsAny(const QString &text, const QStringList &needles)
{
    for (const QString &needle : needles)
    {
        if (text.contains(needle))
        {
            return true;
        }
    }
    return false;
}

QStringList matchedSignalsFor(const QString &folded)
{
    static const QStringList kSignals{
        QStringLiteral("tell"),
        QStringLiteral("villagers"),
        QStringLiteral("help"),
        QStringLiteral("signal"),
        QStringLiteral("harbor"),
        QStringLiteral("captain"),
        QStringLiteral("light"),
        QStringLiteral("rescue"),
        QStringLiteral("protect"),
        QStringLiteral("allies"),
        QStringLiteral("coming")
    };

    QStringList matches;
    QSet<QString> seen;
    for (const QString &signal : kSignals)
    {
        const QRegularExpression pattern(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(signal)));
        if (folded.contains(pattern) && !seen.contains(signal))
        {
            seen.insert(signal);
            matches.push_back(signal);
        }
    }
    return matches;
}

bool hasProtectedHellTerm(const QStringList &protectedTerms,
                          const QStringList &preserveTerms,
                          const QStringList &allowedLatinTerms)
{
    const QStringList terms = protectedTerms + preserveTerms + allowedLatinTerms;
    for (const QString &term : terms)
    {
        const QString normalized = Utility::normalizeComparableText(term);
        if (normalized == QStringLiteral("hell"))
        {
            return true;
        }
    }
    return false;
}

} // namespace

SttSanityDecision SttSanityGuard::apply(const QString &text,
                                        const QStringList &protectedTerms,
                                        const QStringList &preserveTerms,
                                        const QStringList &allowedLatinTerms)
{
    SttSanityDecision decision;
    decision.text = Utility::normalizeDisplayText(text);
    decision.ruleId = QStringLiteral("help_vs_hell_rescue_context");

    const QString folded = Utility::normalizeComparableText(decision.text);
    if (folded.isEmpty())
    {
        return decision;
    }

    static const QRegularExpression rescuePattern(
        QStringLiteral("\\btell\\s+(the\\s+)?([a-z]+(?:\\s+[a-z]+){0,3})\\s+that\\s+hell\\s+is\\s+coming\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = rescuePattern.match(folded);
    if (!match.hasMatch())
    {
        return decision;
    }

    const QString group = match.captured(2).trimmed();
    const bool notifiedPeople = containsAny(group,
                                            {QStringLiteral("people"),
                                             QStringLiteral("group"),
                                             QStringLiteral("villagers"),
                                             QStringLiteral("allies"),
                                             QStringLiteral("civilians")});
    decision.matchedSignals = matchedSignalsFor(folded);
    const bool literalHellContext = containsAny(folded,
                                                {QStringLiteral("gates of hell"),
                                                 QStringLiteral("hellfire"),
                                                 QStringLiteral("demon"),
                                                 QStringLiteral("infernal"),
                                                 QStringLiteral("abyss"),
                                                 QStringLiteral("underworld"),
                                                 QStringLiteral("go to hell")});
    const bool protectedHell = hasProtectedHellTerm(protectedTerms, preserveTerms, allowedLatinTerms);
    if (notifiedPeople && decision.matchedSignals.size() >= 2 && !literalHellContext && !protectedHell)
    {
        QRegularExpression visiblePattern(
            QStringLiteral("\\b(tell\\s+(?:the\\s+)?(?:[A-Za-z]+(?:\\s+[A-Za-z]+){0,3})\\s+that\\s+)hell(\\s+is\\s+coming\\b)"),
            QRegularExpression::CaseInsensitiveOption);
        decision.text.replace(visiblePattern, QStringLiteral("\\1help\\2"));
        decision.text = Utility::normalizeDisplayText(decision.text);
        decision.corrected = decision.text != Utility::normalizeDisplayText(text);
        decision.reason = QStringLiteral("rescue_notification_context");
        return decision;
    }

    decision.suspect = true;
    decision.reason = literalHellContext
        ? QStringLiteral("literal_hell_context_present")
        : (protectedHell ? QStringLiteral("protected_hell_term") : QStringLiteral("weak_rescue_context"));
    return decision;
}
