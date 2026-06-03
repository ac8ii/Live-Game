#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>

#include "streaming/StreamingTypes.hpp"

class TranscriptDeltaAssembler final : public QObject
{
    Q_OBJECT

public:
    explicit TranscriptDeltaAssembler(QObject *parent = nullptr);

    struct Diagnostics
    {
        int observedDeltas = 0;
        int finalReconciliations = 0;
        int malformedEvents = 0;
        int emptyEvents = 0;
        int lateEvents = 0;
    };

    void reset();
    bool handleProviderEvent(const QJsonObject &event);
    StreamingTranscriptState stateForItem(const QString &itemId) const;
    Diagnostics diagnostics() const;

signals:
    void transcriptUpdated(const StreamingTranscriptEvent &event);
    void malformedEvent(const QString &reason);
    void providerError(const StreamingProviderError &error);
    void sessionUpdated();

private:
    StreamingTranscriptEvent baseEvent(const QString &itemId, int contentIndex);

    QHash<QString, StreamingTranscriptState> m_states;
    qint64 m_sequence = 0;
    Diagnostics m_diagnostics;
};
