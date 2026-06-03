#include "ui/chameleon_theme_registry.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "core/utility.h"

namespace
{

QStringList parseStringList(const QJsonObject &object, const QString &key)
{
    QStringList values;
    const QJsonArray array = object.value(key).toArray();
    values.reserve(array.size());

    for (const QJsonValue &value : array)
    {
        const QString item = value.toString().trimmed();
        if (!item.isEmpty())
        {
            values.append(item);
        }
    }

    values.removeDuplicates();
    return values;
}

QColor parseColor(const QJsonObject &object, const QString &key, const QColor &fallback)
{
    const QString value = object.value(key).toString().trimmed();
    const QColor parsed(value);
    return parsed.isValid() ? parsed : fallback;
}

ChameleonAccentPalette defaultAccentPalette()
{
    ChameleonAccentPalette palette;
    palette.primary = QColor(QStringLiteral("#42e7ff"));
    palette.secondary = QColor(QStringLiteral("#a88cff"));
    palette.highlight = QColor(QStringLiteral("#ecf7ff"));
    palette.rim = QColor(QStringLiteral("#8ff3ff"));
    palette.plaqueStart = QColor(QStringLiteral("#120e26"));
    palette.plaqueEnd = QColor(QStringLiteral("#07182c"));
    palette.textPrimary = QColor(QStringLiteral("#f7fbff"));
    palette.textSecondary = QColor(QStringLiteral("#c7c4e6"));
    palette.mist = QColor(QStringLiteral("#8174ff"));
    return palette;
}

ChameleonAmbientGlow defaultAmbientGlow()
{
    ChameleonAmbientGlow glow;
    glow.halo = QColor(QStringLiteral("#edf2ff"));
    glow.aura = QColor(QStringLiteral("#7b63ff"));
    glow.bloom = QColor(QStringLiteral("#47eaff"));
    return glow;
}

ChameleonAnimationPreset defaultAnimationPreset()
{
    ChameleonAnimationPreset preset;
    preset.id = QStringLiteral("livegame_breathe");
    preset.loopDurationMs = 8200;
    preset.swayAmplitude = 0.82;
    preset.liftAmplitude = 0.76;
    preset.glowPulseAmplitude = 1.08;
    preset.moteOrbitAmplitude = 0.72;
    return preset;
}

ChameleonPerformancePolicy defaultPerformancePolicy()
{
    ChameleonPerformancePolicy policy;
    policy.frameIntervalMs = 96;
    policy.reducedFrameIntervalMs = 160;
    policy.reducedMotionScale = 0.55;
    policy.allowStaticWhenConstrained = true;
    return policy;
}

ChameleonThemePack parsePack(const QJsonObject &object)
{
    ChameleonThemePack pack = ChameleonThemeRegistry::builtInDefaultPack();

    pack.packId = object.value(QStringLiteral("pack_id")).toString().trimmed();
    pack.gameId = object.value(QStringLiteral("game_id")).toString().trimmed();
    pack.canonicalGameTitle = object.value(QStringLiteral("canonical_title")).toString().trimmed();
    pack.signatureCharacterName = object.value(QStringLiteral("signature_character")).toString().trimmed();
    pack.artworkPaths = parseStringList(object, QStringLiteral("artwork_paths"));
    pack.fallbackArtworkPath = object.value(QStringLiteral("fallback_artwork_path")).toString().trimmed();
    pack.idleFramePaths = parseStringList(object, QStringLiteral("idle_frame_paths"));
    pack.titleText = object.value(QStringLiteral("title_text")).toString().trimmed();
    pack.subtitleText = object.value(QStringLiteral("subtitle_text")).toString().trimmed();
    pack.motifFamily = object.value(QStringLiteral("motif_family")).toString().trimmed();
    pack.isDefaultPack = object.value(QStringLiteral("is_default")).toBool(false);

    const QJsonObject accentObject = object.value(QStringLiteral("accent")).toObject();
    const ChameleonAccentPalette defaultAccent = defaultAccentPalette();
    pack.accent.primary = parseColor(accentObject, QStringLiteral("primary"), defaultAccent.primary);
    pack.accent.secondary = parseColor(accentObject, QStringLiteral("secondary"), defaultAccent.secondary);
    pack.accent.highlight = parseColor(accentObject, QStringLiteral("highlight"), defaultAccent.highlight);
    pack.accent.rim = parseColor(accentObject, QStringLiteral("rim"), defaultAccent.rim);
    pack.accent.plaqueStart = parseColor(accentObject, QStringLiteral("plaque_start"), defaultAccent.plaqueStart);
    pack.accent.plaqueEnd = parseColor(accentObject, QStringLiteral("plaque_end"), defaultAccent.plaqueEnd);
    pack.accent.textPrimary = parseColor(accentObject, QStringLiteral("text_primary"), defaultAccent.textPrimary);
    pack.accent.textSecondary = parseColor(accentObject, QStringLiteral("text_secondary"), defaultAccent.textSecondary);
    pack.accent.mist = parseColor(accentObject, QStringLiteral("mist"), defaultAccent.mist);

    const QJsonObject glowObject = object.value(QStringLiteral("ambient_glow")).toObject();
    const ChameleonAmbientGlow defaultGlow = defaultAmbientGlow();
    pack.glow.halo = parseColor(glowObject, QStringLiteral("halo"), defaultGlow.halo);
    pack.glow.aura = parseColor(glowObject, QStringLiteral("aura"), defaultGlow.aura);
    pack.glow.bloom = parseColor(glowObject, QStringLiteral("bloom"), defaultGlow.bloom);

    const QJsonObject animationObject = object.value(QStringLiteral("animation")).toObject();
    const ChameleonAnimationPreset defaultAnimation = defaultAnimationPreset();
    pack.animation.id = animationObject.value(QStringLiteral("preset_id")).toString().trimmed();
    if (pack.animation.id.isEmpty())
    {
        pack.animation.id = defaultAnimation.id;
    }
    pack.animation.loopDurationMs = qMax(2200, animationObject.value(QStringLiteral("loop_duration_ms")).toInt(defaultAnimation.loopDurationMs));
    pack.animation.swayAmplitude = qBound(0.0, animationObject.value(QStringLiteral("sway_amplitude")).toDouble(defaultAnimation.swayAmplitude), 2.0);
    pack.animation.liftAmplitude = qBound(0.0, animationObject.value(QStringLiteral("lift_amplitude")).toDouble(defaultAnimation.liftAmplitude), 2.0);
    pack.animation.glowPulseAmplitude = qBound(0.0,
                                               animationObject.value(QStringLiteral("glow_pulse_amplitude")).toDouble(defaultAnimation.glowPulseAmplitude),
                                               2.0);
    pack.animation.moteOrbitAmplitude = qBound(0.0,
                                               animationObject.value(QStringLiteral("mote_orbit_amplitude")).toDouble(defaultAnimation.moteOrbitAmplitude),
                                               2.0);
    if (pack.motifFamily.isEmpty())
    {
        pack.motifFamily = pack.animation.id;
    }

    const QJsonObject performanceObject = object.value(QStringLiteral("performance")).toObject();
    const ChameleonPerformancePolicy defaultPerformance = defaultPerformancePolicy();
    pack.performance.frameIntervalMs = qBound(48,
                                              performanceObject.value(QStringLiteral("frame_interval_ms")).toInt(defaultPerformance.frameIntervalMs),
                                              300);
    pack.performance.reducedFrameIntervalMs = qBound(pack.performance.frameIntervalMs,
                                                     performanceObject.value(QStringLiteral("reduced_frame_interval_ms"))
                                                         .toInt(defaultPerformance.reducedFrameIntervalMs),
                                                     400);
    pack.performance.reducedMotionScale = qBound(0.0,
                                                 performanceObject.value(QStringLiteral("reduced_motion_scale"))
                                                     .toDouble(defaultPerformance.reducedMotionScale),
                                                 1.0);
    pack.performance.allowStaticWhenConstrained = performanceObject.value(QStringLiteral("allow_static_when_constrained"))
                                                      .toBool(defaultPerformance.allowStaticWhenConstrained);

    return pack;
}

} // namespace

