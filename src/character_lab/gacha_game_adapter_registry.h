#pragma once

#include "character_lab/game_adapter.h"

#include <QHash>
#include <QSharedPointer>
#include <QStringList>

namespace CharacterLab
{

class GachaGameAdapterRegistry
{
public:
    void registerProfile(const GameProfile &profile);
    bool contains(const QString &gameId) const;
    QSharedPointer<const GameAdapter> adapter(const QString &gameId) const;
    QStringList supportedGameIds() const;
    QStringList validateTerminology() const;

private:
    QHash<QString, QSharedPointer<const GameAdapter>> m_adapters;
};

} // namespace CharacterLab
