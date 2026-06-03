#include "ui/quest_assist_arabic_text_guard.h"

#include <QRegularExpression>
#include <QStringBuilder>

namespace
{

QString transliterateLatinWord(const QString &word)
{
    const QString lower = word.toCaseFolded();
    QString out;
    out.reserve(lower.size() * 2);

    for (int i = 0; i < lower.size();)
    {
        const QString rest = lower.mid(i);
        if (rest.startsWith(QStringLiteral("stadt")))
        {
            out += QString::fromUtf8(u8"شتات");
            i += 5;
            continue;
        }
        if (rest.startsWith(QStringLiteral("hsi")))
        {
            out += QString::fromUtf8(u8"شي");
            i += 3;
            continue;
        }
        if (rest.startsWith(QStringLiteral("tch")))
        {
            out += QString::fromUtf8(u8"تش");
            i += 3;
            continue;
        }

        const QString two = lower.mid(i, 2);
        if (two == QStringLiteral("ae"))
        {
            out += QString::fromUtf8(u8"أي");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("ai"))
        {
            out += QString::fromUtf8(u8"اي");
            i += 2;
            continue;
        }
        if (rest.startsWith(QStringLiteral("aya")))
        {
            out += QString::fromUtf8(u8"يا");
            i += 3;
            continue;
        }
        if (two == QStringLiteral("ay"))
        {
            out += QString::fromUtf8(u8"يا");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("ou"))
        {
            out += QString::fromUtf8(u8"و");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("zh") || two == QStringLiteral("ch"))
        {
            out += QString::fromUtf8(u8"تش");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("sh"))
        {
            out += QString::fromUtf8(u8"ش");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("th"))
        {
            out += QString::fromUtf8(u8"ث");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("ph"))
        {
            out += QString::fromUtf8(u8"ف");
            i += 2;
            continue;
        }
        if (two == QStringLiteral("kh"))
        {
            out += QString::fromUtf8(u8"خ");
            i += 2;
            continue;
        }

        const QChar c = lower.at(i);
        const QChar next = i + 1 < lower.size() ? lower.at(i + 1) : QChar();
        QString mapped;
        switch (c.unicode())
        {
        case 'a':
            mapped = next == QLatin1Char('y') ? QString() : QString::fromUtf8(u8"ا");
            break;
        case 'e':
        case 'i':
            mapped = ((i == lower.size() - 1 && c == QLatin1Char('e'))
                      || (c == QLatin1Char('e') && next == QLatin1Char('r') && i + 1 == lower.size() - 1))
                ? QString()
                : QString::fromUtf8(u8"ي");
            break;
        case 'o':
        case 'u':
            mapped = QString::fromUtf8(u8"و");
            break;
        case 'b':
        case 'p':
            mapped = QString::fromUtf8(u8"ب");
            break;
        case 'c':
            mapped = (next == QLatin1Char('e') || next == QLatin1Char('i') || next == QLatin1Char('y'))
                ? QString::fromUtf8(u8"س")
                : QString::fromUtf8(u8"ك");
            break;
        case 'd':
            mapped = QString::fromUtf8(u8"د");
            break;
        case 'f':
        case 'v':
            mapped = QString::fromUtf8(u8"ف");
            break;
        case 'g':
            mapped = QString::fromUtf8(u8"غ");
            break;
        case 'h':
            mapped = QString::fromUtf8(u8"ه");
            break;
        case 'j':
            mapped = QString::fromUtf8(u8"ج");
            break;
        case 'k':
        case 'q':
            mapped = QString::fromUtf8(u8"ك");
            break;
        case 'l':
            mapped = QString::fromUtf8(u8"ل");
            break;
        case 'm':
            mapped = QString::fromUtf8(u8"م");
            break;
        case 'n':
            mapped = QString::fromUtf8(u8"ن");
            break;
        case 'r':
            mapped = QString::fromUtf8(u8"ر");
            break;
        case 's':
            mapped = QString::fromUtf8(u8"س");
            break;
        case 't':
            mapped = QString::fromUtf8(u8"ت");
            break;
        case 'w':
            mapped = QString::fromUtf8(u8"و");
            break;
        case 'x':
            mapped = QString::fromUtf8(u8"كس");
            break;
        case 'y':
            mapped = QString::fromUtf8(u8"ي");
            break;
        case 'z':
            mapped = QString::fromUtf8(u8"ز");
            break;
        default:
            mapped = c;
            break;
        }

        if (i == 0 || lower.at(i - 1) != c || !QStringLiteral("bcdfghjklmnpqrstvwxyz").contains(c))
        {
            out += mapped;
        }
        ++i;
    }

    return QuestAssistArabicTextGuard::normalizeVisibleArabic(out);
}

} // namespace

bool QuestAssistArabicTextGuard::containsLatin(const QString &text)
{
    static const QRegularExpression latinPattern(QStringLiteral("[A-Za-z]"));
    return text.contains(latinPattern);
}

QString QuestAssistArabicTextGuard::normalizeVisibleArabic(QString text)
{
    text = text.trimmed();
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    text.replace(QStringLiteral(" ,"), QString::fromUtf8(u8"،"));
    text.replace(QStringLiteral(","), QString::fromUtf8(u8"،"));
    text.replace(QStringLiteral(" :"), QStringLiteral(":"));
    text.replace(QStringLiteral(" ."), QStringLiteral("."));
    return text.trimmed();
}

QString QuestAssistArabicTextGuard::transliterateLatinPhrase(const QString &text)
{
    static const QRegularExpression latinRun(QStringLiteral("[A-Za-z]+"));
    QString repaired;
    int cursor = 0;
    const auto matches = latinRun.globalMatch(text);
    auto it = matches;
    while (it.hasNext())
    {
        const QRegularExpressionMatch match = it.next();
        repaired += text.mid(cursor, match.capturedStart() - cursor);
        repaired += transliterateLatinWord(match.captured());
        cursor = match.capturedEnd();
    }
    repaired += text.mid(cursor);
    return normalizeVisibleArabic(repaired);
}

QuestAssistArabicGuardResult QuestAssistArabicTextGuard::guardVisibleField(const QString &text,
                                                                           const QString &fallback)
{
    QuestAssistArabicGuardResult result;
    result.text = normalizeVisibleArabic(text);
    result.latinDetected = containsLatin(result.text);
    if (!result.latinDetected)
    {
        return result;
    }

    result.text = transliterateLatinPhrase(result.text);
    result.repaired = !containsLatin(result.text);
    if (result.repaired)
    {
        return result;
    }

    result.failed = true;
    result.text = normalizeVisibleArabic(fallback);
    if (containsLatin(result.text))
    {
        result.text = QString::fromUtf8(u8"مهمة متاحة");
    }
    return result;
}
