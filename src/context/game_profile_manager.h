#pragma once

#include <QHash>
#include <QString>

#include "context/game_profile.h"

class GameRegistry;

class GameProfileManager final
{
public:
    void setRegistry(const GameRegistry *registry);
    const GameProfile *loadProfile(const QString &gameId, QString *errorMessage = nullptr);
    const GameProfile *activateProfile(const QString &gameId, QString *errorMessage = nullptr);
    const GameProfile *activeProfile() const;
    QString activeGameId() const;
    void clearActiveProfile();
    void clearCache();

private:
    const GameRegistry *m_registry = nullptr;
    QHash<QString, GameProfile> m_cache;
    QString m_activeGameId;
};
