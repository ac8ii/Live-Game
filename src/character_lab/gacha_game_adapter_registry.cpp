#include "character_lab/gacha_game_adapter_registry.h"

#include <algorithm>

namespace CharacterLab
{

void GachaGameAdapterRegistry::registerProfile(const GameProfile &profile)
{
    if (profile.gameId.isEmpty() || !profile.supported)
    {
        return;
    }
    m_adapters.insert(profile.gameId, QSharedPointer<const GameAdapter>(new ProfileGameAdapter(profile)));
}

bool GachaGameAdapterRegistry::contains(const QString &gameId) const
{
    return m_adapters.contains(gameId);
}

QSharedPointer<const GameAdapter> GachaGameAdapterRegistry::adapter(const QString &gameId) const
{
    return m_adapters.value(gameId);
}

QStringList GachaGameAdapterRegistry::supportedGameIds() const
{
    QStringList ids = m_adapters.keys();
    std::sort(ids.begin(), ids.end());
    return ids;
}

QStringList GachaGameAdapterRegistry::validateTerminology() const
{
    QStringList errors;
    for (auto it = m_adapters.cbegin(); it != m_adapters.cend(); ++it)
    {
        const QSharedPointer<const GameAdapter> adapter = it.value();
        if (adapter->characterLabel().isEmpty() || adapter->equipmentLabel().isEmpty()
            || adapter->gearSetLabel().isEmpty() || adapter->teamLabel().isEmpty())
        {
            errors.append(QStringLiteral("%1 has incomplete adapter labels").arg(it.key()));
        }
        if (it.key() != QStringLiteral("genshin"))
        {
            const QString labels = QStringList{
                adapter->equipmentLabel(),
                adapter->gearSetLabel(),
                adapter->teamLabel(),
            }.join(QLatin1Char(' '));
            if (labels.contains(QStringLiteral("Artifact"), Qt::CaseInsensitive)
                || labels.contains(QStringLiteral("Genshin"), Qt::CaseInsensitive))
            {
                errors.append(QStringLiteral("%1 leaks Genshin terminology: %2").arg(it.key(), labels));
            }
        }
    }
    return errors;
}

} // namespace CharacterLab
