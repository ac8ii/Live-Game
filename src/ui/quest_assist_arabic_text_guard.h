#pragma once

#include <QString>

struct QuestAssistArabicGuardResult
{
    QString text;
    bool latinDetected = false;
    bool repaired = false;
    bool failed = false;
};

class QuestAssistArabicTextGuard final
{
public:
    static bool containsLatin(const QString &text);
    static QString normalizeVisibleArabic(QString text);
    static QString transliterateLatinPhrase(const QString &text);
    static QuestAssistArabicGuardResult guardVisibleField(const QString &text,
                                                          const QString &fallback);
};
