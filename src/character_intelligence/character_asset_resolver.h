#pragma once

#include "character_intelligence/character_asset_cache.h"
#include "character_intelligence/character_intelligence_types.h"

#include <QString>
#include <QStringList>

namespace CharacterIntelligence
{

struct ResolvedCharacterAssetDescriptor
{
    QString characterId;
    QString assetTypeId;
    QString assetStateId; // loaded, placeholder, asset_pending, missing
    QString assetReference;
    QString localPath;
    QString remoteUrl;
    bool hasRenderableLocalAsset = false;
    bool usesPlaceholder = false;
    QString themeColorPrimary;
    QString themeColorSecondary;
    QString backgroundStyleId;
    QString fallbackDisplayMode;
    QString initials;
    QStringList badgeIds;
    QString assetVersion;
    QString assetSource;
    double assetConfidence = 0.0;
    QString licenseState;
    SourceMetadata source;
};

// UI-safe resolver for CharacterLabView. It never downloads network assets and
// treats cloud/CDN URLs as future, unresolved asset metadata.
class CharacterAssetResolver final
{
public:
    explicit CharacterAssetResolver(CharacterAssetCache cache = CharacterAssetCache());

    ResolvedCharacterAssetDescriptor resolve(const CharacterIdentity &identity,
                                             const QString &preferredAssetTypeId = QStringLiteral("full_body_render")) const;

private:
    CharacterAssetCache m_cache;
};

} // namespace CharacterIntelligence
