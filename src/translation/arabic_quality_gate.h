#pragma once

#include <QString>
#include <QStringList>

enum class ArabicQualityDecision
{
    Clean,
    WeakButDisplayable,
    LiteralButDisplayable,
    ArtifactRiskButDisplayable,
    TechnicalInvalid
};

struct ArabicQualityAssessment
{
    ArabicQualityDecision decision = ArabicQualityDecision::Clean;
    int score = 0;
    QString reason;
    QStringList reasonCodes;
    QString normalizedText;
    QString maskedText;
    int criticalSignalCount = 0;
    int meaningfulSignalCount = 0;
    int supportingSignalCount = 0;
    int literalSignalCount = 0;
    int strongLiteralSignalCount = 0;
    int unprotectedLatinTokenCount = 0;
    int arabicWordCount = 0;
    double arabicRatio = 0.0;
    bool hardFailure = false;
};

class ArabicQualityGate final
{
public:
    ArabicQualityAssessment assess(const QString &sourceText,
                                   const QString &arabicText,
                                   const QStringList &protectedTerms = {},
                                   const QStringList &preservedTerms = {}) const;
    bool isSafeAcceptedForConsistencyReuse(const ArabicQualityAssessment &assessment) const;
};
