#pragma once

#include <QString>
#include <QStringList>

#include "core/types.h"

enum class NonSpeechDialogueEvidenceClass
{
    SpeechDialogue,
    NonSpeechEvent,
    UncertainShort,
    SoundEffectText
};

struct NonSpeechDialogueDecision
{
    NonSpeechDialogueEvidenceClass evidenceClass = NonSpeechDialogueEvidenceClass::SpeechDialogue;
    bool allowTranslation = true;
    QStringList reasons;
    double acousticScore = 0.0;
    double providerConfidenceScore = 0.0;
};

class NonSpeechDialogueClassifier final
{
public:
    static NonSpeechDialogueDecision classify(const QString &text,
                                              const SttResult &result,
                                              const QString &languageHint = QString());
    static QString classLabel(NonSpeechDialogueEvidenceClass evidenceClass);

private:
    NonSpeechDialogueClassifier() = default;
};
