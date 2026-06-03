#pragma once

#include <QString>
#include <QStringList>

#include "core/types.h"

struct SourceTranscriptQualityDecision
{
    QString text;
    SourceConfidence confidence = SourceConfidence::High;
    QStringList reasons;
    bool needsRescue = false;
    bool suppressTranslation = false;
    bool boundaryDedupeApplied = false;
};

class SourceTranscriptQualityGate final
{
public:
    static SourceTranscriptQualityDecision evaluate(const QString &text,
                                                    const SttResult &result,
                                                    const QString &languageHint = QString());
    static QString sourceConfidenceLabel(SourceConfidence confidence);

private:
    SourceTranscriptQualityGate() = default;
};

