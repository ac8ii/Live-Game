#include "translation/gaming_context_engine.h"

#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

#include "core/utility.h"

namespace
{

QString tokenForIndex(const int index)
{
    return QStringLiteral("[[TERM_%1]]").arg(index);
}

QRegularExpression makePattern(const QString &term, const bool wholeWord)
{
    const QString escaped = QRegularExpression::escape(term);
    if (wholeWord)
    {
        return QRegularExpression(QStringLiteral("\\b%1\\b").arg(escaped), QRegularExpression::CaseInsensitiveOption);
    }
    return QRegularExpression(escaped, QRegularExpression::CaseInsensitiveOption);
}

QString normalizedContextTerm(const QString &term)
{
    return term.trimmed().toCaseFolded();
}

bool containsWholeTerm(const QString &text, const QString &term)
{
    return !term.trimmed().isEmpty() && makePattern(term, true).match(text).hasMatch();
}

const QStringList &globalGameplayKeywords()
{
    static const QStringList keywords{
        QStringLiteral("hp"),
        QStringLiteral("mp"),
        QStringLiteral("xp"),
        QStringLiteral("dps"),
        QStringLiteral("npc"),
        QStringLiteral("cooldown"),
        QStringLiteral("aggro"),
        QStringLiteral("buff"),
        QStringLiteral("debuff"),
        QStringLiteral("respawn"),
        QStringLiteral("checkpoint"),
        QStringLiteral("dungeon"),
        QStringLiteral("inventory"),
        QStringLiteral("item"),
        QStringLiteral("items"),
        QStringLiteral("gear"),
        QStringLiteral("quest"),
        QStringLiteral("raid"),
        QStringLiteral("boss"),
        QStringLiteral("skill"),
        QStringLiteral("ability"),
        QStringLiteral("ultimate"),
        QStringLiteral("tank"),
        QStringLiteral("healer"),
        QStringLiteral("support"),
        QStringLiteral("mana"),
        QStringLiteral("stamina"),
        QStringLiteral("damage"),
        QStringLiteral("heal"),
        QStringLiteral("heals"),
        QStringLiteral("cast"),
        QStringLiteral("combo"),
        QStringLiteral("objective"),
        QStringLiteral("reward"),
        QStringLiteral("loot"),
        QStringLiteral("drop"),
        QStringLiteral("drops"),
        QStringLiteral("phase")
    };
    return keywords;
}

int countContextHits(const QString &sourceText,
                     const QStringList &keywords,
                     const QSet<QString> &ignoredTerms)
{
    int hits = 0;
    QSet<QString> matchedKeywords;

    for (const QString &keyword : keywords)
    {
        const QString normalizedKeyword = normalizedContextTerm(keyword);
        if (normalizedKeyword.isEmpty()
            || ignoredTerms.contains(normalizedKeyword)
            || matchedKeywords.contains(normalizedKeyword))
        {
            continue;
        }

        if (containsWholeTerm(sourceText, keyword))
        {
            matchedKeywords.insert(normalizedKeyword);
            ++hits;
        }
    }

    return hits;
}

}

bool GamingContextEngine::loadDictionary(const QString &path, QString *errorMessage)
{
    TerminologyDictionary loadedDictionary;
    if (!loadedDictionary.loadFromFile(path, errorMessage))
    {
        return false;
    }

    QMutexLocker locker(&m_stateMutex);
    m_dictionary = std::move(loadedDictionary);
    return true;
}

void GamingContextEngine::setEnabled(const bool enabled)
{
    QMutexLocker locker(&m_stateMutex);
    m_enabled = enabled;
}

bool GamingContextEngine::isEnabled() const
{
    QMutexLocker locker(&m_stateMutex);
    return m_enabled;
}