bool ChameleonThemePack::isValid() const
{
    return !packId.trimmed().isEmpty();
}

bool ChameleonThemePack::matchesGameId(const QString &candidateGameId) const
{
    return Utility::normalizeComparableText(gameId) == Utility::normalizeComparableText(candidateGameId);
}

QString ChameleonThemePack::resolvedTitleText() const
{
    if (!titleText.trimmed().isEmpty())
    {
        return titleText.trimmed();
    }
    if (!signatureCharacterName.trimmed().isEmpty())
    {
        return signatureCharacterName.trimmed();
    }
    return QStringLiteral("LIVEGAME");
}

QString ChameleonThemePack::resolvedSubtitleText() const
{
    if (!subtitleText.trimmed().isEmpty())
    {
        return subtitleText.trimmed();
    }
    if (!canonicalGameTitle.trimmed().isEmpty())
    {
        return canonicalGameTitle.trimmed();
    }
    return QStringLiteral("BRAND IDENTITY");
}

bool ChameleonThemeRegistry::loadFromFile(const QString &path, QString *errorMessage)
{
    m_packs.clear();
    m_defaultPackId.clear();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open chameleon theme registry: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Invalid chameleon theme registry JSON: %1").arg(parseError.errorString());
        }
        return false;
    }

    const QJsonObject root = document.object();
    QVector<ChameleonThemePack> packs;
    packs.reserve(root.value(QStringLiteral("packs")).toArray().size() + 1);

    const ChameleonThemePack builtInDefault = builtInDefaultPack();
    packs.append(builtInDefault);

    const QJsonArray packArray = root.value(QStringLiteral("packs")).toArray();
    for (const QJsonValue &value : packArray)
    {
        const ChameleonThemePack pack = parsePack(value.toObject());
        if (!pack.isValid())
        {
            continue;
        }

        bool duplicate = false;
        for (const ChameleonThemePack &existing : packs)
        {
            if (Utility::normalizeComparableText(existing.packId) == Utility::normalizeComparableText(pack.packId))
            {
                duplicate = true;
                break;
            }
        }
        if (!duplicate)
        {
            packs.append(pack);
        }
    }

    const QString configuredDefaultPackId = root.value(QStringLiteral("default_pack_id")).toString().trimmed();
    m_defaultPackId = configuredDefaultPackId.isEmpty() ? builtInDefault.packId : configuredDefaultPackId;
    m_packs = packs;
    return true;
}

