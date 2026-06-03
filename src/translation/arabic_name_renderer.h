#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

class ArabicNameRenderer final
{
public:
    QString renderArabicNames(const QString &text,
                              const QStringList &protectedTerms = {},
                              const QStringList &allowedLatinTerms = {}) const;
    QString transliterateName(const QString &text) const;
    bool containsArabicNameVariant(const QString &text, const QString &latinTerm) const;

private:
    bool isProtectedLatinTerm(QStringView candidate, const QStringList &protectedTerms) const;
    bool isAllowedLatinTerm(QStringView candidate, const QStringList &allowedLatinTerms) const;
    bool isLikelyCapitalizedNameToken(QStringView token) const;
    bool isIgnoredAbbreviation(QStringView token) const;
    bool isIgnoredLeadingWord(QStringView token) const;
    QString transliterateLatinSequence(QStringView text) const;
};
