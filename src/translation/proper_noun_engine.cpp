#include "translation/proper_noun_engine.h"

#include <QHash>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>

#include "core/utility.h"
#include "translation/gaming_context_engine.h"

namespace
{

const QRegularExpression kLatinTokenPattern(QStringLiteral("\\b[A-Za-z][A-Za-z'\\-]{4,}\\b"));

QRegularExpression makePattern(const QString &term, const bool wholeWord)
{
    const QString escaped = QRegularExpression::escape(term);
    if (wholeWord)
    {
        return QRegularExpression(QStringLiteral("\\b%1\\b").arg(escaped), QRegularExpression::CaseInsensitiveOption);
    }

    return QRegularExpression(escaped, QRegularExpression::CaseInsensitiveOption);
}

QStringList entryForms(const ProperNounDictionary::Entry &entry)
{
    QStringList forms;
    forms.append(entry.canonical);
    if (!entry.render.trimmed().isEmpty()
        && entry.render.compare(entry.canonical, Qt::CaseInsensitive) != 0)
    {
        forms.append(entry.render);
    }
    forms.append(entry.aliases);
    forms.removeDuplicates();
    return forms;
}

QStringList uniqueTermsInOrder(const QStringList &terms)
{
    QStringList filtered;
    filtered.reserve(terms.size());

    QSet<QString> seen;
    for (const QString &term : terms)
    {
        const QString trimmed = term.trimmed();
        if (trimmed.isEmpty())
        {
            continue;
        }

        const QString key = trimmed.toCaseFolded();
        if (seen.contains(key))
        {
            continue;
        }

        seen.insert(key);
        filtered.append(trimmed);
    }

    return filtered;
}

QStringList syntheticAliasesForTerm(const QString &term)
{
    QStringList aliases;
    const QString trimmed = term.trimmed();
    if (trimmed.isEmpty())
    {
        return aliases;
    }

    const QString hyphenToSpace = trimmed;
    if (hyphenToSpace.contains(QLatin1Char('-')))
    {
        aliases.append(QString(hyphenToSpace).replace(QLatin1Char('-'), QLatin1Char(' ')));
    }

    if (trimmed.contains(QLatin1Char(' ')))
    {
        aliases.append(QString(trimmed).replace(QLatin1Char(' '), QLatin1Char('-')));
    }

    if (trimmed.contains(QLatin1Char('\'')))
    {
        aliases.append(QString(trimmed).remove(QLatin1Char('\'')));
    }

    aliases = uniqueTermsInOrder(aliases);
    aliases.removeAll(trimmed);
    return aliases;
}

QStringList preferredContextTerms(const PreparedTranslationContext &context)
{
    return uniqueTermsInOrder(context.protectedProperNouns
                              + context.contextProtectedTerms
                              + context.contextPreserveTerms);
}

bool isLatinWordCharacter(const QChar character)
{
    return (character.isLetterOrNumber() && character.script() == QChar::Script_Latin)
        || character == QLatin1Char('_');
}

QString normalizeLatinConsistencyPunctuation(QString text)
{
    for (int index = 0; index < text.size(); ++index)
    {
        const QChar current = text.at(index);
        const bool hasLeft = index > 0;
        const bool hasRight = (index + 1) < text.size();
        const bool latinNeighbors = hasLeft
            && hasRight
            && isLatinWordCharacter(text.at(index - 1))
            && isLatinWordCharacter(text.at(index + 1));
        if (!latinNeighbors)
        {
            continue;
        }

        switch (current.unicode())
        {
        case 0x2018:
        case 0x2019:
        case 0x02BC:
        case 0xFF07:
            text[index] = QLatin1Char('\'');
            break;
        case 0x2010:
        case 0x2011:
        case 0x2012:
        case 0x2013:
        case 0x2014:
        case 0x2015:
        case 0x2212:
            text[index] = QLatin1Char('-');
            break;
        default:
            break;
        }
    }

    return text;
}

}

bool ProperNounEngine::loadDictionary(const QString &path, QString *errorMessage)
{
    QMutexLocker locker(&m_stateMutex);
    return m_dictionary.loadFromFile(path, errorMessage);
}

bool ProperNounEngine::isEmpty() const
{
    QMutexLocker locker(&m_stateMutex);
    return m_dictionary.isEmpty();
}

QString ProperNounEngine::canonicalize(const QString &sourceText) const
{
    return canonicalize(sourceText, {}, false);
}

