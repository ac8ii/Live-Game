#include "core/product_preferences.h"

namespace
{

QString normalizedToken(const QString &value)
{
    return value.trimmed().toCaseFolded();
}

}

ProductPreferences normalizedProductPreferences(const ProductPreferences &preferences)
{
    ProductPreferences normalized = preferences;

    if (normalized.experienceMode < ExperienceMode::Speed || normalized.experienceMode > ExperienceMode::LoreSafe)
    {
        normalized.experienceMode = ExperienceMode::Balanced;
    }

    if (normalized.dialoguePolish < DialoguePolishLevel::Off || normalized.dialoguePolish > DialoguePolishLevel::Strong)
    {
        normalized.dialoguePolish = DialoguePolishLevel::Selective;
    }

    if (normalized.contextStrength < ContextStrength::Minimal || normalized.contextStrength > ContextStrength::Strong)
    {
        normalized.contextStrength = ContextStrength::Smart;
    }

    if (normalized.terminologyPriority < TerminologyPriority::Readability
        || normalized.terminologyPriority > TerminologyPriority::PreserveLore)
    {
        normalized.terminologyPriority = TerminologyPriority::Balanced;
    }

    return normalized;
}

ProductBehaviorPolicy buildProductBehaviorPolicy(const ProductPreferences &preferences)
{
    ProductBehaviorPolicy policy;
    policy.preferences = normalizedProductPreferences(preferences);

    switch (policy.preferences.contextStrength)
    {
    case ContextStrength::Minimal:
        policy.contextAssist.allowIdentifyGameFallback = false;
        policy.contextAssist.allowUnknownTermClassification = false;
        policy.contextAssist.allowAmbiguityResolution = false;
        policy.contextAssist.allowContextualRefineHint = false;
        policy.contextAssist.unknownTermSightingsThreshold = 99;
        policy.contextAssist.minContextualTermsForHint = 99;
        break;
    case ContextStrength::Smart:
        break;
    case ContextStrength::Strong:
        policy.contextAssist.unknownTermSightingsThreshold = 2;
        policy.contextAssist.minContextualTermsForHint = 1;
        break;
    }

    switch (policy.preferences.dialoguePolish)
    {
    case DialoguePolishLevel::Off:
        policy.refineLiteralButUsable = false;
        break;
    case DialoguePolishLevel::Selective:
        policy.refineLiteralButUsable = true;
        break;
    case DialoguePolishLevel::Strong:
        policy.refineLiteralButUsable = true;
        policy.polishBorderlineGoodEnough = true;
        policy.borderlineLiteralSignalThreshold = 2;
        policy.borderlineStrongLiteralSignalThreshold = 1;
        policy.borderlineScoreThreshold = 24;
        break;
    }

    switch (policy.preferences.experienceMode)
    {
    case ExperienceMode::Speed:
        policy.modeSummary = QStringLiteral("Speed favors fast direct output and minimal extra polishing.");
        if (policy.preferences.dialoguePolish != DialoguePolishLevel::Off)
        {
            policy.requireStrongLiteralSignalForLiteralPolish = true;
            policy.literalPolishScoreFloor = 30;
        }
        if (policy.preferences.contextStrength == ContextStrength::Smart)
        {
            policy.contextAssist.allowUnknownTermClassification = false;
            policy.contextAssist.allowAmbiguityResolution = false;
            policy.contextAssist.allowContextualRefineHint = false;
        }
        policy.polishBorderlineGoodEnough = false;
        break;
    case ExperienceMode::Balanced:
        policy.modeSummary = QStringLiteral("Balanced keeps polish selective and context assist measured.");
        break;
    case ExperienceMode::Story:
        policy.modeSummary = QStringLiteral("Story favors more natural dialogue and stronger contextual polishing.");
        if (policy.preferences.dialoguePolish == DialoguePolishLevel::Strong)
        {
            policy.polishBorderlineGoodEnough = true;
            policy.borderlineLiteralSignalThreshold = 1;
            policy.borderlineStrongLiteralSignalThreshold = 1;
            policy.borderlineScoreThreshold = 20;
        }
        if (policy.preferences.contextStrength == ContextStrength::Smart)
        {
            policy.contextAssist.minContextualTermsForHint = 1;
        }
        break;
    case ExperienceMode::LoreSafe:
        policy.modeSummary = QStringLiteral("Lore-Safe keeps names, factions, and world terms as fixed as possible.");
        policy.preserveLoreBias = true;
        policy.polishBorderlineGoodEnough = false;
        if (policy.preferences.dialoguePolish != DialoguePolishLevel::Off)
        {
            policy.requireStrongLiteralSignalForLiteralPolish = true;
            policy.literalPolishScoreFloor = 26;
        }
        if (policy.preferences.contextStrength == ContextStrength::Smart)
        {
            policy.contextAssist.unknownTermSightingsThreshold = 2;
        }
        break;
    }

    switch (policy.preferences.terminologyPriority)
    {
    case TerminologyPriority::Readability:
        policy.readabilityBias = true;
        break;
    case TerminologyPriority::Balanced:
        break;
    case TerminologyPriority::PreserveLore:
        policy.preserveLoreBias = true;
        break;
    }

    return policy;
}

