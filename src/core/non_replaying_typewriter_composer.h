#pragma once

#include <QString>

enum class ProgressivePatchKind
{
    Initial,
    AppendSuffix,
    ReplaceTail,
    FinalCleanup,
    NoChange,
    DeferredMajorRewrite,
    RejectedStale
};

struct NonReplayingTypewriterInput
{
    QString previousDisplayed;
    QString newCandidate;
    int stablePrefixLength = 0;
    qint64 previousRevision = 0;
    qint64 candidateRevision = 0;
    bool finalUpdate = false;
    bool existingUtterance = false;
};

struct NonReplayingTypewriterPatch
{
    ProgressivePatchKind kind = ProgressivePatchKind::NoChange;
    QString displayText;
    QString appendSuffix;
    QString replacementTail;
    int stablePrefixLength = 0;
    int mutableTailStart = 0;
    bool accepted = false;
    bool prefixReplayBlocked = false;
    QString reason;
};

class NonReplayingTypewriterComposer
{
public:
    NonReplayingTypewriterPatch compose(const NonReplayingTypewriterInput &input) const;

    static int commonPrefixLength(const QString &a, const QString &b);
    static int safeWordBoundaryPrefix(const QString &text, int prefixLength);
};
