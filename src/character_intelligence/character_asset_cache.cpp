#include "character_intelligence/character_asset_cache.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

namespace CharacterIntelligence
{

namespace
{

QString safeSegment(QString value, const QString &fallback)
{
    value = value.trimmed();
    if (value.isEmpty())
    {
        value = fallback;
    }
    value.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]+")), QStringLiteral("_"));
    return value.left(120);
}

} // namespace

QString CharacterAssetCache::cacheRootPath() const
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString root = appData.trimmed().isEmpty()
        ? QDir::toNativeSeparators(QDir::homePath() + QStringLiteral("/.livegame/character_intelligence/assets"))
        : QDir::toNativeSeparators(appData + QStringLiteral("/character_intelligence/assets"));
    return root;
}

QString CharacterAssetCache::cacheKey(const QString &characterId, const QString &assetVersion, const QString &assetTypeId) const
{
    return QStringLiteral("%1__%2__%3")
        .arg(safeSegment(characterId, QStringLiteral("unknown_character")),
             safeSegment(assetVersion, QStringLiteral("unversioned")),
             safeSegment(assetTypeId, QStringLiteral("asset")));
}

QString CharacterAssetCache::cachedAssetPath(const QString &characterId,
                                             const QString &assetVersion,
                                             const QString &assetTypeId) const
{
    return QDir::toNativeSeparators(cacheRootPath() + QLatin1Char('/') + cacheKey(characterId, assetVersion, assetTypeId));
}

bool CharacterAssetCache::hasCachedAsset(const QString &characterId,
                                         const QString &assetVersion,
                                         const QString &assetTypeId) const
{
    const QFileInfo info(cachedAssetPath(characterId, assetVersion, assetTypeId));
    return info.exists() && info.isFile() && info.isReadable();
}

} // namespace CharacterIntelligence
