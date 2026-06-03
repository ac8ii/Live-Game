#include "translation/arabic_name_renderer.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringView>
#include <QVector>

#include <algorithm>

#include "core/utility.h"

namespace
{

const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kLatinLetterPattern(QStringLiteral("[A-Za-z]"));
const QRegularExpression kCapitalizedLatinTokenPattern(QStringLiteral("\\b[A-Z][A-Za-z'\\-]{1,}\\b"));

struct Candidate
{
    int start = 0;
    int length = 0;
    QString replacement;
};

const QSet<QString> &ignoredAbbreviations()
{
    static const QSet<QString> abbreviations{
        QStringLiteral("HP"),
        QStringLiteral("MP"),
        QStringLiteral("XP"),
        QStringLiteral("FP"),
        QStringLiteral("DPS"),
        QStringLiteral("FPS"),
        QStringLiteral("UI"),
        QStringLiteral("HUD"),
        QStringLiteral("AOE"),
        QStringLiteral("CC"),
        QStringLiteral("ER"),
        QStringLiteral("EM"),
        QStringLiteral("CR"),
        QStringLiteral("CD"),
        QStringLiteral("MS"),
        QStringLiteral("C0"),
        QStringLiteral("C1"),
        QStringLiteral("C2"),
        QStringLiteral("C3"),
        QStringLiteral("C4"),
        QStringLiteral("C5"),
        QStringLiteral("C6")
    };

    return abbreviations;
}

const QSet<QString> &ignoredLeadingWords()
{
    static const QSet<QString> words{
        QStringLiteral("a"),
        QStringLiteral("ability"),
        QStringLiteral("an"),
        QStringLiteral("and"),
        QStringLiteral("attack"),
        QStringLiteral("boss"),
        QStringLiteral("buff"),
        QStringLiteral("but"),
        QStringLiteral("cooldown"),
        QStringLiteral("damage"),
        QStringLiteral("debuff"),
        QStringLiteral("for"),
        QStringLiteral("from"),
        QStringLiteral("healer"),
        QStringLiteral("hud"),
        QStringLiteral("in"),
        QStringLiteral("loot"),
        QStringLiteral("of"),
        QStringLiteral("on"),
        QStringLiteral("or"),
        QStringLiteral("quest"),
        QStringLiteral("skill"),
        QStringLiteral("support"),
        QStringLiteral("tank"),
        QStringLiteral("the"),
        QStringLiteral("to"),
        QStringLiteral("ui"),
        QStringLiteral("with")
    };

    return words;
}

QString normalizedArabicLookup(QString text)
{
    text = Utility::normalizeComparableText(text);
    text.remove(QLatin1Char(' '));
    return text;
}

bool containsLatinLetters(const QString &text)
{
    return kLatinLetterPattern.match(text).hasMatch();
}

bool containsArabicLetters(const QString &text)
{
    return kArabicLetterPattern.match(text).hasMatch();
}

bool isLatinSeparator(const QChar character)
{
    return character.isSpace()
        || character == QLatin1Char('-')
        || character == QLatin1Char('\'')
        || character == QChar(0x2019);
}

QString upperToken(QStringView token)
{
    return token.toString().toUpper();
}

QString foldedToken(QStringView token)
{
    return token.toString().toCaseFolded();
}

QString knownNameTransliteration(QStringView token)
{
    QString folded = foldedToken(token);
    folded.remove(QLatin1Char(' '));
    folded.remove(QLatin1Char('-'));
    folded.remove(QLatin1Char('\''));
    folded.remove(QChar(0x2019));
    if (folded == QStringLiteral("taygeto"))
    {
        return QStringLiteral("\u062a\u0627\u064a\u063a\u064a\u062a\u0648");
    }
    return QString();
}

void appendArabic(QString *output, const char *text)
{
    output->append(QString::fromUtf8(text));
}

QVector<Candidate> filterCandidates(QVector<Candidate> candidates)
{
    std::sort(candidates.begin(), candidates.end(), [](const Candidate &left, const Candidate &right) {
        if (left.start == right.start)
        {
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

}

QString ArabicNameRenderer::renderArabicNames(const QString &text,
                                              const QStringList &protectedTerms,
                                              const QStringList &allowedLatinTerms) const
{
    const QString normalizedText = Utility::normalizeDisplayText(text);
    if (normalizedText.isEmpty() || !containsArabicLetters(normalizedText) || !containsLatinLetters(normalizedText))
    {
        return normalizedText;
    }

    QVector<Candidate> candidates;
    candidates.reserve(protectedTerms.size() + 4);

    for (const QString &term : protectedTerms)
    {
        const QString trimmedTerm = term.trimmed();
        if (trimmedTerm.isEmpty() || !containsLatinLetters(trimmedTerm))
        {
            continue;
        }

        if (isIgnoredAbbreviation(QStringView(trimmedTerm)))
        {
            continue;
        }

        const QRegularExpression pattern(QRegularExpression::escape(trimmedTerm),
                                         QRegularExpression::CaseInsensitiveOption);
        auto iterator = pattern.globalMatch(normalizedText);
        while (iterator.hasNext())
        {
            const QRegularExpressionMatch match = iterator.next();
            const QStringView candidateView(normalizedText.constData() + match.capturedStart(), match.capturedLength());
            if (isAllowedLatinTerm(candidateView, allowedLatinTerms))
            {
                continue;
            }

            const QString replacement = transliterateLatinSequence(candidateView);
            if (!replacement.isEmpty())
            {
                candidates.append(Candidate{static_cast<int>(match.capturedStart()), static_cast<int>(match.capturedLength()), replacement});
            }
        }
    }

    auto iterator = kCapitalizedLatinTokenPattern.globalMatch(normalizedText);
    while (iterator.hasNext())
    {
        const QRegularExpressionMatch match = iterator.next();
        int start = match.capturedStart();
        int end = match.capturedEnd();
        int scan = end;
        while (scan < normalizedText.size())
        {
            int separatorStart = scan;
            while (scan < normalizedText.size() && normalizedText.at(scan).isSpace())
            {
                ++scan;
            }

            if (separatorStart == scan)
            {
                break;
            }

            const QRegularExpressionMatch nextMatch = kCapitalizedLatinTokenPattern.match(normalizedText, scan);
            if (!nextMatch.hasMatch() || nextMatch.capturedStart() != scan)
            {
                break;
            }

            const QStringView nextTokenView(normalizedText.constData() + nextMatch.capturedStart(),
                                            nextMatch.capturedLength());
            if (isIgnoredAbbreviation(nextTokenView) || isIgnoredLeadingWord(nextTokenView))
            {
                break;
            }

            end = nextMatch.capturedEnd();
            scan = end;
        }

        const QStringView candidateView(normalizedText.constData() + start, end - start);
        if (isAllowedLatinTerm(candidateView, allowedLatinTerms))
        {
            continue;
        }

        if (!isProtectedLatinTerm(candidateView, protectedTerms))
        {
            const QStringView firstToken(normalizedText.constData() + match.capturedStart(), match.capturedLength());
            if (isIgnoredAbbreviation(firstToken)
                || isIgnoredLeadingWord(firstToken)
                || !isLikelyCapitalizedNameToken(firstToken))
            {
                continue;
            }
        }

        const QString replacement = transliterateLatinSequence(candidateView);
        if (!replacement.isEmpty())
        {
            candidates.append(Candidate{start, end - start, replacement});
        }
    }

    candidates = filterCandidates(std::move(candidates));
    if (candidates.isEmpty())
    {
        return normalizedText;
    }

    QString rewritten = normalizedText;
    for (int index = candidates.size() - 1; index >= 0; --index)
    {
        const Candidate &candidate = candidates.at(index);
        rewritten.replace(candidate.start, candidate.length, candidate.replacement);
    }

    return Utility::normalizeDisplayText(rewritten);
}

QString ArabicNameRenderer::transliterateName(const QString &text) const
{
    return transliterateLatinSequence(QStringView(text));
}

bool ArabicNameRenderer::containsArabicNameVariant(const QString &text, const QString &latinTerm) const
{
    const QString trimmedTerm = latinTerm.trimmed();
    if (trimmedTerm.isEmpty() || !containsLatinLetters(trimmedTerm))
    {
        return false;
    }

    if (isIgnoredAbbreviation(QStringView(trimmedTerm)))
    {
        return containsLatinLetters(text)
            && Utility::normalizeComparableText(text).contains(Utility::normalizeComparableText(trimmedTerm));
    }

    const QString rendered = transliterateLatinSequence(QStringView(trimmedTerm));
    if (rendered.isEmpty())
    {
        return false;
    }

    const QString normalizedText = normalizedArabicLookup(text);
    const QString normalizedRendered = normalizedArabicLookup(rendered);
    return !normalizedRendered.isEmpty() && normalizedText.contains(normalizedRendered);
}

bool ArabicNameRenderer::isProtectedLatinTerm(QStringView candidate, const QStringList &protectedTerms) const
{
    const QString foldedCandidate = foldedToken(candidate).trimmed();
    if (foldedCandidate.isEmpty())
    {
        return false;
    }

    for (const QString &term : protectedTerms)
    {
        if (foldedCandidate == term.trimmed().toCaseFolded())
        {
            return true;
        }
    }

    return false;
}

bool ArabicNameRenderer::isAllowedLatinTerm(QStringView candidate, const QStringList &allowedLatinTerms) const
{
    const QString foldedCandidate = foldedToken(candidate).trimmed();
    if (foldedCandidate.isEmpty())
    {
        return false;
    }

    for (const QString &term : allowedLatinTerms)
    {
        if (foldedCandidate == term.trimmed().toCaseFolded())
        {
            return true;
        }
    }

    return false;
}

bool ArabicNameRenderer::isLikelyCapitalizedNameToken(QStringView token) const
{
    if (token.size() < 3 || !token.front().isUpper())
    {
        return false;
    }

    bool sawLower = false;
    for (const QChar character : token)
    {
        if (!character.isLetter() && character != QLatin1Char('\'') && character != QLatin1Char('-'))
        {
            return false;
        }

        if (character.isLower())
        {
            sawLower = true;
        }
    }

    return sawLower;
}

bool ArabicNameRenderer::isIgnoredAbbreviation(QStringView token) const
{
    return ignoredAbbreviations().contains(upperToken(token));
}

bool ArabicNameRenderer::isIgnoredLeadingWord(QStringView token) const
{
    return ignoredLeadingWords().contains(foldedToken(token));
}

QString ArabicNameRenderer::transliterateLatinSequence(QStringView text) const
{
    const QString known = knownNameTransliteration(text);
    if (!known.isEmpty())
    {
        return known;
    }

    QString output;
    output.reserve(text.size() * 2);

    int index = 0;
    while (index < text.size())
    {
        const QChar current = text.at(index);
        if (current.isDigit())
        {
            output.append(current);
            ++index;
            continue;
        }

        if (isLatinSeparator(current))
        {
            ++index;
            continue;
        }

        const QChar lower = current.toLower();
        const QChar next = (index + 1) < text.size() ? text.at(index + 1).toLower() : QChar();
        const QChar previous = index > 0 ? text.at(index - 1).toLower() : QChar();
        const bool atWordStart = index == 0 || isLatinSeparator(text.at(index - 1));
        const bool atWordEnd = (index + 1) >= text.size() || isLatinSeparator(text.at(index + 1));

        if (lower == QLatin1Char('s') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "ش");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('c') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "تش");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('k') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "خ");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('g') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "غ");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('p') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "ف");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('t') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "ت");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('d') && next == QLatin1Char('h'))
        {
            appendArabic(&output, "د");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('a') && next == QLatin1Char('i'))
        {
            appendArabic(&output, "اي");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('a') && next == QLatin1Char('y'))
        {
            appendArabic(&output, "اي");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('e') && next == QLatin1Char('i'))
        {
            appendArabic(&output, "اي");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('a') && next == QLatin1Char('o'))
        {
            appendArabic(&output, "او");
            index += 2;
            continue;
        }
        if ((lower == QLatin1Char('a') || lower == QLatin1Char('o')) && next == QLatin1Char('u'))
        {
            appendArabic(&output, "او");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('o') && next == QLatin1Char('o'))
        {
            appendArabic(&output, "و");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('e') && next == QLatin1Char('e'))
        {
            appendArabic(&output, "ي");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('q') && next == QLatin1Char('u'))
        {
            appendArabic(&output, "كو");
            index += 2;
            continue;
        }
        if (lower == QLatin1Char('e') && next == QLatin1Char('n') && (index + 2) >= text.size())
        {
            ++index;
            continue;
        }

        switch (lower.unicode())
        {
        case 'a':
            appendArabic(&output, "ا");
            break;
        case 'b':
            appendArabic(&output, "ب");
            break;
        case 'c':
            appendArabic(&output,
                         (next == QLatin1Char('e') || next == QLatin1Char('i') || next == QLatin1Char('y')) ? "س" : "ك");
            break;
        case 'd':
            appendArabic(&output, "د");
            break;
        case 'e':
            if (!atWordEnd)
            {
                appendArabic(&output, atWordStart ? "ا" : "ي");
            }
            break;
        case 'f':
            appendArabic(&output, "ف");
            break;
        case 'g':
            appendArabic(&output,
                         (next == QLatin1Char('e') || next == QLatin1Char('i') || next == QLatin1Char('y')) ? "ج" : "غ");
            break;
        case 'h':
            appendArabic(&output, "ه");
            break;
        case 'i':
            appendArabic(&output, "ي");
            break;
        case 'j':
            appendArabic(&output, "ج");
            break;
        case 'k':
            appendArabic(&output, "ك");
            break;
        case 'l':
            appendArabic(&output, "ل");
            break;
        case 'm':
            appendArabic(&output, "م");
            break;
        case 'n':
            appendArabic(&output, "ن");
            break;
        case 'o':
            appendArabic(&output, "و");
            break;
        case 'p':
            appendArabic(&output, "ب");
            break;
        case 'q':
            appendArabic(&output, "ك");
            break;
        case 'r':
            appendArabic(&output, "ر");
            break;
        case 's':
            appendArabic(&output, "س");
            break;
        case 't':
            appendArabic(&output, (next == QLatin1Char('h') && previous != QLatin1Char('s')) ? "ث" : "ت");
            break;
        case 'u':
            appendArabic(&output, "و");
            break;
        case 'v':
            appendArabic(&output, "ف");
            break;
        case 'w':
            appendArabic(&output, "و");
            break;
        case 'x':
            appendArabic(&output, "كس");
            break;
        case 'y':
            appendArabic(&output, "ي");
            break;
        case 'z':
            appendArabic(&output, "ز");
            break;
        default:
            break;
        }

        ++index;
    }

    return Utility::normalizeDisplayText(output);
}