QString ProperNounEngine::canonicalize(const QString &sourceText,
                                       const QStringList &preferredTerms,
                                       const bool contextBounded) const
{
    QMutexLocker locker(&m_stateMutex);
    QString normalizedText = normalizeLatinConsistencyPunctuation(Utility::normalizeDisplayText(sourceText));
    if (normalizedText.isEmpty())
    {
        return normalizedText;
    }

    const QVector<ProperNounDictionary::Entry> entries = scopedEntries(preferredTerms, contextBounded);
    if (entries.isEmpty())
    {
        return normalizedText;
    }

    normalizedText = applyCandidates(normalizedText, collectCanonicalizationCandidates(normalizedText, entries));
    normalizedText = canonicalizeFuzzyTokens(normalizedText, entries);
    return Utility::normalizeDisplayText(normalizedText);
}

void ProperNounEngine::protectContext(PreparedTranslationContext *context) const
{
    QMutexLocker locker(&m_stateMutex);
    if (context == nullptr || context->preparedText.isEmpty())
    {
        return;
    }

    const bool contextBounded = !context->activeGameId.trimmed().isEmpty();
    const QVector<ProperNounDictionary::Entry> entries = scopedEntries(preferredContextTerms(*context), contextBounded);
    if (entries.isEmpty())
    {
        return;
    }

    QString preparedText = normalizeLatinConsistencyPunctuation(context->preparedText);
    if (preparedText != context->preparedText)
    {
        context->preparedText = preparedText;
    }

    const QVector<Candidate> candidates = collectProtectionCandidates(preparedText, entries);
    if (candidates.isEmpty())
    {
        return;
    }

    int tokenIndex = 0;
    for (int index = candidates.size() - 1; index >= 0; --index)
    {
        const Candidate &candidate = candidates.at(index);
        const QString token = tokenForIndex(tokenIndex++);
        preparedText.replace(candidate.start, candidate.length, token);
        context->tokenOutputs.insert(token, candidate.replacement);
        if (!context->protectedProperNouns.contains(candidate.replacement, Qt::CaseInsensitive))
        {
            context->protectedProperNouns.append(candidate.replacement);
        }
    }

    context->preparedText = preparedText;
    context->glossaryPrompt = rebuildGlossaryPrompt(*context);
}

QString ProperNounEngine::applyCandidates(const QString &text, const QVector<Candidate> &candidates) const
{
    if (candidates.isEmpty())
    {
        return text;
    }

    QString rewritten = text;
    for (int index = candidates.size() - 1; index >= 0; --index)
    {
        const Candidate &candidate = candidates.at(index);
        rewritten.replace(candidate.start, candidate.length, candidate.replacement);
    }

    return rewritten;
}

QVector<ProperNounDictionary::Entry> ProperNounEngine::scopedEntries(const QStringList &preferredTerms,
                                                                     const bool contextBounded) const
{
    const QVector<ProperNounDictionary::Entry> dictionaryEntries = m_dictionary.entries();
    const QStringList scopedTerms = uniqueTermsInOrder(preferredTerms);
    if (scopedTerms.isEmpty())
    {
        return contextBounded ? QVector<ProperNounDictionary::Entry>{} : dictionaryEntries;
    }

    QSet<QString> comparableKeys;
    QSet<QString> signatureKeys;
    for (const QString &term : scopedTerms)
    {
        const QString comparable = Utility::normalizeComparableText(term);
        if (!comparable.isEmpty())
        {
            comparableKeys.insert(comparable);
        }

        const QString signature = normalizedSignature(term);
        if (!signature.isEmpty())
        {
            signatureKeys.insert(signature);
        }
    }

    QVector<ProperNounDictionary::Entry> scoped;
    QSet<QString> coveredKeys;
    auto markCovered = [&coveredKeys](const ProperNounDictionary::Entry &entry) {
        for (const QString &form : entryForms(entry))
        {
            const QString comparable = Utility::normalizeComparableText(form);
            if (!comparable.isEmpty())
            {
                coveredKeys.insert(comparable);
            }

            const QString signature = ProperNounEngine::normalizedSignature(form);
            if (!signature.isEmpty())
            {
                coveredKeys.insert(signature);
            }
        }
    };

    for (const ProperNounDictionary::Entry &entry : dictionaryEntries)
    {
        bool relevant = false;
        for (const QString &form : entryForms(entry))
        {
            const QString comparable = Utility::normalizeComparableText(form);
            const QString signature = normalizedSignature(form);
            if ((!comparable.isEmpty() && comparableKeys.contains(comparable))
                || (!signature.isEmpty() && signatureKeys.contains(signature)))
            {
                relevant = true;
                break;
            }
        }

        if (!relevant)
        {
            continue;
        }

        scoped.append(entry);
        markCovered(entry);
    }

    for (const QString &term : scopedTerms)
    {
        const QString comparable = Utility::normalizeComparableText(term);
        const QString signature = normalizedSignature(term);
        if ((!comparable.isEmpty() && coveredKeys.contains(comparable))
            || (!signature.isEmpty() && coveredKeys.contains(signature)))
        {
            continue;
        }

        ProperNounDictionary::Entry entry;
        entry.canonical = term;
        entry.render = term;
        entry.aliases = syntheticAliasesForTerm(term);
        entry.wholeWord = true;
        scoped.append(entry);
        markCovered(entry);
    }

    return scoped;
}

