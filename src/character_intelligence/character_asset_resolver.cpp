#include "character_intelligence/character_asset_resolver.h"

#include <QFileInfo>
#include <QUrl>

#include <utility>

namespace CharacterIntelligence
{

namespace
{

QString initialsFor(const LocalizedText &name)
{
    const QStringList parts = name.display(QStringLiteral("ar")).simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QString initials;
    for (const QString &part : parts)
    {
        if (!part.isEmpty())
        {
            initials.append(part.left(1).toUpper());
        }
        if (initials.size() >= 2)
        {
            break;
        }
    }
    return initials.isEmpty() ? QStringLiteral("?") : initials;
}

QString colorOrDefault(const QString &candidate, const QString &fallback)
{
    const QString trimmed = candidate.trimmed();
    return trimmed.isEmpty() ? fallback : trimmed;
}

QString referenceForType(const CharacterAssetProfile &profile, const QString &typeId)
{
    if (typeId == QStringLiteral("icon"))
    {
        return profile.iconUrl;
    }
    if (typeId == QStringLiteral("portrait"))
    {
        return profile.portraitUrl;
    }
    if (typeId == QStringLiteral("splash_art"))
    {
        return profile.splashArtUrl;
    }
    if (typeId == QStringLiteral("element_icon"))
    {
        return profile.elementIconUrl;
    }
    if (typeId == QStringLiteral("role_icon"))
    {
        return profile.roleIconUrl;
    }
    return profile.fullBodyRenderUrl;
}

QStringList fallbackTypeOrder(const QString &preferred)
{
    QStringList order;
    if (!preferred.trimmed().isEmpty())
    {
        order.append(preferred.trimmed());
    }
    for (const QString &typeId : {QStringLiteral("full_body_render"),
                                  QStringLiteral("portrait"),
                                  QStringLiteral("splash_art"),
                                  QStringLiteral("icon")})
    {
        if (!order.contains(typeId))
        {
            order.append(typeId);
        }
    }
    return order;
}

bool isLocalFileReference(const QString &reference, QString *pathOut)
{
    const QUrl url(reference);
    if (url.isLocalFile())
    {
        if (pathOut != nullptr)
        {
            *pathOut = url.toLocalFile();
        }
        return true;
    }

    const QFileInfo info(reference);
    if (info.isAbsolute())
    {
        if (pathOut != nullptr)
        {
            *pathOut = info.absoluteFilePath();
        }
        return true;
    }
    return false;
}

bool isRemoteUrl(const QString &reference)
{
    const QUrl url(reference);
    return url.isValid()
        && (url.scheme() == QStringLiteral("https") || url.scheme() == QStringLiteral("http"))
        && !url.host().trimmed().isEmpty();
}

bool isPlaceholderReference(const QString &reference)
{
    return reference.startsWith(QStringLiteral("mock://"), Qt::CaseInsensitive)
        || reference.startsWith(QStringLiteral("dev://"), Qt::CaseInsensitive);
}

} // namespace

CharacterAssetResolver::CharacterAssetResolver(CharacterAssetCache cache)
    : m_cache(std::move(cache))
{
}

ResolvedCharacterAssetDescriptor CharacterAssetResolver::resolve(const CharacterIdentity &identity,
                                                                 const QString &preferredAssetTypeId) const
{
    const CharacterAssetProfile &profile = identity.assetProfile;
    ResolvedCharacterAssetDescriptor descriptor;
    descriptor.characterId = identity.characterId;
    descriptor.assetStateId = QStringLiteral("missing");
    descriptor.themeColorPrimary = colorOrDefault(profile.themeColorPrimary, QStringLiteral("#28354f"));
    descriptor.themeColorSecondary = colorOrDefault(profile.themeColorSecondary, QStringLiteral("#5c7a9f"));
    descriptor.backgroundStyleId = profile.backgroundStyleId.trimmed().isEmpty()
        ? QStringLiteral("living_gradient")
        : profile.backgroundStyleId.trimmed();
    descriptor.fallbackDisplayMode = profile.fallbackDisplayMode.trimmed().isEmpty()
        ? QStringLiteral("living_gradient_initials")
        : profile.fallbackDisplayMode.trimmed();
    descriptor.initials = initialsFor(identity.displayName);
    descriptor.badgeIds = identity.roleIds + identity.tagIds;
    descriptor.assetVersion = profile.assetVersion;
    descriptor.assetSource = profile.assetSource;
    descriptor.assetConfidence = profile.assetConfidence;
    descriptor.licenseState = profile.licenseState;
    descriptor.source = profile.source.sourceType.trimmed().isEmpty() ? identity.source : profile.source;

    for (const QString &typeId : fallbackTypeOrder(preferredAssetTypeId))
    {
        const QString reference = referenceForType(profile, typeId).trimmed();
        if (reference.isEmpty())
        {
            continue;
        }

        descriptor.assetTypeId = typeId;
        descriptor.assetReference = reference;

        if (m_cache.hasCachedAsset(identity.characterId, profile.assetVersion, typeId))
        {
            descriptor.assetStateId = QStringLiteral("loaded");
            descriptor.localPath = m_cache.cachedAssetPath(identity.characterId, profile.assetVersion, typeId);
            descriptor.hasRenderableLocalAsset = true;
            return descriptor;
        }

        QString localPath;
        if (isLocalFileReference(reference, &localPath))
        {
            const QFileInfo info(localPath);
            if (info.exists() && info.isFile() && info.isReadable())
            {
                descriptor.assetStateId = QStringLiteral("loaded");
                descriptor.localPath = info.absoluteFilePath();
                descriptor.hasRenderableLocalAsset = true;
                return descriptor;
            }
            descriptor.assetStateId = QStringLiteral("missing");
            return descriptor;
        }

        if (isPlaceholderReference(reference))
        {
            descriptor.assetStateId = QStringLiteral("placeholder");
            descriptor.usesPlaceholder = true;
            return descriptor;
        }

        if (isRemoteUrl(reference))
        {
            descriptor.assetStateId = QStringLiteral("asset_pending");
            descriptor.remoteUrl = reference;
            return descriptor;
        }

        descriptor.assetStateId = QStringLiteral("missing");
        return descriptor;
    }

    return descriptor;
}

} // namespace CharacterIntelligence
