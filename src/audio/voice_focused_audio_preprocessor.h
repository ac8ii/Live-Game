#pragma once

#include <QVector>

#include "core/types.h"

class VoiceFocusedAudioPreprocessor final
{
public:
    static QVector<float> process(const QVector<float> &samples,
                                  int sampleRate,
                                  AudioProcessingMode mode,
                                  const AudioFrontendAnalysis &analysis = {});

private:
    VoiceFocusedAudioPreprocessor() = default;
};

