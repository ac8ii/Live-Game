#include "context/game_profile_manager.h"

#include "context/game_registry.h"

void GameProfileManager::setRegistry(const GameRegistry *registry)
{
    m_registry = registry;
}

const GameProfile *GameProfileManager::loadProfile(const QString &gameId, QString *errorMessage)
{
    const QString normalizedGameId = gameId.trimmed();
    if (normalizedGameId.isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Active game id is empty.");
        }
        return nullptr;
    }

    const auto cached = m_cache.constFind(normalizedGameId);
    if (cached != m_cache.cend())
    {
        return &cached.value();
    }

    if (m_registry == nullptr)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Game profile registry has not been configured.");
        }
        return nullptr;
    }

    const GameRegistryEntry *entry = m_registry->entryForGameId(normalizedGameId);
    if (entry == nullptr || entry->profilePath.trimmed().isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("No profile path is registered for game id %1.").arg(normalizedGameId);
        }
        return nullptr;
    }

    GameProfile profile;
    if (!profile.loadFromFile(entry->profilePath, errorMessage))
    {
        return nullptr;
    }

    m_cache.insert(normalizedGameId, profile);
    return &m_cache[normalizedGameId];
}

const GameProfile *GameProfileManager::activateProfile(const QString &gameId, QString *errorMessage)
{
    const GameProfile *profile = loadProfile(gameId, errorMessage);
    if (profile != nullptr)
    {
        m_activeGameId = profile->gameId;
    }
    else
    {
        m_activeGameId.clear();
    }

    return profile;
}

const GameProfile *GameProfileManager::activeProfile() const
{
    if (m_activeGameId.isEmpty())
    {
        return nullptr;
    }

    const auto it = m_cache.constFind(m_activeGameId);
    return it == m_cache.cend() ? nullptr : &it.value();
}

QString GameProfileManager::activeGameId() const
{
    return m_activeGameId;
}

void GameProfileManager::clearActiveProfile()
{
    m_activeGameId.clear();
}

void GameProfileManager::clearCache()
{
    m_cache.clear();
    m_activeGameId.clear();
}
