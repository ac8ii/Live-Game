#pragma once

#include "live_translation_policy.h"

#include <QString>
#include <QStringList>
#include <QVector>

enum class ProgressiveSentenceBoundaryReason
{
    None,
    Silence,
    Punctuation,
    SemanticComplete,
    SpeakerReset,
    Timeout,
    SourceEpochChanged,
    MultiSentenceSplit,
    Unknown
};

struct ProgressiveSentenceBoundaryInput
{
    QString activeUtteranceId;
    QString previousText;
    QString newText;
    QString previousEpochId;
    QString newEpochId;
    LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
    bool finalSource = false;
    qint64 observedAtMs = 0;
    qint64 lastUpdateAtMs = 0;
};

struct ProgressiveSentenceBoundaryDecision
{
    bool shouldStartNewUtterance = false;
    bool shouldFinalizeCurrent = false;
    bool shouldKeepActiveUtterance = true;
    ProgressiveSentenceBoundaryReason reason = ProgressiveSentenceBoundaryReason::None;
    double confidence = 0.0;
    QString previousText;
    QString newText;
    QString activeUtteranceId;
    QString explanation;
};

class ProgressiveSentenceBoundaryDetector
{
public:
    ProgressiveSentenceBoundaryDecision decide(const ProgressiveSentenceBoundaryInput &input) const;

    static QString reasonName(ProgressiveSentenceBoundaryReason reason);
    static QVector<QString> splitCompleteSentences(const QString &text);
    static bool hasMultipleCompleteSentences(const QString &text);
};

