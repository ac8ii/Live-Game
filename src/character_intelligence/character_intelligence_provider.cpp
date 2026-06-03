#include "character_intelligence/character_intelligence_provider.h"

namespace CharacterIntelligence
{

CharacterIntelligenceProvider::CharacterIntelligenceProvider(QObject *parent)
    : QObject(parent)
{
}

CharacterIntelligenceProvider::~CharacterIntelligenceProvider() = default;

QVector<GameContextMatchProfile> CharacterIntelligenceProvider::gameContextMatchProfiles() const
{
    return {};
}

} // namespace CharacterIntelligence