bool ChameleonThemeRegistry::isEmpty() const
{
    return m_packs.isEmpty();
}

const QVector<ChameleonThemePack> &ChameleonThemeRegistry::packs() const
{
    return m_packs;
}

const ChameleonThemePack *ChameleonThemeRegistry::defaultPack() const
{
    const QString normalizedDefaultId = Utility::normalizeComparableText(m_defaultPackId);
    for (const ChameleonThemePack &pack : m_packs)
    {
        if (Utility::normalizeComparableText(pack.packId) == normalizedDefaultId)
        {
            return &pack;
        }
    }

    return m_packs.isEmpty() ? nullptr : &m_packs.first();
}

const ChameleonThemePack *ChameleonThemeRegistry::packForGameId(const QString &gameId) const
{
    const QString normalizedGameId = Utility::normalizeComparableText(gameId);
    if (normalizedGameId.isEmpty())
    {
        return nullptr;
    }

    for (const ChameleonThemePack &pack : m_packs)
    {
        if (!pack.gameId.trimmed().isEmpty() && pack.matchesGameId(normalizedGameId))
        {
            return &pack;
        }
    }

    return nullptr;
}

ChameleonThemePack ChameleonThemeRegistry::builtInDefaultPack()
{
    ChameleonThemePack pack;
    pack.packId = QStringLiteral("livegame_default");
    pack.canonicalGameTitle = QStringLiteral("LiveGame");
    pack.signatureCharacterName = QStringLiteral("Nyra");
    pack.artworkPaths = {
        QStringLiteral(":/branding/livegame_mascot.png"),
        QStringLiteral(":/branding/livegame-mascot.png"),
        QStringLiteral(":/branding/mascot.png"),
        QStringLiteral(":/mascot/livegame.png")
    };
    pack.titleText = QStringLiteral("LIVEGAME");
    pack.subtitleText = QStringLiteral("NYRA VEIL CORE");
    pack.isDefaultPack = true;
    pack.accent = defaultAccentPalette();
    pack.glow = defaultAmbientGlow();
    pack.animation = defaultAnimationPreset();
    pack.performance = defaultPerformancePolicy();
    pack.motifFamily = QStringLiteral("core_signal");
    return pack;
}
