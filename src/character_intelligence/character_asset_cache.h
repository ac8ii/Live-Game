#pragma once

#include <QString>

namespace CharacterIntelligence
{

// Future cloud assets will be fetched and verified by a backend-aware provider/cache
// layer. This skeleton only resolves deterministic cache keys and existing local files.
class CharacterAssetCache final
{
public:
    QString cacheRootPath() const;
    QString cacheKey(const QString &characterId, const QString &assetVersion, const QString &assetTypeId) const;
    QString cachedAssetPath(const QString &characterId, const QString &assetVersion, const QString &assetTypeId) const;
    bool hasCachedAsset(const QString &characterId, const QString &assetVersion, const QString &assetTypeId) const;
};

} // namespace CharacterIntelligence
