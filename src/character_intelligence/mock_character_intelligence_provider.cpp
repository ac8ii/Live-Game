#include "character_intelligence/mock_character_intelligence_provider.h"

#include <QTimer>
#include <QUuid>

#include <algorithm>

namespace CharacterIntelligence
{

namespace
{

GameProfile makeGame(const QString &gameId,
                     const LocalizedText &name,
                     const QString &publisherId,
                     const QString &patchId,
                     const QStringList &statSystems,
                     const QStringList &equipmentSystems,
                     const QStringList &roleSystems)
{
    GameProfile game;
    game.gameId = gameId;
    game.displayName = name;
    game.publisherId = publisherId;
    game.currentPatchId = patchId;
    game.supportedLocaleIds = {QStringLiteral("en"), QStringLiteral("ar")};
    game.statSystemIds = statSystems;
    game.equipmentSystemIds = equipmentSystems;
    game.roleSystemIds = roleSystems;
    game.adapter.adapterId = QStringLiteral("%1.cloud-adapter-preview").arg(gameId);
    game.adapter.gameId = gameId;
    game.adapter.adapterVersion = QStringLiteral("mock-adapter-v1");
    game.adapter.displayName = localized(QStringLiteral("Mock cloud adapter for %1").arg(name.display()));
    game.adapter.supportedStatSystemIds = statSystems;
    game.adapter.supportedEquipmentSystemIds = equipmentSystems;
    game.adapter.supportedRoleSystemIds = roleSystems;
    game.adapter.accountSnapshotCapabilityIds = {
        QStringLiteral("owned_characters"),
        QStringLiteral("owned_equipment"),
        QStringLiteral("progress_band")
    };
    game.source = mockSource(patchId, QStringLiteral("mock.games.%1").arg(gameId));
    game.adapter.source = game.source;
    return game;
}

CharacterIdentity makeIdentity(const QString &gameId,
                               const QString &characterId,
                               const LocalizedText &name,
                               const QStringList &roles,
                               const QStringList &tags,
                               const QHash<QString, QString> &attributes,
                               const QString &patchId)
{
    CharacterIdentity identity;
    identity.gameId = gameId;
    identity.characterId = characterId;
    identity.displayName = name;
    identity.roleIds = roles;
    identity.tagIds = tags;
    identity.gameAttributes = attributes;
    identity.releasePatchId = patchId;
    identity.source = mockSource(patchId, QStringLiteral("mock.characters.%1").arg(characterId));
    return identity;
}

CharacterIdentity withMockAsset(CharacterIdentity identity,
                                const QString &themeColorPrimary,
                                const QString &themeColorSecondary,
                                const QString &backgroundStyleId)
{
    CharacterAssetProfile asset;
    asset.characterId = identity.characterId;
    asset.gameId = identity.gameId;
    asset.iconUrl = QStringLiteral("mock://character-intelligence/%1/icon").arg(identity.characterId);
    asset.portraitUrl = QStringLiteral("mock://character-intelligence/%1/portrait").arg(identity.characterId);
    asset.fullBodyRenderUrl = QStringLiteral("mock://character-intelligence/%1/full-body").arg(identity.characterId);
    asset.splashArtUrl = QStringLiteral("mock://character-intelligence/%1/splash").arg(identity.characterId);
    asset.themeColorPrimary = themeColorPrimary;
    asset.themeColorSecondary = themeColorSecondary;
    asset.backgroundStyleId = backgroundStyleId;
    asset.assetVersion = QStringLiteral("mock-character-assets-v1");
    asset.assetSource = QStringLiteral("MOCK_DATA");
    asset.assetConfidence = 0.72;
    asset.licenseState = QStringLiteral("MOCK_INTERNAL_PLACEHOLDER");
    asset.fallbackDisplayMode = QStringLiteral("living_gradient_initials");
    asset.visualLabel = identity.displayName;
    asset.metadata.insert(QStringLiteral("renderPolicy"), QStringLiteral("placeholder_only_no_copyrighted_images"));
    asset.metadata.insert(QStringLiteral("futureDelivery"), QStringLiteral("cloud_cdn_cache_ready"));
    asset.source = mockSource(identity.releasePatchId, QStringLiteral("mock.assets.%1").arg(identity.characterId));
    identity.assetProfile = asset;
    return identity;
}

CharacterCombatProfile makeCombat(const CharacterIdentity &identity,
                                  const QString &primaryRole,
                                  const QStringList &secondaryRoles,
                                  const QStringList &damageTypes,
                                  const QStringList &resourceTypes,
                                  const QStringList &contentModes,
                                  const QStringList &scalingStats,
                                  const LocalizedText &summary)
{
    CharacterCombatProfile combat;
    combat.characterId = identity.characterId;
    combat.gameId = identity.gameId;
    combat.primaryRoleId = primaryRole;
    combat.secondaryRoleIds = secondaryRoles;
    combat.damageTypeIds = damageTypes;
    combat.resourceTypeIds = resourceTypes;
    combat.contentModeIds = contentModes;
    combat.scalingStatIds = scalingStats;
    combat.summary = summary;
    combat.source = identity.source;
    return combat;
}

EquipmentRecommendation equip(const QString &systemId,
                              const QString &slotId,
                              const QString &itemId,
                              const LocalizedText &name,
                              const QString &rank,
                              const LocalizedText &reason)
{
    EquipmentRecommendation item;
    item.equipmentSystemId = systemId;
    item.slotId = slotId;
    item.itemId = itemId;
    item.displayName = name;
    item.rankId = rank;
    item.acquisitionTypeId = QStringLiteral("mixed");
    item.reason = reason;
    item.source = mockSource(QStringLiteral("mock-patch"), QStringLiteral("mock.equipment.%1").arg(itemId));
    return item;
}

StatRecommendation stat(const QString &systemId,
                        const QString &statId,
                        const LocalizedText &name,
                        const QString &priority,
                        const QString &target,
                        const LocalizedText &reason)
{
    StatRecommendation recommendation;
    recommendation.statSystemId = systemId;
    recommendation.statId = statId;
    recommendation.displayName = name;
    recommendation.priorityId = priority;
    recommendation.targetExpression = target;
    recommendation.reason = reason;
    recommendation.source = mockSource(QStringLiteral("mock-patch"), QStringLiteral("mock.stats.%1").arg(statId));
    return recommendation;
}

TeamRecommendation team(const QString &teamId,
                        const LocalizedText &name,
                        const QStringList &characters,
                        const QStringList &roles,
                        const QStringList &contentModes,
                        const QStringList &synergies,
                        const LocalizedText &summary)
{
    TeamRecommendation recommendation;
    recommendation.teamId = teamId;
    recommendation.displayName = name;
    recommendation.characterIds = characters;
    recommendation.roleIds = roles;
    recommendation.contentModeIds = contentModes;
    recommendation.synergyTagIds = synergies;
    recommendation.strategySummary = summary;
    recommendation.source = mockSource(QStringLiteral("mock-patch"), QStringLiteral("mock.teams.%1").arg(teamId));
    return recommendation;
}

UpgradePriority upgrade(const QString &systemId,
                        const QString &upgradeId,
                        const LocalizedText &name,
                        const QString &priority,
                        const int order,
                        const LocalizedText &reason)
{
    UpgradePriority item;
    item.upgradeSystemId = systemId;
    item.upgradeId = upgradeId;
    item.displayName = name;
    item.priorityId = priority;
    item.order = order;
    item.reason = reason;
    item.source = mockSource(QStringLiteral("mock-patch"), QStringLiteral("mock.upgrades.%1").arg(upgradeId));
    return item;
}

BuildVariant variant(const QString &gameId,
                     const QString &characterId,
                     const QString &variantId,
                     const QString &buildSystemId,
                     const QString &roleId,
                     const QString &contentModeId,
                     const LocalizedText &name,
                     const LocalizedText &summary,
                     const QVector<EquipmentRecommendation> &equipment,
                     const QVector<StatRecommendation> &stats,
                     const QVector<TeamRecommendation> &teams,
                     const QVector<UpgradePriority> &upgrades,
                     const QString &patchId)
{
    BuildVariant build;
    build.gameId = gameId;
    build.characterId = characterId;
    build.variantId = variantId;
    build.buildSystemId = buildSystemId;
    build.roleId = roleId;
    build.contentModeId = contentModeId;
    build.displayName = name;
    build.summary = summary;
    build.equipment = equipment;
    build.statPriorities = stats;
    build.teams = teams;
    build.upgradePriorities = upgrades;
    build.warningIds = {QStringLiteral("preview_mock_until_cloud_backend")};
    build.confidence = 0.72;
    build.source = mockSource(patchId, QStringLiteral("mock.builds.%1").arg(variantId));
    return build;
}

QString firstOwnedMatch(const QStringList &ownedIds, const QVector<EquipmentRecommendation> &equipment)
{
    for (const EquipmentRecommendation &item : equipment)
    {
        if (ownedIds.contains(item.itemId))
        {
            return item.displayName.display();
        }
    }
    return QString();
}

} // namespace

MockCharacterIntelligenceProvider::MockCharacterIntelligenceProvider(QObject *parent)
    : CharacterIntelligenceProvider(parent)
{
    loadMockData();
}

QString MockCharacterIntelligenceProvider::listGames()
{
    const QString requestId = newRequestId(QStringLiteral("list_games"));
    QVector<GameProfile> games;
    for (auto it = m_gamesById.cbegin(); it != m_gamesById.cend(); ++it)
    {
        games.append(it.value());
    }
    std::sort(games.begin(), games.end(), [](const GameProfile &left, const GameProfile &right) {
        return left.displayName.display() < right.displayName.display();
    });
    QTimer::singleShot(0, this, [this, requestId, games]() {
        emit gamesReady(requestId, games);
    });
    return requestId;
}

QString MockCharacterIntelligenceProvider::listCharacters(const QString &gameId)
{
    const QString requestId = newRequestId(QStringLiteral("list_characters"));
    const QString normalizedGameId = gameId.trimmed();
    if (!m_gamesById.contains(normalizedGameId))
    {
        QTimer::singleShot(0, this, [this, requestId, normalizedGameId]() {
            emit requestFailed(requestId,
                               QStringLiteral("listCharacters"),
                               QStringLiteral("Unknown game id: %1").arg(normalizedGameId));
        });
        return requestId;
    }

    QVector<CharacterIdentity> characters = m_charactersByGameId.value(normalizedGameId);
    std::sort(characters.begin(), characters.end(), [](const CharacterIdentity &left, const CharacterIdentity &right) {
        return left.displayName.display() < right.displayName.display();
    });
    QTimer::singleShot(0, this, [this, requestId, normalizedGameId, characters]() {
        emit charactersReady(requestId, normalizedGameId, characters);
    });
    return requestId;
}

QString MockCharacterIntelligenceProvider::getCharacter(const QString &characterId)
{
    const QString requestId = newRequestId(QStringLiteral("get_character"));
    const QString normalizedCharacterId = characterId.trimmed();
    const auto profile = m_profilesByCharacterId.constFind(normalizedCharacterId);
    if (profile == m_profilesByCharacterId.cend())
    {
        QTimer::singleShot(0, this, [this, requestId, normalizedCharacterId]() {
            emit requestFailed(requestId,
                               QStringLiteral("getCharacter"),
                               QStringLiteral("Unknown character id: %1").arg(normalizedCharacterId));
        });
        return requestId;
    }

    const CharacterBuildProfile value = profile.value();
    QTimer::singleShot(0, this, [this, requestId, value]() {
        emit characterReady(requestId, value);
    });
    return requestId;
}

QString MockCharacterIntelligenceProvider::getBuildProfiles(const QString &characterId)
{
    const QString requestId = newRequestId(QStringLiteral("get_build_profiles"));
    const QString normalizedCharacterId = characterId.trimmed();
    const auto profile = m_profilesByCharacterId.constFind(normalizedCharacterId);
    if (profile == m_profilesByCharacterId.cend())
    {
        QTimer::singleShot(0, this, [this, requestId, normalizedCharacterId]() {
            emit requestFailed(requestId,
                               QStringLiteral("getBuildProfiles"),
                               QStringLiteral("Unknown character id: %1").arg(normalizedCharacterId));
        });
        return requestId;
    }

    const QVector<BuildVariant> builds = profile.value().variants;
    QTimer::singleShot(0, this, [this, requestId, normalizedCharacterId, builds]() {
        emit buildProfilesReady(requestId, normalizedCharacterId, builds);
    });
    return requestId;
}

QString MockCharacterIntelligenceProvider::analyzeCharacterBuild(const CharacterAnalysisRequest &request)
{
    const QString requestId = request.requestId.trimmed().isEmpty() ? newRequestId(QStringLiteral("analysis")) : request.requestId.trimmed();
    const QString characterId = request.characterId.trimmed();
    const auto profile = m_profilesByCharacterId.constFind(characterId);
    if (profile == m_profilesByCharacterId.cend())
    {
        CharacterAnalysisResult failed;
        failed.requestId = requestId;
        failed.errorCode = QStringLiteral("unknown_character");
        failed.errorMessage = QStringLiteral("Unknown character id: %1").arg(characterId);
        failed.source = mockSource(QStringLiteral("mock-patch"), QStringLiteral("mock.analysis.failure"));
        QTimer::singleShot(0, this, [this, requestId, failed]() {
            emit analysisReady(requestId, failed);
        });
        return requestId;
    }

    CharacterBuildProfile selectedProfile = profile.value();
    BuildVariant selectedVariant = selectedProfile.variants.isEmpty() ? BuildVariant{} : selectedProfile.variants.first();
    for (const BuildVariant &candidate : selectedProfile.variants)
    {
        if (!request.desiredRoleId.trimmed().isEmpty() && candidate.roleId == request.desiredRoleId.trimmed())
        {
            selectedVariant = candidate;
            break;
        }
    }

    if (request.hasAccountSnapshot)
    {
        for (EquipmentRecommendation &item : selectedVariant.equipment)
        {
            item.accountOwned = request.accountSnapshot.ownedEquipmentIds.contains(item.itemId);
        }
    }

    CharacterAnalysisResult result;
    result.requestId = requestId;
    result.success = true;
    result.character = selectedProfile.identity;
    result.combatProfile = selectedProfile.combatProfile;
    result.recommendedVariant = selectedVariant;
    result.confidence = 0.74;
    result.source = mockSource(selectedVariant.source.patchVersion, QStringLiteral("mock.analysis.%1").arg(characterId));
    result.buildHealthTierId = request.hasAccountSnapshot ? QStringLiteral("mock_preview_personalized") : QStringLiteral("mock_preview_general");
    result.buildHealthScore = request.hasAccountSnapshot ? 78.0 : 68.0;
    result.personalizedActionIds = {
        QStringLiteral("choose_variant:%1").arg(selectedVariant.variantId),
        QStringLiteral("prioritize_core_stats"),
        QStringLiteral("upgrade_highest_value_nodes")
    };
    result.warnings = {
        QStringLiteral("MOCK_DATA preview only. Backend account scanner and build engine are not connected yet."),
        QStringLiteral("No OpenAI or local account scan was used by the desktop client.")
    };

    const QString ownedMatch = request.hasAccountSnapshot ? firstOwnedMatch(request.accountSnapshot.ownedEquipmentIds, selectedVariant.equipment) : QString();
    const QString accountLine = ownedMatch.isEmpty()
        ? QStringLiteral("This preview uses a generic cloud-shaped plan because account inventory is not connected yet.")
        : QStringLiteral("Mock account preview detected usable owned equipment: %1.").arg(ownedMatch);
    result.strategicExplanation = localized(
        QStringLiteral("%1 Build around %2, then follow the upgrade path in order. This is a temporary mock strategy that will later be produced by the LiveGame backend.")
            .arg(accountLine, selectedVariant.displayName.display()),
        QString::fromUtf8(u8"%1 ابنِ الشخصية حول %2 ثم اتبع مسار التطوير بالترتيب. هذه استراتيجية تجريبية مؤقتة إلى أن ينتجها خادم LiveGame.")
            .arg(accountLine, selectedVariant.displayName.display(QStringLiteral("ar"))));

    QTimer::singleShot(0, this, [this, requestId, result]() {
        emit analysisReady(requestId, result);
    });
    return requestId;
}

QVector<GameContextMatchProfile> MockCharacterIntelligenceProvider::gameContextMatchProfiles() const
{
    return m_matchProfiles;
}

void MockCharacterIntelligenceProvider::loadMockData()
{
    m_matchProfiles = {
        {QStringLiteral("genshin_impact"),
         QStringLiteral("Genshin Impact"),
         {QStringLiteral("genshin impact"), QStringLiteral("genshin"), QStringLiteral("yuan shen")},
         {QStringLiteral("GenshinImpact.exe"), QStringLiteral("YuanShen.exe")},
         {QStringLiteral("genshin impact"), QStringLiteral("yuan shen")},
         true},
        {QStringLiteral("honkai_star_rail"),
         QStringLiteral("Honkai: Star Rail"),
         {QStringLiteral("honkai star rail"), QStringLiteral("star rail"), QStringLiteral("hsr")},
         {QStringLiteral("StarRail.exe")},
         {QStringLiteral("honkai star rail"), QStringLiteral("star rail")},
         true},
        {QStringLiteral("wuthering_waves"),
         QStringLiteral("Wuthering Waves"),
         {QStringLiteral("wuthering waves"), QStringLiteral("wuwa")},
         {QStringLiteral("Client-Win64-Shipping.exe"), QStringLiteral("Wuthering Waves.exe")},
         {QStringLiteral("wuthering waves")},
         true}
    };

    m_gamesById.insert(QStringLiteral("genshin_impact"),
                       makeGame(QStringLiteral("genshin_impact"),
                                localized(QStringLiteral("Genshin Impact"), QString::fromUtf8(u8"جينشن إمباكت")),
                                QStringLiteral("hoyoverse"),
                                QStringLiteral("mock-genshin-2026"),
                                {QStringLiteral("genshin.artifact_stats"), QStringLiteral("genshin.energy")},
                                {QStringLiteral("genshin.weapon"), QStringLiteral("genshin.artifact_set")},
                                {QStringLiteral("genshin.roles")}));
    m_gamesById.insert(QStringLiteral("honkai_star_rail"),
                       makeGame(QStringLiteral("honkai_star_rail"),
                                localized(QStringLiteral("Honkai: Star Rail"), QString::fromUtf8(u8"هونكاي: ستار ريل")),
                                QStringLiteral("hoyoverse"),
                                QStringLiteral("mock-hsr-2026"),
                                {QStringLiteral("hsr.relic_stats"), QStringLiteral("hsr.speed_breakpoints")},
                                {QStringLiteral("hsr.light_cone"), QStringLiteral("hsr.relic_set")},
                                {QStringLiteral("hsr.paths")}));
    m_gamesById.insert(QStringLiteral("wuthering_waves"),
                       makeGame(QStringLiteral("wuthering_waves"),
                                localized(QStringLiteral("Wuthering Waves"), QString::fromUtf8(u8"وذرنغ ويفز")),
                                QStringLiteral("kuro_games"),
                                QStringLiteral("mock-wuwa-2026"),
                                {QStringLiteral("wuwa.echo_stats"), QStringLiteral("wuwa.energy_regen")},
                                {QStringLiteral("wuwa.weapon"), QStringLiteral("wuwa.echo_set")},
                                {QStringLiteral("wuwa.roles")}));

    const CharacterIdentity raiden = withMockAsset(
        makeIdentity(QStringLiteral("genshin_impact"),
                     QStringLiteral("genshin_impact.raiden_shogun"),
                     localized(QStringLiteral("Raiden Shogun"), QString::fromUtf8(u8"رايدن شوغن")),
                     {QStringLiteral("energy_driver"), QStringLiteral("burst_dps")},
                     {QStringLiteral("electro"), QStringLiteral("energy_scaling")},
                     {{QStringLiteral("element"), QStringLiteral("electro")}, {QStringLiteral("weaponClass"), QStringLiteral("polearm")}},
                     QStringLiteral("mock-genshin-2026")),
        QStringLiteral("#7A5CFF"),
        QStringLiteral("#62D8FF"),
        QStringLiteral("electro_energy_ring"));
    addProfile({raiden,
                makeCombat(raiden,
                           QStringLiteral("energy_driver"),
                           {QStringLiteral("burst_dps")},
                           {QStringLiteral("electro")},
                           {QStringLiteral("energy")},
                           {QStringLiteral("abyss"), QStringLiteral("bossing")},
                           {QStringLiteral("energy_recharge"), QStringLiteral("critical_rate"), QStringLiteral("attack_percent")},
                           localized(QStringLiteral("Burst-focused driver that converts energy investment into team damage."),
                                     QString::fromUtf8(u8"محركة ضرر تعتمد على الانفجار وتحول شحن الطاقة إلى ضرر للفريق."))),
                {variant(QStringLiteral("genshin_impact"),
                         raiden.characterId,
                         QStringLiteral("genshin_impact.raiden_shogun.energy_driver"),
                         QStringLiteral("genshin.character_build"),
                         QStringLiteral("energy_driver"),
                         QStringLiteral("abyss"),
                         localized(QStringLiteral("Energy Driver Plan"), QString::fromUtf8(u8"خطة محركة الطاقة")),
                         localized(QStringLiteral("Build energy first, then stabilize critical stats and burst uptime."),
                                   QString::fromUtf8(u8"ابنِ الطاقة أولا ثم ثبّت الإحصاءات الحرجة ووقت الانفجار.")),
                         {equip(QStringLiteral("genshin.weapon"),
                                QStringLiteral("weapon"),
                                QStringLiteral("engulfing_lightning"),
                                localized(QStringLiteral("Engulfing Lightning")),
                                QStringLiteral("best"),
                                localized(QStringLiteral("Converts energy investment into damage."))),
                          equip(QStringLiteral("genshin.artifact_set"),
                                QStringLiteral("set"),
                                QStringLiteral("emblem_of_severed_fate"),
                                localized(QStringLiteral("Emblem of Severed Fate")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Matches burst and energy scaling.")))},
                         {stat(QStringLiteral("genshin.artifact_stats"),
                               QStringLiteral("energy_recharge"),
                               localized(QStringLiteral("Energy Recharge")),
                               QStringLiteral("top"),
                               QStringLiteral("comfortable burst uptime"),
                               localized(QStringLiteral("Keeps the build plan active every rotation."))),
                          stat(QStringLiteral("genshin.artifact_stats"),
                               QStringLiteral("critical_rate"),
                               localized(QStringLiteral("Critical Rate")),
                               QStringLiteral("high"),
                               QStringLiteral("stable crit balance"),
                               localized(QStringLiteral("Stabilizes burst damage output.")))},
                         {team(QStringLiteral("genshin.raiden_national"),
                               localized(QStringLiteral("Energy Core Team")),
                               {raiden.characterId, QStringLiteral("genshin_impact.bennett"), QStringLiteral("flex.offfield_dps"), QStringLiteral("flex.reaction_support")},
                               {QStringLiteral("energy_driver"), QStringLiteral("buffer"), QStringLiteral("offfield_dps")},
                               {QStringLiteral("abyss")},
                               {QStringLiteral("energy_loop"), QStringLiteral("burst_rotation")},
                               localized(QStringLiteral("Use the team as a rotation battery and burst amplifier.")))},
                         {upgrade(QStringLiteral("genshin.talent"),
                                  QStringLiteral("burst"),
                                  localized(QStringLiteral("Burst")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("Main build payoff."))),
                          upgrade(QStringLiteral("genshin.talent"),
                                  QStringLiteral("skill"),
                                  localized(QStringLiteral("Skill")),
                                  QStringLiteral("medium"),
                                  2,
                                  localized(QStringLiteral("Supports energy and off-field value.")))},
                         QStringLiteral("mock-genshin-2026"))},
                mockSource(QStringLiteral("mock-genshin-2026"), QStringLiteral("mock.profile.raiden"))});

    const CharacterIdentity bennett = withMockAsset(
        makeIdentity(QStringLiteral("genshin_impact"),
                     QStringLiteral("genshin_impact.bennett"),
                     localized(QStringLiteral("Bennett"), QString::fromUtf8(u8"بينيت")),
                     {QStringLiteral("buffer"), QStringLiteral("healer")},
                     {QStringLiteral("pyro"), QStringLiteral("attack_buff")},
                     {{QStringLiteral("element"), QStringLiteral("pyro")}, {QStringLiteral("weaponClass"), QStringLiteral("sword")}},
                     QStringLiteral("mock-genshin-2026")),
        QStringLiteral("#FF8F4F"),
        QStringLiteral("#FFD36E"),
        QStringLiteral("support_flare"));
    addProfile({bennett,
                makeCombat(bennett,
                           QStringLiteral("buffer"),
                           {QStringLiteral("healer")},
                           {QStringLiteral("pyro")},
                           {QStringLiteral("energy")},
                           {QStringLiteral("abyss"), QStringLiteral("general")},
                           {QStringLiteral("energy_recharge"), QStringLiteral("hp_percent")},
                           localized(QStringLiteral("Support unit that raises team damage while covering healing."),
                                     QString::fromUtf8(u8"داعم يرفع ضرر الفريق ويغطي العلاج."))),
                {variant(QStringLiteral("genshin_impact"),
                         bennett.characterId,
                         QStringLiteral("genshin_impact.bennett.buffer_healer"),
                         QStringLiteral("genshin.character_build"),
                         QStringLiteral("buffer"),
                         QStringLiteral("general"),
                         localized(QStringLiteral("Buff Healer Plan"), QString::fromUtf8(u8"خطة المعالج الداعم")),
                         localized(QStringLiteral("Build for reliable burst uptime and team attack support."),
                                   QString::fromUtf8(u8"ابنِه لاستمرار الانفجار ودعم هجوم الفريق.")),
                         {equip(QStringLiteral("genshin.weapon"),
                                QStringLiteral("weapon"),
                                QStringLiteral("sapwood_blade"),
                                localized(QStringLiteral("Sapwood Blade")),
                                QStringLiteral("accessible"),
                                localized(QStringLiteral("Accessible energy support option."))),
                          equip(QStringLiteral("genshin.artifact_set"),
                                QStringLiteral("set"),
                                QStringLiteral("noblesse_oblige"),
                                localized(QStringLiteral("Noblesse Oblige")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Turns support uptime into team attack value.")))},
                         {stat(QStringLiteral("genshin.artifact_stats"),
                               QStringLiteral("energy_recharge"),
                               localized(QStringLiteral("Energy Recharge")),
                               QStringLiteral("top"),
                               QStringLiteral("burst every rotation"),
                               localized(QStringLiteral("The build fails if burst uptime is inconsistent."))),
                          stat(QStringLiteral("genshin.artifact_stats"),
                               QStringLiteral("hp_percent"),
                               localized(QStringLiteral("HP%")),
                               QStringLiteral("medium"),
                               QStringLiteral("healing comfort"),
                               localized(QStringLiteral("Improves healing stability.")))},
                         {team(QStringLiteral("genshin.bennett_core"),
                               localized(QStringLiteral("Universal Buff Core")),
                               {bennett.characterId, QStringLiteral("flex.onfield_carry"), QStringLiteral("flex.offfield_dps"), QStringLiteral("flex.resistance_support")},
                               {QStringLiteral("buffer"), QStringLiteral("healer"), QStringLiteral("carry")},
                               {QStringLiteral("general"), QStringLiteral("abyss")},
                               {QStringLiteral("attack_buff"), QStringLiteral("healing")},
                               localized(QStringLiteral("Anchor the team around burst uptime and attack scaling.")))},
                         {upgrade(QStringLiteral("genshin.talent"),
                                  QStringLiteral("burst"),
                                  localized(QStringLiteral("Burst")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("Defines the support build."))),
                          upgrade(QStringLiteral("genshin.level"),
                                  QStringLiteral("weapon_base_attack"),
                                  localized(QStringLiteral("Weapon Base Attack")),
                                  QStringLiteral("high"),
                                  2,
                                  localized(QStringLiteral("Improves buff value where applicable.")))},
                         QStringLiteral("mock-genshin-2026"))},
                mockSource(QStringLiteral("mock-genshin-2026"), QStringLiteral("mock.profile.bennett"))});

    const CharacterIdentity seele = withMockAsset(
        makeIdentity(QStringLiteral("honkai_star_rail"),
                     QStringLiteral("honkai_star_rail.seele"),
                     localized(QStringLiteral("Seele"), QString::fromUtf8(u8"سيلي")),
                     {QStringLiteral("single_target_carry"), QStringLiteral("turn_reset_dps")},
                     {QStringLiteral("quantum"), QStringLiteral("hunt_path")},
                     {{QStringLiteral("path"), QStringLiteral("hunt")}, {QStringLiteral("combatType"), QStringLiteral("quantum")}},
                     QStringLiteral("mock-hsr-2026")),
        QStringLiteral("#8E63FF"),
        QStringLiteral("#46D3FF"),
        QStringLiteral("quantum_focus"));
    addProfile({seele,
                makeCombat(seele,
                           QStringLiteral("single_target_carry"),
                           {QStringLiteral("turn_reset_dps")},
                           {QStringLiteral("quantum")},
                           {QStringLiteral("skill_points")},
                           {QStringLiteral("memory_of_chaos"), QStringLiteral("bossing")},
                           {QStringLiteral("critical_rate"), QStringLiteral("speed"), QStringLiteral("quantum_damage")},
                           localized(QStringLiteral("Fast carry that wants critical consistency and controlled skill point use."),
                                     QString::fromUtf8(u8"حاملة سريعة تحتاج ثبات الضربات الحرجة وإدارة نقاط المهارة."))),
                {variant(QStringLiteral("honkai_star_rail"),
                         seele.characterId,
                         QStringLiteral("honkai_star_rail.seele.quantum_carry"),
                         QStringLiteral("hsr.character_build"),
                         QStringLiteral("single_target_carry"),
                         QStringLiteral("memory_of_chaos"),
                         localized(QStringLiteral("Quantum Carry Plan"), QString::fromUtf8(u8"خطة حاملة الكم")),
                         localized(QStringLiteral("Build critical consistency first, then speed and quantum damage."),
                                   QString::fromUtf8(u8"ابنِ ثبات الضربات الحرجة أولا ثم السرعة وضرر الكم.")),
                         {equip(QStringLiteral("hsr.light_cone"),
                                QStringLiteral("light_cone"),
                                QStringLiteral("cruising_in_the_stellar_sea"),
                                localized(QStringLiteral("Cruising in the Stellar Sea")),
                                QStringLiteral("accessible"),
                                localized(QStringLiteral("Accessible crit scaling for Hunt carries."))),
                          equip(QStringLiteral("hsr.relic_set"),
                                QStringLiteral("relic_set"),
                                QStringLiteral("genius_of_brilliant_stars"),
                                localized(QStringLiteral("Genius of Brilliant Stars")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Matches quantum damage goals.")))},
                         {stat(QStringLiteral("hsr.relic_stats"),
                               QStringLiteral("critical_rate"),
                               localized(QStringLiteral("CRIT Rate")),
                               QStringLiteral("top"),
                               QStringLiteral("consistent carry damage"),
                               localized(QStringLiteral("Reduces reset inconsistency."))),
                          stat(QStringLiteral("hsr.relic_stats"),
                               QStringLiteral("speed"),
                               localized(QStringLiteral("Speed")),
                               QStringLiteral("high"),
                               QStringLiteral("team-tuned breakpoint"),
                               localized(QStringLiteral("Improves action frequency without breaking support timing.")))},
                         {team(QStringLiteral("hsr.seele_quantum_core"),
                               localized(QStringLiteral("Quantum Carry Core")),
                               {seele.characterId, QStringLiteral("flex.harmony_buffer"), QStringLiteral("flex.sustain"), QStringLiteral("flex.defense_shred")},
                               {QStringLiteral("carry"), QStringLiteral("buffer"), QStringLiteral("sustain")},
                               {QStringLiteral("memory_of_chaos")},
                               {QStringLiteral("quantum_damage"), QStringLiteral("crit_buff")},
                               localized(QStringLiteral("Feed turns and buffs into the carry while preserving skill points.")))},
                         {upgrade(QStringLiteral("hsr.traces"),
                                  QStringLiteral("skill"),
                                  localized(QStringLiteral("Skill Trace")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("Primary damage loop."))),
                          upgrade(QStringLiteral("hsr.traces"),
                                  QStringLiteral("ultimate"),
                                  localized(QStringLiteral("Ultimate Trace")),
                                  QStringLiteral("high"),
                                  2,
                                  localized(QStringLiteral("Large burst window.")))},
                         QStringLiteral("mock-hsr-2026"))},
                mockSource(QStringLiteral("mock-hsr-2026"), QStringLiteral("mock.profile.seele"))});

    const CharacterIdentity march = withMockAsset(
        makeIdentity(QStringLiteral("honkai_star_rail"),
                     QStringLiteral("honkai_star_rail.march_7th"),
                     localized(QStringLiteral("March 7th"), QString::fromUtf8(u8"مارش 7")),
                     {QStringLiteral("shield_support"), QStringLiteral("freeze_control")},
                     {QStringLiteral("ice"), QStringLiteral("preservation_path")},
                     {{QStringLiteral("path"), QStringLiteral("preservation")}, {QStringLiteral("combatType"), QStringLiteral("ice")}},
                     QStringLiteral("mock-hsr-2026")),
        QStringLiteral("#66C9FF"),
        QStringLiteral("#F4A7D8"),
        QStringLiteral("preservation_crystal"));
    addProfile({march,
                makeCombat(march,
                           QStringLiteral("shield_support"),
                           {QStringLiteral("freeze_control")},
                           {QStringLiteral("ice")},
                           {QStringLiteral("skill_points")},
                           {QStringLiteral("general"), QStringLiteral("survival")},
                           {QStringLiteral("defense_percent"), QStringLiteral("speed"), QStringLiteral("effect_hit_rate")},
                           localized(QStringLiteral("Defensive support that protects a target and adds control pressure."),
                                     QString::fromUtf8(u8"دعم دفاعي يحمي هدفا ويضيف ضغط تحكم."))),
                {variant(QStringLiteral("honkai_star_rail"),
                         march.characterId,
                         QStringLiteral("honkai_star_rail.march_7th.shield_control"),
                         QStringLiteral("hsr.character_build"),
                         QStringLiteral("shield_support"),
                         QStringLiteral("general"),
                         localized(QStringLiteral("Shield Control Plan"), QString::fromUtf8(u8"خطة الدرع والتحكم")),
                         localized(QStringLiteral("Build defense first, then speed and control reliability."),
                                   QString::fromUtf8(u8"ابنِ الدفاع أولا ثم السرعة وثبات التحكم.")),
                         {equip(QStringLiteral("hsr.light_cone"),
                                QStringLiteral("light_cone"),
                                QStringLiteral("day_one_of_my_new_life"),
                                localized(QStringLiteral("Day One of My New Life")),
                                QStringLiteral("solid"),
                                localized(QStringLiteral("Improves team durability."))),
                          equip(QStringLiteral("hsr.relic_set"),
                                QStringLiteral("relic_set"),
                                QStringLiteral("knight_of_purity_palace"),
                                localized(QStringLiteral("Knight of Purity Palace")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Strengthens shield output.")))},
                         {stat(QStringLiteral("hsr.relic_stats"),
                               QStringLiteral("defense_percent"),
                               localized(QStringLiteral("DEF%")),
                               QStringLiteral("top"),
                               QStringLiteral("shield strength"),
                               localized(QStringLiteral("Directly improves the protection plan."))),
                          stat(QStringLiteral("hsr.relic_stats"),
                               QStringLiteral("speed"),
                               localized(QStringLiteral("Speed")),
                               QStringLiteral("high"),
                               QStringLiteral("refresh shields on time"),
                               localized(QStringLiteral("Lets support turns arrive before pressure spikes.")))},
                         {team(QStringLiteral("hsr.march_survival_core"),
                               localized(QStringLiteral("Survival Core")),
                               {march.characterId, QStringLiteral("flex.carry"), QStringLiteral("flex.buffer"), QStringLiteral("flex.debuffer")},
                               {QStringLiteral("shield_support"), QStringLiteral("carry"), QStringLiteral("buffer")},
                               {QStringLiteral("general"), QStringLiteral("survival")},
                               {QStringLiteral("shielding"), QStringLiteral("freeze_control")},
                               localized(QStringLiteral("Protect the main carry and slow incoming pressure.")))},
                         {upgrade(QStringLiteral("hsr.traces"),
                                  QStringLiteral("skill"),
                                  localized(QStringLiteral("Skill Trace")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("Main shield value."))),
                          upgrade(QStringLiteral("hsr.traces"),
                                  QStringLiteral("talent"),
                                  localized(QStringLiteral("Talent Trace")),
                                  QStringLiteral("medium"),
                                  2,
                                  localized(QStringLiteral("Adds defensive follow-up value.")))},
                         QStringLiteral("mock-hsr-2026"))},
                mockSource(QStringLiteral("mock-hsr-2026"), QStringLiteral("mock.profile.march"))});

    const CharacterIdentity jiyan = withMockAsset(
        makeIdentity(QStringLiteral("wuthering_waves"),
                     QStringLiteral("wuthering_waves.jiyan"),
                     localized(QStringLiteral("Jiyan"), QString::fromUtf8(u8"جيان")),
                     {QStringLiteral("aero_carry"), QStringLiteral("liberation_dps")},
                     {QStringLiteral("aero"), QStringLiteral("broadblade")},
                     {{QStringLiteral("attribute"), QStringLiteral("aero")}, {QStringLiteral("weaponClass"), QStringLiteral("broadblade")}},
                     QStringLiteral("mock-wuwa-2026")),
        QStringLiteral("#55D49A"),
        QStringLiteral("#8EC8FF"),
        QStringLiteral("aero_storm"));
    addProfile({jiyan,
                makeCombat(jiyan,
                           QStringLiteral("aero_carry"),
                           {QStringLiteral("liberation_dps")},
                           {QStringLiteral("aero")},
                           {QStringLiteral("resonance_energy")},
                           {QStringLiteral("tower"), QStringLiteral("bossing")},
                           {QStringLiteral("critical_rate"), QStringLiteral("aero_damage"), QStringLiteral("energy_regen")},
                           localized(QStringLiteral("Aero carry that wants liberation uptime and critical scaling."),
                                     QString::fromUtf8(u8"حامل أيرو يحتاج استمرار التحرير وتدرج الضربات الحرجة."))),
                {variant(QStringLiteral("wuthering_waves"),
                         jiyan.characterId,
                         QStringLiteral("wuthering_waves.jiyan.aero_carry"),
                         QStringLiteral("wuwa.character_build"),
                         QStringLiteral("aero_carry"),
                         QStringLiteral("tower"),
                         localized(QStringLiteral("Aero Carry Plan"), QString::fromUtf8(u8"خطة حامل الأيرو")),
                         localized(QStringLiteral("Build aero damage and crit, then tune energy for liberation uptime."),
                                   QString::fromUtf8(u8"ابنِ ضرر الأيرو والحرج ثم اضبط الطاقة لاستمرار التحرير.")),
                         {equip(QStringLiteral("wuwa.weapon"),
                                QStringLiteral("weapon"),
                                QStringLiteral("autumntrace"),
                                localized(QStringLiteral("Autumntrace")),
                                QStringLiteral("solid"),
                                localized(QStringLiteral("Reliable carry weapon path."))),
                          equip(QStringLiteral("wuwa.echo_set"),
                                QStringLiteral("echo_set"),
                                QStringLiteral("sierra_gale"),
                                localized(QStringLiteral("Sierra Gale")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Aligns with aero carry scaling.")))},
                         {stat(QStringLiteral("wuwa.echo_stats"),
                               QStringLiteral("critical_rate"),
                               localized(QStringLiteral("CRIT Rate")),
                               QStringLiteral("top"),
                               QStringLiteral("stable burst windows"),
                               localized(QStringLiteral("Keeps liberation damage consistent."))),
                          stat(QStringLiteral("wuwa.echo_stats"),
                               QStringLiteral("aero_damage"),
                               localized(QStringLiteral("Aero DMG")),
                               QStringLiteral("high"),
                               QStringLiteral("main element scaling"),
                               localized(QStringLiteral("Amplifies the primary damage type.")))},
                         {team(QStringLiteral("wuwa.jiyan_aero_core"),
                               localized(QStringLiteral("Aero Carry Core")),
                               {jiyan.characterId, QStringLiteral("flex.aero_support"), QStringLiteral("flex.sustain")},
                               {QStringLiteral("aero_carry"), QStringLiteral("buffer"), QStringLiteral("sustain")},
                               {QStringLiteral("tower")},
                               {QStringLiteral("aero_damage"), QStringLiteral("liberation_window")},
                               localized(QStringLiteral("Stack buffs into the liberation window and protect field time.")))},
                         {upgrade(QStringLiteral("wuwa.forte"),
                                  QStringLiteral("resonance_liberation"),
                                  localized(QStringLiteral("Resonance Liberation")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("Primary damage window."))),
                          upgrade(QStringLiteral("wuwa.forte"),
                                  QStringLiteral("forte_circuit"),
                                  localized(QStringLiteral("Forte Circuit")),
                                  QStringLiteral("high"),
                                  2,
                                  localized(QStringLiteral("Supports carry flow.")))},
                         QStringLiteral("mock-wuwa-2026"))},
                mockSource(QStringLiteral("mock-wuwa-2026"), QStringLiteral("mock.profile.jiyan"))});

    const CharacterIdentity verina = withMockAsset(
        makeIdentity(QStringLiteral("wuthering_waves"),
                     QStringLiteral("wuthering_waves.verina"),
                     localized(QStringLiteral("Verina"), QString::fromUtf8(u8"فيرينا")),
                     {QStringLiteral("sustain_buffer"), QStringLiteral("healer")},
                     {QStringLiteral("spectro"), QStringLiteral("rectifier")},
                     {{QStringLiteral("attribute"), QStringLiteral("spectro")}, {QStringLiteral("weaponClass"), QStringLiteral("rectifier")}},
                     QStringLiteral("mock-wuwa-2026")),
        QStringLiteral("#7FE38D"),
        QStringLiteral("#F0DA6C"),
        QStringLiteral("sustain_bloom"));
    addProfile({verina,
                makeCombat(verina,
                           QStringLiteral("sustain_buffer"),
                           {QStringLiteral("healer")},
                           {QStringLiteral("spectro")},
                           {QStringLiteral("resonance_energy")},
                           {QStringLiteral("tower"), QStringLiteral("general")},
                           {QStringLiteral("energy_regen"), QStringLiteral("healing_bonus"), QStringLiteral("attack_percent")},
                           localized(QStringLiteral("Sustain support that turns short field time into healing and buffs."),
                                     QString::fromUtf8(u8"دعم استمرارية يحول وقت الميدان القصير إلى علاج وتقوية."))),
                {variant(QStringLiteral("wuthering_waves"),
                         verina.characterId,
                         QStringLiteral("wuthering_waves.verina.sustain_buffer"),
                         QStringLiteral("wuwa.character_build"),
                         QStringLiteral("sustain_buffer"),
                         QStringLiteral("general"),
                         localized(QStringLiteral("Sustain Buffer Plan"), QString::fromUtf8(u8"خطة الدعم المستمر")),
                         localized(QStringLiteral("Build energy and healing reliability before secondary damage."),
                                   QString::fromUtf8(u8"ابنِ الطاقة وثبات العلاج قبل الضرر الثانوي.")),
                         {equip(QStringLiteral("wuwa.weapon"),
                                QStringLiteral("weapon"),
                                QStringLiteral("variation"),
                                localized(QStringLiteral("Variation")),
                                QStringLiteral("accessible"),
                                localized(QStringLiteral("Improves support energy flow."))),
                          equip(QStringLiteral("wuwa.echo_set"),
                                QStringLiteral("echo_set"),
                                QStringLiteral("rejuvenating_glow"),
                                localized(QStringLiteral("Rejuvenating Glow")),
                                QStringLiteral("core"),
                                localized(QStringLiteral("Converts healing into team value.")))},
                         {stat(QStringLiteral("wuwa.echo_stats"),
                               QStringLiteral("energy_regen"),
                               localized(QStringLiteral("Energy Regen")),
                               QStringLiteral("top"),
                               QStringLiteral("consistent support loop"),
                               localized(QStringLiteral("Keeps support windows available."))),
                          stat(QStringLiteral("wuwa.echo_stats"),
                               QStringLiteral("healing_bonus"),
                               localized(QStringLiteral("Healing Bonus")),
                               QStringLiteral("high"),
                               QStringLiteral("safe sustain"),
                               localized(QStringLiteral("Raises recovery margin.")))},
                         {team(QStringLiteral("wuwa.verina_universal_core"),
                               localized(QStringLiteral("Universal Sustain Core")),
                               {verina.characterId, QStringLiteral("flex.carry"), QStringLiteral("flex.sub_dps")},
                               {QStringLiteral("sustain_buffer"), QStringLiteral("carry"), QStringLiteral("sub_dps")},
                               {QStringLiteral("tower"), QStringLiteral("general")},
                               {QStringLiteral("healing"), QStringLiteral("team_buff")},
                               localized(QStringLiteral("Cycle quickly, refresh buffs, and leave field time for the carry.")))},
                         {upgrade(QStringLiteral("wuwa.forte"),
                                  QStringLiteral("resonance_liberation"),
                                  localized(QStringLiteral("Resonance Liberation")),
                                  QStringLiteral("top"),
                                  1,
                                  localized(QStringLiteral("High-value sustain window."))),
                          upgrade(QStringLiteral("wuwa.forte"),
                                  QStringLiteral("inherent_skill"),
                                  localized(QStringLiteral("Inherent Skills")),
                                  QStringLiteral("high"),
                                  2,
                                  localized(QStringLiteral("Improves support reliability.")))},
                         QStringLiteral("mock-wuwa-2026"))},
                mockSource(QStringLiteral("mock-wuwa-2026"), QStringLiteral("mock.profile.verina"))});
}

void MockCharacterIntelligenceProvider::addProfile(const CharacterBuildProfile &profile)
{
    m_profilesByCharacterId.insert(profile.identity.characterId, profile);
    auto characters = m_charactersByGameId.value(profile.identity.gameId);
    characters.append(profile.identity);
    m_charactersByGameId.insert(profile.identity.gameId, characters);
}

QString MockCharacterIntelligenceProvider::newRequestId(const QString &operation)
{
    return QStringLiteral("mock_ci_%1_%2").arg(operation, QUuid::createUuid().toString(QUuid::WithoutBraces));
}

} // namespace CharacterIntelligence