PreparedTranslationContext GamingContextEngine::prepareForTranslation(const QString &sourceText) const
{
    PreparedTranslationContext context;
    context.sourceText = Utility::normalizeDisplayText(sourceText);
    context.preparedText = context.sourceText;

    bool enabled = true;
    QVector<TerminologyDictionary::Entry> entries;
    {
        QMutexLocker locker(&m_stateMutex);
        enabled = m_enabled;
        entries = m_dictionary.entries();
    }

    if (!enabled || entries.isEmpty() || context.preparedText.isEmpty())
    {
        return context;
    }

    const QVector<Candidate> candidates = collectCandidates(context.preparedText, entries);
    if (candidates.isEmpty())
    {
        return context;
    }

    QString prepared = context.preparedText;
    int tokenIndex = 0;
    for (int index = candidates.size() - 1; index >= 0; --index)
    {
        const Candidate &candidate = candidates.at(index);
        const QString token = tokenForIndex(tokenIndex++);
        const QString output = candidate.preserveSource ? candidate.matchedText : candidate.targetText;
        prepared.replace(candidate.start, candidate.length, token);
        context.tokenOutputs.insert(token, output);
    }

    context.preparedText = prepared;

    QStringList glossaryLines;
    glossaryLines.reserve(context.tokenOutputs.size());
    for (auto it = context.tokenOutputs.cbegin(); it != context.tokenOutputs.cend(); ++it)
    {
        glossaryLines.append(QStringLiteral("%1 => %2 (keep exact)").arg(it.key(), it.value()));
    }
    glossaryLines.sort();
    context.glossaryPrompt = glossaryLines.join(QLatin1Char('\n'));
    return context;
}

QString GamingContextEngine::finalizeTranslation(QString translatedText, const PreparedTranslationContext &context) const
{
    translatedText = Utility::normalizeDisplayText(translatedText);

    bool enabled = true;
    {
        QMutexLocker locker(&m_stateMutex);
        enabled = m_enabled;
    }

    if (!enabled || context.tokenOutputs.isEmpty())
    {
        return translatedText;
    }

    for (auto it = context.tokenOutputs.cbegin(); it != context.tokenOutputs.cend(); ++it)
    {
        translatedText.replace(it.key(), it.value(), Qt::CaseSensitive);
    }

    return Utility::normalizeDisplayText(translatedText);
}

bool GamingContextEngine::hasGameplayContext(const QString &sourceText,
                                             const TerminologyDictionary::Entry &entry,
                                             const QString &matchedText) const
{
    if (entry.matchMode != TerminologyDictionary::MatchMode::Contextual)
    {
        return true;
    }

    QSet<QString> ignoredTerms;
    ignoredTerms.insert(normalizedContextTerm(entry.source));
    ignoredTerms.insert(normalizedContextTerm(matchedText));
    for (const QString &alias : entry.aliases)
    {
        ignoredTerms.insert(normalizedContextTerm(alias));
    }

    if (countContextHits(sourceText, entry.contextKeywords, ignoredTerms) > 0)
    {
        return true;
    }

    return countContextHits(sourceText, globalGameplayKeywords(), ignoredTerms) >= 2;
}

QVector<GamingContextEngine::Candidate> GamingContextEngine::collectCandidates(
    const QString &sourceText,
    const QVector<TerminologyDictionary::Entry> &entries) const
{
    QVector<Candidate> matches;

    for (const TerminologyDictionary::Entry &entry : entries)
    {
        const QStringList terms = QStringList(entry.source) + entry.aliases;
        for (const QString &term : terms)
        {
            const QRegularExpression pattern = makePattern(term, entry.wholeWord);
            auto matchIterator = pattern.globalMatch(sourceText);
            while (matchIterator.hasNext())
            {
                const QRegularExpressionMatch match = matchIterator.next();
                if (!hasGameplayContext(sourceText, entry, match.captured()))
                {
                    continue;
                }

                Candidate candidate;
                candidate.start = match.capturedStart();
                candidate.length = match.capturedLength();
                candidate.matchedText = match.captured();
                candidate.targetText = entry.target;
                candidate.preserveSource = entry.preserveSource;
                matches.append(candidate);
            }
        }
    }

    std::sort(matches.begin(), matches.end(), [](const Candidate &lhs, const Candidate &rhs) {
        if (lhs.start == rhs.start)
        {
            return lhs.length > rhs.length;
        }
        return lhs.start < rhs.start;
    });

    QVector<Candidate> filtered;
    int lastEnd = -1;
    for (const Candidate &candidate : matches)
    {
        if (candidate.start >= lastEnd)
        {
            filtered.append(candidate);
            lastEnd = candidate.start + candidate.length;
        }
    }

    return filtered;
}
