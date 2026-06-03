#pragma once

#include <QString>
#include <QVector>

#include "audio/game_audio_target_resolver.h"
#include "core/types.h"

class ProcessLoopbackCapture final
{
public:
    enum class PollClassification
    {
        Active,
        Quiet,
        HardFailure,
        TargetGone,
        Unsupported
    };

    struct StartResult
    {
        bool success = false;
        bool unsupported = false;
        bool recoverable = false;
        qint64 hresult = 0;
        QString detail;
        QString sourceName;
        int pollIntervalMs = 10;
    };

    struct PollResult
    {
        QVector<AudioChunk> chunks;
        bool success = true;
        bool recoverable = true;
        bool unsupported = false;
        PollClassification classification = PollClassification::Active;
        bool quietEntered = false;
        bool quietRecovered = false;
        qint64 hresult = 0;
        QString detail;
    };

    ProcessLoopbackCapture();
    ~ProcessLoopbackCapture();

    StartResult start(const GameAudioTargetSelection &selection);
    PollResult poll();
    void stop();

    bool isActive() const;
    QString sourceName() const;
    quint32 targetProcessId() const;
    quint32 treeRootProcessId() const;

private:
    struct Private;
    Private *d = nullptr;
};