QVector<ProperNounEngine::Candidate> ProperNounEngine::collectCanonicalizationCandidates(
    const QString &sourceText,
    const QVector<ProperNounDictionary::Entry> &entries) const
{
    QVector<Candidate> matches;

    for (int entryIndex = 0; entryIndex < entries.size(); ++entryIndex)
    {
        const ProperNounDictionary::Entry &entry = entries.at(entryIndex);
        const QStringList forms = entryForms(entry);
        for (const QString &form : forms)
        {
            const QRegularExpression pattern = makePattern(form, entry.wholeWord);
            auto matchIterator = pattern.globalMatch(sourceText);
            while (matchIterator.hasNext())
            {
                const QRegularExpressionMatch match = matchIterator.next();
                matches.append(Candidate{
                    static_cast<int>(match.capturedStart()),
                    static_cast<int>(match.capturedLength()),
                    entry.canonical,
                    entryIndex
                });
            }
        }
    }

    return filterCandidates(std::move(matches));
}

QVector<ProperNounEngine::Candidate> ProperNounEngine::collectProtectionCandidates(
    const QString &sourceText,
    const QVector<ProperNounDictionary::Entry> &entries) const
{
    QVector<Candidate> matches;

    for (int entryIndex = 0; entryIndex < entries.size(); ++entryIndex)
    {
        const ProperNounDictionary::Entry &entry = entries.at(entryIndex);
        const QStringList forms = entryForms(entry);
        for (const QString &form : forms)
        {
            const QRegularExpression pattern = makePattern(form, entry.wholeWord);
            auto matchIterator = pattern.globalMatch(sourceText);
            while (matchIterator.hasNext())
            {
                const QRegularExpressionMatch match = matchIterator.next();
                matches.append(Candidate{
                    static_cast<int>(match.capturedStart()),
                    static_cast<int>(match.capturedLength()),
                    entry.render,
                    entryIndex
                });
            }
        }
    }

    return filterCandidates(std::move(matches));
}

QVector<ProperNounEngine::Candidate> ProperNounEngine::filterCandidates(QVector<Candidate> candidates) const
{
    std::sort(candidates.begin(), candidates.end(), [](const Candidate &left, const Candidate &right) {
        if (left.start == right.start)
        {
            if (left.length == right.length)
            {
                return left.entryIndex < right.entryIndex;
            }

            return left.length > right.length;
        }

        return left.start < right.start;
    });

    QVector<Candidate> filtered;
    filtered.reserve(candidates.size());

    int lastEnd = -1;
    for (const Candidate &candidate : candidates)
    {
        if (candidate.start >= lastEnd)
        {
            filtered.append(candidate);
            lastEnd = candidate.start + candidate.length;
        }
    }

    return filtered;
}

