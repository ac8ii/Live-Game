#include "character_intelligence/livegame_context_state.h"

#include <QtGlobal>

namespace CharacterIntelligence
{

bool LiveGameTeamContext::isEmpty() const
{
    return characterIds.isEmpty() && displayNames.isEmpty();
}

QString LiveGameTeamContext::displayText() const
{
    if (!displayNames.isEmpty())
    {
        return displayNames.join(QStringLiteral(" / "));
    }
    return characterIds.join(QStringLiteral(" / "));
}

bool LiveGameContextState::hasGame() const
{
    return !currentGameId.trimmed().isEmpty() || !currentGameDisplayName.trimmed().isEmpty();
}

bool LiveGameContextState::hasCharacter() const
{
    return !currentCharacterId.trimmed().isEmpty() || !currentCharacterDisplayName.trimmed().isEmpty();
}

bool LiveGameContextState::hasTeam() const
{
    return !currentTeam.isEmpty();
}

bool LiveGameContextState::isSupportedGameContext() const
{
    return contextState == LiveGameContextStateId::GameDetected
        || contextState == LiveGameContextStateId::CharacterDetected
        || contextState == LiveGameContextStateId::PartialContext;
}

QString liveGameContextStateIdName(const LiveGameContextStateId state)
{
    switch (state)
    {
    case LiveGameContextStateId::NoGameDetected:
        return QStringLiteral("NoGameDetected");
    case LiveGameContextStateId::GameDetected:
        return QStringLiteral("GameDetected");
    case LiveGameContextStateId::CharacterDetected:
        return QStringLiteral("CharacterDetected");
    case LiveGameContextStateId::PartialContext:
        return QStringLiteral("PartialContext");
    case LiveGameContextStateId::UnsupportedGame:
        return QStringLiteral("UnsupportedGame");
    }
    return QStringLiteral("Unknown");
}

QString liveGameContextSourceTypeName(const LiveGameContextSourceType sourceType)
{
    switch (sourceType)
    {
    case LiveGameContextSourceType::ManualFallback:
        return QStringLiteral("ManualFallback");
    case LiveGameContextSourceType::WindowContext:
        return QStringLiteral("WindowContext");
    case LiveGameContextSourceType::ProcessContext:
        return QStringLiteral("ProcessContext");
    case LiveGameContextSourceType::CloudRegistryContext:
        return QStringLiteral("CloudRegistryContext");
    case LiveGameContextSourceType::Unknown:
        return QStringLiteral("Unknown");
    }
    return QStringLiteral("Unknown");
}

bool equivalentContextState(const LiveGameContextState &left, const LiveGameContextState &right)
{
    return left.currentGameId == right.currentGameId
        && left.currentGameDisplayName == right.currentGameDisplayName
        && left.currentCharacterId == right.currentCharacterId
        && left.currentCharacterDisplayName == right.currentCharacterDisplayName
        && left.currentTeam.characterIds == right.currentTeam.characterIds
        && left.currentTeam.displayNames == right.currentTeam.displayNames
        && left.processId == right.processId
        && left.executableName == right.executableName
        && left.windowTitle == right.windowTitle
        && left.windowHandle == right.windowHandle
        && qFuzzyCompare(left.detectionConfidence + 1.0, right.detectionConfidence + 1.0)
        && left.contextState == right.contextState
        && left.sourceType == right.sourceType
        && left.sourceDetail == right.sourceDetail
        && left.detectionSummary == right.detectionSummary;
}

} // namespace CharacterIntelligence
