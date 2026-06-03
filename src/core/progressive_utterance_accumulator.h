#pragma once

#include "live_translation_policy.h"
#include "progressive_sentence_boundary_detector.h"

#include <QDateTime>
#include <QHash>
#include <QString>

struct ProgressiveUtteranceInput
{
    QString utteranceIdHint;
    QString sourceUnitId;
    QString sourceText;
    qint64 sourceSequenceId = 0;
    int sourceRevision = 0;
    LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
    bool finalSource = false;
    bool dialogueAllowed = true;
    qint64 observedAtMs = 0;
};

struct ProgressiveUtteranceDecision
{
    bool accepted = false;
    bool startsNewUtterance = false;
    bool finalized = false;
    bool shouldTranslate = false;
    bool duplicate = false;
    bool stale = false;
    QString utteranceId;
    QString sourceText;
    QString normalizedSourceText;
    qint64 sourceSequenceId = 0;
    int sourceRevision = 0;
    LiveTranslationSourceKind sourceKind = LiveTranslationSourceKind::Unknown;
    QString reason;
    QString boundaryReason;
    QString boundaryExplanation;
    double boundaryConfidence = 0.0;
};

class ProgressiveUtteranceAccumulator
{
public:
    ProgressiveUtteranceDecision observe(const ProgressiveUtteranceInput &input);
    void finalizeUtterance(const QString &utteranceId);
    void reset();

    static QString normalizeSource(const QString &text);
    static bool punctuationOnlyDuplicate(const QString &previous, const QString &candidate);
    static bool materiallyExtendsSource(const QString &previous, const QString &candidate);
    static bool likelySameUtterance(const QString &previous,
                                    const QString &candidate,
                                    LiveTranslationSourceKind sourceKind);

private:
    struct State
    {
        QString utteranceId;
        QString utteranceHint;
        QString sourceUnitId;
        QString latestSource;
        QString latestNormalizedSource;
        qint64 latestSequenceId = 0;
        int latestRevision = 0;
        LiveTranslationSourceKind latestKind = LiveTranslationSourceKind::Unknown;
        bool finalized = false;
        qint64 startedAtMs = 0;
        qint64 lastUpdateAtMs = 0;
    };

    State *stateForHint(const QString &hint, const QString &sourceUnitId);
    QString allocateUtteranceId(const QString &hint, const QString &sourceUnitId);
    bool isStale(const State &state, qint64 sequenceId, int revision) const;
    ProgressiveUtteranceDecision makeBoundaryDecision(State *state,
                                                      const ProgressiveUtteranceInput &input,
                                                      const QString &normalized,
                                                      const ProgressiveSentenceBoundaryDecision &boundary,
                                                      qint64 nowMs);
    ProgressiveUtteranceDecision keepActiveDecision(State *state,
                                                    const ProgressiveUtteranceInput &input,
                                                    const QString &normalized,
                                                    const ProgressiveSentenceBoundaryDecision &boundary,
                                                    qint64 nowMs);
    static QString normalizedEpochId(const QString &id);

    QHash<QString, State> m_states;
    ProgressiveSentenceBoundaryDetector m_boundaryDetector;
    int m_generatedId = 0;
};
