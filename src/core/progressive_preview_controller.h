#pragma once

#include <QHash>
#include <QString>
#include <QtGlobal>

class ProgressivePreviewController final
{
public:
    struct PreviewInput
    {
        QString logicalRequestId;
        QString sourceText;
        int sourceRevision = 0;
        qint64 observedAtMs = 0;
    };

    struct PreviewDecision
    {
        bool shouldEmit = false;
        QString previewText;
        QString reason = QStringLiteral("progressive_preview_unavailable");
    };

    void reset();
    void resetChain(const QString &logicalRequestId);
    PreviewDecision evaluateInterim(const PreviewInput &input);

private:
    struct ChainState
    {
        QString lastObservedText;
        QString lastObservedComparableText;
        qint64 observedStableSinceMs = 0;
        qint64 lastObservedAtMs = 0;
        int lastObservedRevision = 0;
        QString lastQueuedText;
        QString lastQueuedComparableText;
        qint64 lastQueuedAtMs = 0;
        int queuedRevisionCount = 0;
    };

    QHash<QString, ChainState> m_chainStates;
};
