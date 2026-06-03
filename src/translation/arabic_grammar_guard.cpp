#include "translation/arabic_grammar_guard.h"

#include <QRegularExpression>
#include <QStringList>

#include "core/logging.h"
#include "core/utility.h"

namespace
{

const QString kArabicGrammarCategory = QStringLiteral("ArabicGrammar");
const QString kArabicLetterClass = QStringLiteral("[\\x{0621}-\\x{064A}]");
const QString kTokenSuffixPattern = QStringLiteral("(?=$|\\s|[\\.,!؟،:;؛])");
const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\x{0621}-\\x{064A}]"));

QString previewTextForLog(const QString &text)
{
    QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.size() > 96)
    {
        normalized = normalized.left(93) + QStringLiteral("...");
    }

    return normalized;
}

QString feminineSingularNounPattern()
{
    return QStringLiteral(
               "(?:فتاة|امرأة|سيدة|ملكة|أميرة|بطلة|زوجة|ابنة|أخت|قائدة|معلمة|لاعبة|شخصية|%1+ة)")
        .arg(kArabicLetterClass);
}

QString nonHumanPluralTriggerPattern()
{
    return QStringLiteral("(?:مخالب|أنياب|أجنحة|قدرات|مهارات|علامات|خطوات|قوات|قوى|أسنان|عيون|هجمات|أخبار|ذكريات)");
}

QString feminineVerbTriggerPattern()
{
    return QStringLiteral("(?:%1|%2)").arg(feminineSingularNounPattern(), nonHumanPluralTriggerPattern());
}

bool applyReplacementRule(QString *text,
                         QStringList *appliedRules,
                         const QString &ruleName,
                         const QRegularExpression &pattern,
                         const QString &replacement)
{
    QString updated = *text;
    updated.replace(pattern, replacement);
    if (updated == *text)
    {
        return false;
    }

    *text = updated;
    appliedRules->append(ruleName);
    return true;
}

bool applyAdjectiveAgreementRule(QString *text,
                                 QStringList *appliedRules,
                                 const QString &masculine,
                                 const QString &feminine)
{
    const QRegularExpression pattern(
        QStringLiteral("((?:^|\\s)(?:ال)?%1\\s+)(ال)?%2%3")
            .arg(feminineSingularNounPattern(), QRegularExpression::escape(masculine), kTokenSuffixPattern));
    return applyReplacementRule(text,
                                appliedRules,
                                QStringLiteral("feminine_adjective_agreement"),
                                pattern,
                                QStringLiteral("\\1\\2%1").arg(feminine));
}

bool applyVerbAgreementRule(QString *text,
                            QStringList *appliedRules,
                            const QString &masculine,
                            const QString &feminine)
{
    const QRegularExpression pattern(
        QStringLiteral("(^|\\s)%1(?=\\s+(?:ال)?%2%3)")
            .arg(QRegularExpression::escape(masculine), feminineVerbTriggerPattern(), kTokenSuffixPattern));
    return applyReplacementRule(text,
                                appliedRules,
                                QStringLiteral("feminine_verb_agreement"),
                                pattern,
                                QStringLiteral("\\1%1").arg(feminine));
}

}

QString ArabicGrammarGuard::fixArabicAgreement(QString text)
{
    if (text.trimmed().isEmpty() || !kArabicLetterPattern.match(text).hasMatch())
    {
        return text;
    }

    QString corrected = text;
    QStringList appliedRules;

    applyReplacementRule(
        &corrected,
        &appliedRules,
        QStringLiteral("feminine_demonstrative"),
        QRegularExpression(QStringLiteral("(^|\\s)هذا(?=\\s+(?:ال)?%1%2)")
                               .arg(feminineSingularNounPattern(), kTokenSuffixPattern)),
        QStringLiteral("\\1هذه"));

    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("قوي"), QStringLiteral("قوية"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("كبير"), QStringLiteral("كبيرة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("صغير"), QStringLiteral("صغيرة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("سريع"), QStringLiteral("سريعة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("قريب"), QStringLiteral("قريبة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("بعيد"), QStringLiteral("بعيدة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("ضعيف"), QStringLiteral("ضعيفة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("جاهز"), QStringLiteral("جاهزة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("وحيد"), QStringLiteral("وحيدة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("جميل"), QStringLiteral("جميلة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("خطير"), QStringLiteral("خطيرة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("واضح"), QStringLiteral("واضحة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("غريب"), QStringLiteral("غريبة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("مكسور"), QStringLiteral("مكسورة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("مفتوح"), QStringLiteral("مفتوحة"));
    applyAdjectiveAgreementRule(&corrected, &appliedRules, QStringLiteral("مغلق"), QStringLiteral("مغلقة"));

    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("نمى"), QStringLiteral("نمت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("نما"), QStringLiteral("نمت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("ظهر"), QStringLiteral("ظهرت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("بدأ"), QStringLiteral("بدأت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("زاد"), QStringLiteral("زادت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("نقص"), QStringLiteral("نقصت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("سقط"), QStringLiteral("سقطت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("انكسر"), QStringLiteral("انكسرت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("اقترب"), QStringLiteral("اقتربت"));
    applyVerbAgreementRule(&corrected, &appliedRules, QStringLiteral("ابتعد"), QStringLiteral("ابتعدت"));

    if (corrected == text)
    {
        return text;
    }

    appliedRules.removeDuplicates();
    logDebug(kArabicGrammarCategory,
             QStringLiteral("ARABIC_GRAMMAR_FIX applied rule=%1 text=\"%2\"")
                 .arg(appliedRules.join(QStringLiteral(",")))
                 .arg(previewTextForLog(corrected)));
    return corrected;
}
