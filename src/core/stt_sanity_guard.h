#pragma once

#include <QString>
#include <QStringList>

struct SttSanityDecision
{
    QString text;
    QString ruleId;
    QString reason;
    QStringList matchedSignals;
    bool corrected = false;
    bool suspect = false;
};

class SttSanityGuard final
{
public:
    static SttSanityDecision apply(const QString &text,
                                   const QStringList &protectedTerms = {},
                                   const QStringList &preserveTerms = {},
                                   const QStringList &allowedLatinTerms = {});
};
