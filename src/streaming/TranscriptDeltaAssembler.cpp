#include "streaming/TranscriptDeltaAssembler.hpp"

#include <QDateTime>

namespace
{

QString providerStageForError(const QJsonObject &event, const QJsonObject &error)
{
    const QString explicitStage = error.value(QStringLiteral("stage")).toString().trimmed();
    if (!explicitStage.isEmpty())
    {
        return explicitStage;
    }

    const QString eventType = error.value(QStringLiteral("event_type")).toString().trimmed();
    const QString param = error.value(QStringLiteral("param")).toString().trimmed();
    const QString code = error.value(QStringLiteral("code")).toString().trimmed();
    const QString message = error.value(QStringLiteral("message")).toString().trimmed();
    const QString combined = QStringLiteral("%1 %2 %3 %4 %5")
        .arg(event.value(QStringLiteral("type")).toString(),
             eventType,
             param,
             code,
             message)
        .toCaseFolded();

    if (combined.contains(QStringLiteral("session.update")) || combined.contains(QStringLiteral("session")))
    {
        return QStringLiteral("session.update");
    }
    if (combined.contains(QStringLiteral("audio")) || combined.contains(QStringLiteral("input_audio_buffer")))
    {
        return QStringLiteral("audio.append");
    }
    if (combined.contains(QStringLiteral("transcript")) || combined.contains(QStringLiteral("transcription")))
    {
        return QStringLiteral("transcript.delta");
    }
    if (combined.contains(QStringLiteral("model")))
    {
        return QStringLiteral("session.update");
    }
    return QStringLiteral("session.update");
}

} // namespace

TranscriptDeltaAssembler::TranscriptDeltaAssembler(QObject *parent)
    : QObject(parent)
{
}

void TranscriptDeltaAssembler::reset()
{
    m_states.clear();
    m_sequence = 0;
    m_diagnostics = Diagnostics{};
}