QString experienceModeLabel(const ExperienceMode mode)
{
    switch (mode)
    {
    case ExperienceMode::Speed:
        return QStringLiteral("Speed");
    case ExperienceMode::Balanced:
        return QStringLiteral("Balanced");
    case ExperienceMode::Story:
        return QStringLiteral("Story");
    case ExperienceMode::LoreSafe:
        return QStringLiteral("Lore-Safe");
    }

    return QStringLiteral("Balanced");
}

QString experienceModeStorageValue(const ExperienceMode mode)
{
    switch (mode)
    {
    case ExperienceMode::Speed:
        return QStringLiteral("speed");
    case ExperienceMode::Balanced:
        return QStringLiteral("balanced");
    case ExperienceMode::Story:
        return QStringLiteral("story");
    case ExperienceMode::LoreSafe:
        return QStringLiteral("lore_safe");
    }

    return QStringLiteral("balanced");
}

ExperienceMode experienceModeFromString(const QString &value)
{
    const QString token = normalizedToken(value);
    if (token == QStringLiteral("speed"))
    {
        return ExperienceMode::Speed;
    }

    if (token == QStringLiteral("story"))
    {
        return ExperienceMode::Story;
    }

    if (token == QStringLiteral("lore_safe") || token == QStringLiteral("lore-safe"))
    {
        return ExperienceMode::LoreSafe;
    }

    return ExperienceMode::Balanced;
}

QString dialoguePolishLabel(const DialoguePolishLevel level)
{
    switch (level)
    {
    case DialoguePolishLevel::Off:
        return QStringLiteral("Off");
    case DialoguePolishLevel::Selective:
        return QStringLiteral("Selective");
    case DialoguePolishLevel::Strong:
        return QStringLiteral("Strong");
    }

    return QStringLiteral("Selective");
}

QString dialoguePolishStorageValue(const DialoguePolishLevel level)
{
    switch (level)
    {
    case DialoguePolishLevel::Off:
        return QStringLiteral("off");
    case DialoguePolishLevel::Selective:
        return QStringLiteral("selective");
    case DialoguePolishLevel::Strong:
        return QStringLiteral("strong");
    }

    return QStringLiteral("selective");
}

DialoguePolishLevel dialoguePolishFromString(const QString &value)
{
    const QString token = normalizedToken(value);
    if (token == QStringLiteral("off"))
    {
        return DialoguePolishLevel::Off;
    }

    if (token == QStringLiteral("strong"))
    {
        return DialoguePolishLevel::Strong;
    }

    return DialoguePolishLevel::Selective;
}

QString contextStrengthLabel(const ContextStrength strength)
{
    switch (strength)
    {
    case ContextStrength::Minimal:
        return QStringLiteral("Minimal");
    case ContextStrength::Smart:
        return QStringLiteral("Smart");
    case ContextStrength::Strong:
        return QStringLiteral("Strong");
    }

    return QStringLiteral("Smart");
}

QString contextStrengthStorageValue(const ContextStrength strength)
{
    switch (strength)
    {
    case ContextStrength::Minimal:
        return QStringLiteral("minimal");
    case ContextStrength::Smart:
        return QStringLiteral("smart");
    case ContextStrength::Strong:
        return QStringLiteral("strong");
    }

    return QStringLiteral("smart");
}

ContextStrength contextStrengthFromString(const QString &value)
{
    const QString token = normalizedToken(value);
    if (token == QStringLiteral("minimal"))
    {
        return ContextStrength::Minimal;
    }

    if (token == QStringLiteral("strong"))
    {
        return ContextStrength::Strong;
    }

    return ContextStrength::Smart;
}

QString terminologyPriorityLabel(const TerminologyPriority priority)
{
    switch (priority)
    {
    case TerminologyPriority::Readability:
        return QStringLiteral("Readability");
    case TerminologyPriority::Balanced:
        return QStringLiteral("Balanced");
    case TerminologyPriority::PreserveLore:
        return QStringLiteral("Preserve Lore");
    }

    return QStringLiteral("Balanced");
}

QString terminologyPriorityStorageValue(const TerminologyPriority priority)
{
    switch (priority)
    {
    case TerminologyPriority::Readability:
        return QStringLiteral("readability");
    case TerminologyPriority::Balanced:
        return QStringLiteral("balanced");
    case TerminologyPriority::PreserveLore:
        return QStringLiteral("preserve_lore");
    }

    return QStringLiteral("balanced");
}

TerminologyPriority terminologyPriorityFromString(const QString &value)
{
    const QString token = normalizedToken(value);
    if (token == QStringLiteral("readability"))
    {
        return TerminologyPriority::Readability;
    }

    if (token == QStringLiteral("preserve_lore") || token == QStringLiteral("preserve-lore"))
    {
        return TerminologyPriority::PreserveLore;
    }

    return TerminologyPriority::Balanced;
}
