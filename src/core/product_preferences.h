#pragma once

#include <QMetaType>
#include <QString>

enum class ExperienceMode
{
    Speed,
    Balanced,
    Story,
    LoreSafe
};
Q_DECLARE_METATYPE(ExperienceMode)

enum class DialoguePolishLevel
{
    Off,
    Selective,
    Strong
};
Q_DECLARE_METATYPE(DialoguePolishLevel)

enum class ContextStrength
{
    Minimal,
    Smart,
    Strong
};
Q_DECLARE_METATYPE(ContextStrength)

enum class TerminologyPriority
{
    Readability,
    Balanced,
    PreserveLore
};
Q_DECLARE_METATYPE(TerminologyPriority)

struct ProductPreferences
{
    ExperienceMode experienceMode = ExperienceMode::Balanced;
    DialoguePolishLevel dialoguePolish = DialoguePolishLevel::Selective;
    ContextStrength contextStrength = ContextStrength::Smart;
    TerminologyPriority terminologyPriority = TerminologyPriority::Balanced;
    bool launchGuidanceSeen = false;
};
Q_DECLARE_METATYPE(ProductPreferences)

struct ContextAssistPolicy
{
    bool allowIdentifyGameFallback = true;
    bool allowUnknownTermClassification = true;
    bool allowAmbiguityResolution = true;
    bool allowContextualRefineHint = true;
    int unknownTermSightingsThreshold = 3;
    int minContextualTermsForHint = 2;
};

struct ProductBehaviorPolicy
{
    ProductPreferences preferences;
    ContextAssistPolicy contextAssist;
    bool refineLiteralButUsable = true;
    bool requireStrongLiteralSignalForLiteralPolish = false;
    int literalPolishScoreFloor = 0;
    bool polishBorderlineGoodEnough = false;
    int borderlineLiteralSignalThreshold = 2;
    int borderlineStrongLiteralSignalThreshold = 1;
    int borderlineScoreThreshold = 26;
    bool preserveLoreBias = false;
    bool readabilityBias = false;
    QString modeSummary;
};

ProductPreferences normalizedProductPreferences(const ProductPreferences &preferences);
ProductBehaviorPolicy buildProductBehaviorPolicy(const ProductPreferences &preferences);

QString experienceModeLabel(ExperienceMode mode);
QString experienceModeStorageValue(ExperienceMode mode);
ExperienceMode experienceModeFromString(const QString &value);

QString dialoguePolishLabel(DialoguePolishLevel level);
QString dialoguePolishStorageValue(DialoguePolishLevel level);
DialoguePolishLevel dialoguePolishFromString(const QString &value);

QString contextStrengthLabel(ContextStrength strength);
QString contextStrengthStorageValue(ContextStrength strength);
ContextStrength contextStrengthFromString(const QString &value);

QString terminologyPriorityLabel(TerminologyPriority priority);
QString terminologyPriorityStorageValue(TerminologyPriority priority);
TerminologyPriority terminologyPriorityFromString(const QString &value);