QString ProperNounEngine::canonicalizeFuzzyTokens(const QString &sourceText,
                                                  const QVector<ProperNounDictionary::Entry> &entries) const
{
    if (entries.isEmpty())
    {
        return sourceText;
    }

    QHash<QString, int> exactSignatureOwners;
    exactSignatureOwners.reserve(entries.size() * 2);
    for (int entryIndex = 0; entryIndex < entries.size(); ++entryIndex)
    {
        const ProperNounDictionary::Entry &entry = entries.at(entryIndex);
        const QStringList forms = entryForms(entry);
        for (const QString &form : forms)
        {
            const QString signature = normalizedSignature(form);
            if (!signature.isEmpty())
            {
                exactSignatureOwners.insert(signature, entryIndex);
            }
        }
    }

    QVector<Candidate> replacements;
    auto iterator = kLatinTokenPattern.globalMatch(sourceText);
    while (iterator.hasNext())
    {
        const QRegularExpressionMatch match = iterator.next();
        const QString token = match.captured();
        const QString tokenSignature = normalizedSignature(token);
        if (tokenSignature.size() < 5 || exactSignatureOwners.contains(tokenSignature))
        {
            continue;
        }

        const int threshold = fuzzyThreshold(tokenSignature);
        if (threshold <= 0)
        {
            continue;
        }

        int bestEntryIndex = -1;
        int bestDistance = threshold + 1;
        bool ambiguous = false;

        for (int entryIndex = 0; entryIndex < entries.size(); ++entryIndex)
        {
            const ProperNounDictionary::Entry &entry = entries.at(entryIndex);
            const QStringList forms = entryForms(entry);
            for (const QString &form : forms)
            {
                const QString signature = normalizedSignature(form);
                if (signature.isEmpty()
                    || signature.front() != tokenSignature.front()
                    || qAbs(signature.size() - tokenSignature.size()) > threshold)
                {
                    continue;
                }

                const int distance = editDistance(tokenSignature, signature, threshold);
                if (distance < 0)
                {
                    continue;
                }

                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    bestEntryIndex = entryIndex;
                    ambiguous = false;
                }
                else if (distance == bestDistance && bestEntryIndex != entryIndex)
                {
                    ambiguous = true;
                }
            }
        }

        if (bestEntryIndex < 0 || ambiguous)
        {
            continue;
        }

        replacements.append(Candidate{
            static_cast<int>(match.capturedStart()),
            static_cast<int>(match.capturedLength()),
            entries.at(bestEntryIndex).canonical,
            bestEntryIndex
        });
    }

    return applyCandidates(sourceText, filterCandidates(std::move(replacements)));
}

QString ProperNounEngine::rebuildGlossaryPrompt(const PreparedTranslationContext &context) const
{
    if (context.tokenOutputs.isEmpty())
    {
        return QString();
    }

    QStringList glossaryLines;
    glossaryLines.reserve(context.tokenOutputs.size());
    for (auto it = context.tokenOutputs.cbegin(); it != context.tokenOutputs.cend(); ++it)
    {
        glossaryLines.append(QStringLiteral("%1 => %2 (keep exact)").arg(it.key(), it.value()));
    }

    glossaryLines.sort();
    return glossaryLines.join(QLatin1Char('\n'));
}

QString ProperNounEngine::tokenForIndex(const int index)
{
    return QStringLiteral("[[NAME_%1]]").arg(index);
}

QString ProperNounEngine::normalizedSignature(const QString &text)
{
    QString signature = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    signature.remove(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]")));
    return signature;
}

int ProperNounEngine::editDistance(const QString &left, const QString &right, const int maxDistance)
{
    if (left == right)
    {
        return 0;
    }

    if (left.isEmpty() || right.isEmpty())
    {
        const int distance = qMax(left.size(), right.size());
        return distance <= maxDistance ? distance : -1;
    }

    if (qAbs(left.size() - right.size()) > maxDistance)
    {
        return -1;
    }

    QVector<int> previous(right.size() + 1);
    QVector<int> current(right.size() + 1);

    for (int column = 0; column <= right.size(); ++column)
    {
        previous[column] = column;
    }

    for (int row = 1; row <= left.size(); ++row)
    {
        current[0] = row;
        int rowBest = current[0];
        for (int column = 1; column <= right.size(); ++column)
        {
            const int substitutionCost = left.at(row - 1) == right.at(column - 1) ? 0 : 1;
            current[column] = qMin(qMin(current[column - 1] + 1, previous[column] + 1),
                                   previous[column - 1] + substitutionCost);
            rowBest = qMin(rowBest, current[column]);
        }

        if (rowBest > maxDistance)
        {
            return -1;
        }

        previous = current;
    }

    const int distance = previous.last();
    return distance <= maxDistance ? distance : -1;
}

int ProperNounEngine::fuzzyThreshold(const QString &signature)
{
    if (signature.size() >= 8)
    {
        return 2;
    }

    if (signature.size() >= 5)
    {
        return 1;
    }

    return 0;
}