bool TranscriptDeltaAssembler::handleProviderEvent(const QJsonObject &event)
{
    const QString type = event.value(QStringLiteral("type")).toString().trimmed();
    if (type.isEmpty())
    {
        ++m_diagnostics.malformedEvents;
        emit malformedEvent(QStringLiteral("missing_event_type"));
        return false;
    }

    if (type == QStringLiteral("session.updated"))
    {
        const QJsonObject session = event.value(QStringLiteral("session")).toObject();
        if (!session.isEmpty()
            && session.value(QStringLiteral("type")).toString().trimmed() != QStringLiteral("transcription"))
        {
            ++m_diagnostics.malformedEvents;
            emit malformedEvent(QStringLiteral("session_updated_not_transcription"));
            return false;
        }
        emit sessionUpdated();
        return true;
    }
    if (type == QStringLiteral("error"))
    {
        const QJsonObject error = event.value(QStringLiteral("error")).toObject();
        QString message = error.value(QStringLiteral("message")).toString().trimmed();
        if (message.isEmpty())
        {
            message = event.value(QStringLiteral("message")).toString().trimmed();
        }
        StreamingProviderError structuredError;
        structuredError.provider = QStringLiteral("openai_realtime_transcription");
        structuredError.stage = providerStageForError(event, error);
        structuredError.type = error.value(QStringLiteral("type")).toString().trimmed();
        structuredError.code = error.value(QStringLiteral("code")).toString().trimmed();
        structuredError.message = message.isEmpty() ? QStringLiteral("provider_error") : message.left(240);
        structuredError.eventId = error.value(QStringLiteral("event_id")).toString().trimmed();
        if (structuredError.eventId.isEmpty())
        {
            structuredError.eventId = event.value(QStringLiteral("event_id")).toString().trimmed();
        }
        structuredError.itemId = error.value(QStringLiteral("item_id")).toString().trimmed();
        if (structuredError.itemId.isEmpty())
        {
            structuredError.itemId = event.value(QStringLiteral("item_id")).toString().trimmed();
        }
        emit providerError(structuredError);
        return false;
    }
    if (type == QStringLiteral("session.created")
        || type == QStringLiteral("input_audio_buffer.speech_started")
        || type == QStringLiteral("input_audio_buffer.speech_stopped")
        || type == QStringLiteral("input_audio_buffer.committed")
        || type == QStringLiteral("rate_limits.updated"))
    {
        return true;
    }

    if (type == QStringLiteral("conversation.item.input_audio_transcription.delta"))
    {
        const QString itemId = event.value(QStringLiteral("item_id")).toString().trimmed();
        const QString delta = event.value(QStringLiteral("delta")).toString();
        const int contentIndex = event.value(QStringLiteral("content_index")).toInt(0);
        if (itemId.isEmpty() || delta.isEmpty())
        {
            if (delta.isEmpty())
            {
                ++m_diagnostics.emptyEvents;
            }
            else
            {
                ++m_diagnostics.malformedEvents;
            }
            emit malformedEvent(QStringLiteral("malformed_transcript_delta"));
            return false;
        }

        StreamingTranscriptState &state = m_states[itemId];
        if (state.finalReceived)
        {
            ++m_diagnostics.lateEvents;
        }
        if (state.itemId.isEmpty())
        {
            state.itemId = itemId;
        }
        if (state.firstDeltaMs <= 0)
        {
            state.firstDeltaMs = QDateTime::currentMSecsSinceEpoch();
        }
        state.accumulatedText.append(delta);
        state.sourceRevision += 1;
        ++m_diagnostics.observedDeltas;

        StreamingTranscriptEvent update = baseEvent(itemId, contentIndex);
        update.delta = delta;
        update.text = state.accumulatedText;
        update.isDelta = true;
        update.isFinal = false;
        update.firstTranscriptDeltaMs = state.firstDeltaMs;
        update.sourceRevision = state.sourceRevision;
        emit transcriptUpdated(update);
        return true;
    }

    if (type == QStringLiteral("conversation.item.input_audio_transcription.completed"))
    {
        const QString itemId = event.value(QStringLiteral("item_id")).toString().trimmed();
        const QString transcript = event.value(QStringLiteral("transcript")).toString();
        const int contentIndex = event.value(QStringLiteral("content_index")).toInt(0);
        if (itemId.isEmpty())
        {
            ++m_diagnostics.malformedEvents;
            emit malformedEvent(QStringLiteral("malformed_transcript_completed"));
            return false;
        }

        StreamingTranscriptState &state = m_states[itemId];
        if (state.itemId.isEmpty())
        {
            state.itemId = itemId;
        }
        state.accumulatedText = transcript;
        state.finalReceived = true;
        state.completedMs = QDateTime::currentMSecsSinceEpoch();
        state.sourceRevision += 1;
        ++m_diagnostics.finalReconciliations;

        StreamingTranscriptEvent update = baseEvent(itemId, contentIndex);
        update.text = state.accumulatedText;
        update.isDelta = false;
        update.isFinal = true;
        update.firstTranscriptDeltaMs = state.firstDeltaMs;
        update.finalTranscriptMs = state.completedMs;
        update.sourceRevision = state.sourceRevision;
        emit transcriptUpdated(update);
        return true;
    }

    return true;
}

StreamingTranscriptState TranscriptDeltaAssembler::stateForItem(const QString &itemId) const
{
    return m_states.value(itemId);
}

TranscriptDeltaAssembler::Diagnostics TranscriptDeltaAssembler::diagnostics() const
{
    return m_diagnostics;
}

StreamingTranscriptEvent TranscriptDeltaAssembler::baseEvent(const QString &itemId, const int contentIndex)
{
    StreamingTranscriptEvent event;
    event.provider = QStringLiteral("openai_realtime_transcription");
    event.itemId = itemId;
    event.contentIndex = contentIndex;
    event.eventReceivedMs = QDateTime::currentMSecsSinceEpoch();
    event.sequence = ++m_sequence;
    return event;
}
