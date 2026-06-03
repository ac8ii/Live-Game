#include "character_intelligence/character_intelligence_types.h"

namespace CharacterIntelligence
{

QString LocalizedText::display(const QString &preferredLocale) const
{
    const QString normalizedPreferred = preferredLocale.trimmed().toLower();
    if (!normalizedPreferred.isEmpty())
    {
        const auto exact = values.constFind(normalizedPreferred);
        if (exact != values.cend() && !exact.value().trimmed().isEmpty())
        {
            return exact.value();
        }

        const QString languageOnly = normalizedPreferred.section(QLatin1Char('-'), 0, 0);
        const auto language = values.constFind(languageOnly);
        if (language != values.cend() && !language.value().trimmed().isEmpty())
        {
            return language.value();
        }
    }

    const auto defaultValue = values.constFind(defaultLocale);
    if (defaultValue != values.cend() && !defaultValue.value().trimmed().isEmpty())
    {
        return defaultValue.value();
    }

    const auto english = values.constFind(QStringLiteral("en"));
    if (english != values.cend() && !english.value().trimmed().isEmpty())
    {
        return english.value();
    }

    return values.isEmpty() ? QString() : values.constBegin().value();
}

LocalizedText localized(const QString &english, const QString &arabic)
{
    LocalizedText text;
    text.defaultLocale = QStringLiteral("en");
    text.values.insert(QStringLiteral("en"), english);
    if (!arabic.trimmed().isEmpty())
    {
        text.values.insert(QStringLiteral("ar"), arabic);
    }
    return text;
}

SourceMetadata mockSource(const QString &patchVersion, const QString &sourceId)
{
    SourceMetadata source;
    source.sourceType = QStringLiteral("MOCK_DATA");
    source.sourceId = sourceId.trimmed().isEmpty() ? QStringLiteral("mock_character_intelligence_provider") : sourceId.trimmed();
    source.sourceVersion = QStringLiteral("foundation-mock-v1");
    source.schemaVersion = QStringLiteral("character-intelligence-contract-v1");
    source.patchVersion = patchVersion;
    source.syncRevision = QStringLiteral("local-preview");
    source.generatedAtIso = QStringLiteral("2026-05-09T00:00:00+03:00");
    source.confidence = 0.72;
    source.mockData = true;
    return source;
}

QString providerModeId(const CharacterIntelligenceProviderMode mode)
{
    switch (mode)
    {
    case CharacterIntelligenceProviderMode::Mock:
        return QStringLiteral("mock");
    case CharacterIntelligenceProviderMode::DevelopmentRegistry:
        return QStringLiteral("development_registry");
    case CharacterIntelligenceProviderMode::Cloud:
        return QStringLiteral("cloud");
    }
    return QStringLiteral("mock");
}

LocalizedText providerModeDisplayName(const CharacterIntelligenceProviderMode mode)
{
    switch (mode)
    {
    case CharacterIntelligenceProviderMode::Mock:
        return localized(QStringLiteral("Mock Preview"), QString::fromUtf8(u8"معاينة تجريبية"));
    case CharacterIntelligenceProviderMode::DevelopmentRegistry:
        return localized(QStringLiteral("Development Registry"), QString::fromUtf8(u8"سجل التطوير"));
    case CharacterIntelligenceProviderMode::Cloud:
        return localized(QStringLiteral("Cloud"), QString::fromUtf8(u8"السحابة"));
    }
    return localized(QStringLiteral("Mock Preview"));
}

} // namespace CharacterIntelligence
