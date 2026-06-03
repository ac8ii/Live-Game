#include "translation/arabic_subtitle_formatter.h"

#include <QRegularExpression>

#include "core/utility.h"

namespace
{

bool containsArabic(const QString &text)
{
    static const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
    return kArabicLetterPattern.match(text).hasMatch();
}

QString stripWholeLineQuotes(const QString &text)
{
    if (text.size() < 2)
    {
        return text;
    }

    const QChar first = text.front();
    const QChar last = text.back();
    const bool quoted = (first == QLatin1Char('"') && last == QLatin1Char('"'))
        || (first == QLatin1Char('\'') && last == QLatin1Char('\''))
        || (first == QChar(0x201C) && last == QChar(0x201D))
        || (first == QChar(0x00AB) && last == QChar(0x00BB));
    if (!quoted)
    {
        return text;
    }

    const QString inner = text.mid(1, text.size() - 2).trimmed();
    return inner.isEmpty() ? text : inner;
}

QString stripGenericSubtitlePrefix(QString text)
{
    const QString original = Utility::normalizeDisplayText(text);
    text = original;

    const QList<QRegularExpression> prefixPatterns{
        QRegularExpression(QStringLiteral("^\\s*(?:Arabic|Translation|Translated(?:\\s+(?:line|text))?|Subtitle|Final(?:\\s+(?:subtitle|translation|line))?)\\s*[:：\\-–—]\\s*"),
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("^\\s*(?:Speaker|Character)\\s*[0-9]+\\s*[:：\\-–—]\\s*"),
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("^\\s*\\[(?:Speaker|Character)\\s*[0-9]+\\]\\s*[:：\\-–—]?\\s*"),
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("^\\s*(?:الشخصية|المتحدث|المتكلم)\\s*[0-9٠-٩]+\\s*[:：\\-–—]\\s*")),
        QRegularExpression(QStringLiteral("^\\s*\\[(?:الشخصية|المتحدث|المتكلم)\\s*[0-9٠-٩]+\\]\\s*[:：\\-–—]?\\s*"))
    };

    for (int pass = 0; pass < 3; ++pass)
    {
        const QString before = text;
        for (const QRegularExpression &pattern : prefixPatterns)
        {
            text.remove(pattern);
        }
        text = Utility::normalizeDisplayText(text);
        if (text == before)
        {
            break;
        }
    }

    return text.isEmpty() ? original : text;
}

QString normalizeArabicPunctuation(QString text)
{
    if (!containsArabic(text))
    {
        return Utility::normalizeDisplayText(text);
    }

    for (int index = 0; index < text.size(); ++index)
    {
        const QChar current = text.at(index);
        const QChar previous = index > 0 ? text.at(index - 1) : QChar();
        const QChar next = index + 1 < text.size() ? text.at(index + 1) : QChar();
        if (current == QLatin1Char('?'))
        {
            text[index] = QChar(0x061F);
        }
        else if (current == QLatin1Char(';'))
        {
            text[index] = QChar(0x061B);
        }
        else if (current == QLatin1Char(',')
                 && !(previous.isDigit() && next.isDigit()))
        {
            text[index] = QChar(0x060C);
        }
    }

    text.replace(QRegularExpression(QStringLiteral("\\.{3,}")), QString(QChar(0x2026)));
    text.replace(QRegularExpression(QStringLiteral("[؟?]{2,}")), QString(QChar(0x061F)));
    text.replace(QRegularExpression(QStringLiteral("!{2,}")), QStringLiteral("!"));
    text.replace(QRegularExpression(QStringLiteral("(?:!\\s*؟|؟\\s*!)")), QString(QChar(0x061F)));
    const QString punctuation = QStringLiteral("،؛؟!.") + QString(QChar(0x2026));
    for (int index = text.size() - 1; index > 0; --index)
    {
        if (punctuation.contains(text.at(index)) && text.at(index - 1).isSpace())
        {
            text.remove(index - 1, 1);
        }
    }
    for (int index = 0; index + 1 < text.size(); ++index)
    {
        const QChar current = text.at(index);
        if ((current == QChar(0x060C) || current == QChar(0x061B))
            && !text.at(index + 1).isSpace()
            && (text.at(index + 1).isLetterOrNumber()))
        {
            text.insert(index + 1, QLatin1Char(' '));
            ++index;
        }
    }

    return Utility::normalizeDisplayText(text);
}

}

QString normalizeArabicSubtitleText(QString text)
{
    const QString original = Utility::normalizeDisplayText(text);
    if (original.isEmpty())
    {
        return original;
    }

    text = stripWholeLineQuotes(original.normalized(QString::NormalizationForm_KC).trimmed());
    text = stripGenericSubtitlePrefix(text);
    text = normalizeArabicPunctuation(text);
    return text.isEmpty() ? original : text;
}
