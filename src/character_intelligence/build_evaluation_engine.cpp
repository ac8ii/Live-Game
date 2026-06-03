#include "character_intelligence/build_evaluation_engine.h"

#include <algorithm>

namespace CharacterIntelligence
{

namespace
{

double clampScore(const double value)
{
    return std::clamp(value, 0.0, 100.0);
}

QString normalized(const QString &value)
{
    return value.trimmed().toCaseFolded();
}

bool containsAny(const QString &value, const QStringList &needles)
{
    const QString folded = normalized(value);
    for (const QString &needle : needles)
    {
        if (folded.contains(normalized(needle)))
        {
            return true;
        }
    }
    return false;
}

bool listContainsAny(const QStringList &values, const QStringList &needles)
{
    for (const QString &value : values)
    {
        if (containsAny(value, needles))
        {
            return true;
        }
    }
    return false;
}

QStringList statIds(const BuildVariant &variant)
{
    QStringList ids;
    for (const StatRecommendation &stat : variant.statPriorities)
    {
        ids.append(stat.statId);
    }
    return ids;
}

QStringList accountOwnedEquipmentIds(const BuildEvaluationInput &input)
{
    QStringList ids;
    if (input.accountSnapshot.has_value())
    {
        ids.append(input.accountSnapshot->ownedEquipmentIds);
    }
    if (input.accountSnapshotDetail.has_value())
    {
        for (const OwnedEquipment &equipment : input.accountSnapshotDetail->ownedEquipment)
        {
            ids.append(equipment.itemId);
            ids.append(equipment.equipmentId);
        }
        for (const OwnedGearPiece &gear : input.accountSnapshotDetail->ownedGear)
        {
            ids.append(gear.itemId);
            ids.append(gear.gearPieceId);
        }
    }
    ids.removeAll(QString());
    ids.removeDuplicates();
    return ids;
}

QStringList accountOwnedCharacterIds(const BuildEvaluationInput &input)
{
    QStringList ids;
    if (input.accountSnapshot.has_value())
    {
        ids.append(input.accountSnapshot->ownedCharacterIds);
    }
    if (input.accountSnapshotDetail.has_value())
    {
        for (const OwnedCharacter &character : input.accountSnapshotDetail->ownedCharacters)
        {
            ids.append(character.characterId);
        }
    }
    ids.removeAll(QString());
    ids.removeDuplicates();
    return ids;
}

std::optional<double> matchStatValue(const QHash<QString, double> &stats, const QStringList &needles)
{
    for (auto it = stats.constBegin(); it != stats.constEnd(); ++it)
    {
        if (containsAny(it.key(), needles))
        {
            return it.value();
        }
    }
    return std::nullopt;
}

std::optional<double> accountStatValue(const BuildEvaluationInput &input, const QStringList &needles)
{
    if (!input.accountSnapshotDetail.has_value())
    {
        return std::nullopt;
    }

    const AccountSnapshot &snapshot = input.accountSnapshotDetail.value();
    const QString characterId = input.profile.identity.characterId;
    for (const CharacterStatBlock &stats : snapshot.statBlocks)
    {
        if (!stats.characterId.trimmed().isEmpty() && stats.characterId != characterId)
        {
            continue;
        }
        const std::optional<double> value = matchStatValue(stats.numericStats, needles);
        if (value.has_value())
        {
            return value;
        }
    }
    for (const OwnedCharacter &character : snapshot.ownedCharacters)
    {
        if (character.characterId != characterId)
        {
            continue;
        }
        const std::optional<double> value = matchStatValue(character.stats.numericStats, needles);
        if (value.has_value())
        {
            return value;
        }
    }
    return std::nullopt;
}

QStringList missingRecommendedTeamMembers(const BuildEvaluationInput &input)
{
    QStringList missing;
    if (!input.accountSnapshotDetail.has_value())
    {
        return missing;
    }

    const QStringList owned = accountOwnedCharacterIds(input);
    for (const TeamRecommendation &team : input.selectedVariant.teams)
    {
        for (const QString &characterId : team.characterIds)
        {
            if (characterId.trimmed().isEmpty() || characterId.startsWith(QStringLiteral("flex.")))
            {
                continue;
            }
            if (!owned.contains(characterId))
            {
                missing.append(characterId);
            }
        }
    }
    missing.removeDuplicates();
    return missing;
}

QStringList combinedRoleTags(const CharacterBuildProfile &profile, const BuildVariant &variant)
{
    QStringList values;
    values.append(profile.identity.roleIds);
    values.append(profile.identity.tagIds);
    values.append(profile.combatProfile.primaryRoleId);
    values.append(profile.combatProfile.secondaryRoleIds);
    values.append(variant.roleId);
    values.append(variant.contentModeId);
    values.append(profile.combatProfile.contentModeIds);
    return values;
}

SourceMetadata engineSource(const SourceMetadata &base, const QString &sourceId, const double confidence)
{
    SourceMetadata source = base;
    source.sourceType = base.sourceType.trimmed().isEmpty() ? QStringLiteral("LOCAL_PREVIEW_ENGINE") : base.sourceType;
    source.sourceId = sourceId;
    source.sourceVersion = QStringLiteral("engine-foundation-v1");
    source.schemaVersion = QStringLiteral("character-intelligence-engine-v1");
    source.syncRevision = QStringLiteral("local-preview");
    source.confidence = confidence;
    return source;
}

QString dataVersion(const SourceMetadata &source)
{
    return QStringLiteral("%1/%2")
        .arg(source.sourceVersion.trimmed().isEmpty() ? QStringLiteral("unknown-source-version") : source.sourceVersion,
             source.patchVersion.trimmed().isEmpty() ? QStringLiteral("unknown-patch") : source.patchVersion);
}

EvaluationMetric metric(const QString &metricId,
                        const QString &categoryId,
                        const LocalizedText &name,
                        const double score,
                        const bool available,
                        const QString &statusId,
                        const LocalizedText &explanation,
                        const SourceMetadata &source)
{
    EvaluationMetric value;
    value.metricId = metricId;
    value.categoryId = categoryId;
    value.displayName = name;
    value.score = available ? clampScore(score) : -1.0;
    value.available = available;
    value.statusId = statusId;
    value.explanation = explanation;
    value.source = source;
    return value;
}

DetectedBuildIssue issue(const QString &issueId,
                         const QString &metricId,
                         const QString &severityId,
                         const LocalizedText &summary,
                         const LocalizedText &recommendation,
                         const double confidence,
                         const SourceMetadata &source)
{
    DetectedBuildIssue value;
    value.issueId = issueId;
    value.metricId = metricId;
    value.severityId = severityId;
    value.summary = summary;
    value.recommendation = recommendation;
    value.confidence = confidence;
    value.source = source;
    return value;
}

BuildStrength strength(const QString &strengthId,
                       const QString &metricId,
                       const LocalizedText &summary,
                       const double confidence,
                       const SourceMetadata &source)
{
    BuildStrength value;
    value.strengthId = strengthId;
    value.metricId = metricId;
    value.summary = summary;
    value.confidence = confidence;
    value.source = source;
    return value;
}

BuildWeakness weakness(const QString &weaknessId,
                       const QString &metricId,
                       const LocalizedText &summary,
                       const double confidence,
                       const SourceMetadata &source)
{
    BuildWeakness value;
    value.weaknessId = weaknessId;
    value.metricId = metricId;
    value.summary = summary;
    value.confidence = confidence;
    value.source = source;
    return value;
}

double averageAvailable(const QVector<EvaluationMetric> &metrics, const QStringList &metricIds, const double fallback)
{
    double total = 0.0;
    int count = 0;
    for (const EvaluationMetric &metric : metrics)
    {
        if (!metric.available || !metricIds.contains(metric.metricId))
        {
            continue;
        }
        total += metric.score;
        ++count;
    }
    return count == 0 ? fallback : clampScore(total / static_cast<double>(count));
}

int priorityWeight(const QString &priorityId)
{
    const QString id = normalized(priorityId);
    if (id.contains(QStringLiteral("top")) || id.contains(QStringLiteral("core")))
    {
        return 4;
    }
    if (id.contains(QStringLiteral("high")))
    {
        return 3;
    }
    if (id.contains(QStringLiteral("medium")))
    {
        return 2;
    }
    if (id.contains(QStringLiteral("low")))
    {
        return 1;
    }
    return 2;
}

double statPriorityScore(const BuildVariant &variant)
{
    if (variant.statPriorities.isEmpty())
    {
        return 42.0;
    }

    double score = 58.0 + std::min(18, static_cast<int>(variant.statPriorities.size()) * 6);
    for (const StatRecommendation &stat : variant.statPriorities)
    {
        score += priorityWeight(stat.priorityId) * 1.75;
    }
    return clampScore(score);
}

} // namespace

BuildEvaluationResult BuildEvaluationEngine::evaluate(const BuildEvaluationInput &input) const
{
    BuildEvaluationResult result;
    result.success = !input.profile.identity.characterId.trimmed().isEmpty()
        && !input.selectedVariant.variantId.trimmed().isEmpty();
    const bool hasAccountData = input.accountSnapshot.has_value() || input.accountSnapshotDetail.has_value();
    result.evaluationScopeId = hasAccountData
        ? QStringLiteral("account_personalized_preview")
        : QStringLiteral("generic_preview");
    result.accountPersonalized = hasAccountData;

    const SourceMetadata baseSource = !input.selectedVariant.source.sourceId.trimmed().isEmpty()
        ? input.selectedVariant.source
        : input.profile.source;
    const double baseConfidence = baseSource.confidence > 0.0 ? baseSource.confidence : input.providerStatus.confidence;
    result.source = engineSource(baseSource, QStringLiteral("local_preview.build_evaluation_engine"), baseConfidence);
    result.dataVersionUsed = dataVersion(result.source);

    if (!result.success)
    {
        result.confidence = 0.0;
        result.detectedIssues.append(issue(QStringLiteral("missing_profile_or_variant"),
                                           QStringLiteral("build_health"),
                                           QStringLiteral("critical"),
                                           localized(QStringLiteral("No character profile or build variant was available for evaluation.")),
                                           localized(QStringLiteral("Load provider build data before requesting analysis.")),
                                           0.0,
                                           result.source));
        return result;
    }

    const QStringList stats = statIds(input.selectedVariant);
    const QStringList roles = combinedRoleTags(input.profile, input.selectedVariant);
    const bool hasStats = !input.selectedVariant.statPriorities.isEmpty();
    const bool hasEquipment = !input.selectedVariant.equipment.isEmpty();
    const bool hasTeams = !input.selectedVariant.teams.isEmpty();
    const bool hasUpgrades = !input.selectedVariant.upgradePriorities.isEmpty();

    const bool critApplicable = listContainsAny(roles, {QStringLiteral("dps"), QStringLiteral("carry"), QStringLiteral("damage")})
        || listContainsAny(stats, {QStringLiteral("crit"), QStringLiteral("critical")});
    const bool hasCrit = listContainsAny(stats, {QStringLiteral("crit"), QStringLiteral("critical")});
    const bool resourceApplicable = !input.profile.combatProfile.resourceTypeIds.isEmpty()
        || listContainsAny(input.profile.combatProfile.scalingStatIds, {QStringLiteral("energy"), QStringLiteral("resource"), QStringLiteral("regen"), QStringLiteral("recharge")})
        || listContainsAny(stats, {QStringLiteral("energy"), QStringLiteral("resource"), QStringLiteral("regen"), QStringLiteral("recharge")});
    const bool hasResourceStat = listContainsAny(stats, {QStringLiteral("energy"), QStringLiteral("resource"), QStringLiteral("regen"), QStringLiteral("recharge")});
    const bool hasSpeed = listContainsAny(stats, {QStringLiteral("speed"), QStringLiteral("spd")});
    const bool hasBreak = listContainsAny(stats, {QStringLiteral("break")});
    const bool hasRotation = listContainsAny(roles, {QStringLiteral("rotation"), QStringLiteral("liberation"), QStringLiteral("burst"), QStringLiteral("quick_swap")})
        || listContainsAny(input.selectedVariant.teams.isEmpty() ? QStringList{} : input.selectedVariant.teams.first().synergyTagIds,
                           {QStringLiteral("rotation"), QStringLiteral("loop"), QStringLiteral("window")});
    const bool hasSurvivability = listContainsAny(roles, {QStringLiteral("shield"), QStringLiteral("sustain"), QStringLiteral("healer"), QStringLiteral("survival"), QStringLiteral("defense")})
        || listContainsAny(stats, {QStringLiteral("hp"), QStringLiteral("defense"), QStringLiteral("healing")});
    const std::optional<double> accountCritRate = accountStatValue(input, {QStringLiteral("crit_rate"), QStringLiteral("critical_rate")});
    const std::optional<double> accountResource = accountStatValue(input, {QStringLiteral("energy_recharge"), QStringLiteral("energy_regen"), QStringLiteral("energy"), QStringLiteral("resource"), QStringLiteral("regen"), QStringLiteral("recharge")});
    const std::optional<double> accountSpeed = accountStatValue(input, {QStringLiteral("speed"), QStringLiteral("spd")});
    const std::optional<double> accountBreak = accountStatValue(input, {QStringLiteral("break_effect"), QStringLiteral("break")});
    const bool accountCritLow = accountCritRate.has_value() && accountCritRate.value() < 50.0;
    const bool accountResourceLow = accountResource.has_value() && accountResource.value() < 120.0;
    const bool accountSpeedLow = accountSpeed.has_value() && accountSpeed.value() < 120.0;
    const bool accountBreakLow = accountBreak.has_value() && accountBreak.value() < 80.0;
    const QStringList missingTeamMembers = missingRecommendedTeamMembers(input);
    const bool accountTeamMissing = !missingTeamMembers.isEmpty();
    const int accountStatIssues = (accountCritLow ? 1 : 0)
        + (accountResourceLow ? 1 : 0)
        + (accountSpeedLow ? 1 : 0)
        + (accountBreakLow ? 1 : 0);

    const double statScore = statPriorityScore(input.selectedVariant) - (accountStatIssues * 8.0);
    result.metrics.append(metric(QStringLiteral("stat_stability"),
                                 QStringLiteral("build"),
                                 localized(QStringLiteral("Stat Stability")),
                                 statScore,
                                 hasStats,
                                 hasStats ? QStringLiteral("available") : QStringLiteral("unknown"),
                                 hasStats
                                     ? localized(QStringLiteral("Stat priorities are available and can drive a deterministic build plan."))
                                     : localized(QStringLiteral("No stat priorities were provided by the content source.")),
                                 result.source));

    if (critApplicable)
    {
        result.metrics.append(metric(QStringLiteral("crit_stability"),
                                     QStringLiteral("stat"),
                                     localized(QStringLiteral("Critical Stability")),
                                     accountCritLow ? 52.0 : (hasCrit ? 82.0 : 45.0),
                                     true,
                                     accountCritLow ? QStringLiteral("attention") : (hasCrit ? QStringLiteral("stable") : QStringLiteral("attention")),
                                     accountCritLow
                                         ? localized(QStringLiteral("Imported account stats show low critical rate for this build priority."))
                                         : (hasCrit
                                         ? localized(QStringLiteral("Critical consistency is represented in the stat priority data."))
                                         : localized(QStringLiteral("The role suggests critical consistency matters, but no critical stat priority was present."))),
                                     result.source));
    }

    result.metrics.append(metric(QStringLiteral("energy_stability"),
                                 QStringLiteral("resource"),
                                 localized(QStringLiteral("Resource / Energy Stability")),
                                 accountResourceLow ? 50.0 : (hasResourceStat ? 82.0 : 48.0),
                                 resourceApplicable,
                                 !resourceApplicable ? QStringLiteral("unknown") : (accountResourceLow ? QStringLiteral("attention") : (hasResourceStat ? QStringLiteral("stable") : QStringLiteral("attention"))),
                                 !resourceApplicable
                                     ? localized(QStringLiteral("The content source does not expose a resource or energy requirement for this character."))
                                     : (accountResourceLow
                                            ? localized(QStringLiteral("Imported account stats show low resource or energy stability for this build."))
                                            : (hasResourceStat
                                            ? localized(QStringLiteral("Resource uptime is represented by the build priorities."))
                                            : localized(QStringLiteral("The combat profile uses a resource, but the build lacks an explicit resource stat priority.")))),
                                 result.source));

    if (hasSpeed)
    {
        result.metrics.append(metric(QStringLiteral("speed_tuning"),
                                     QStringLiteral("timing"),
                                     localized(QStringLiteral("Speed Tuning")),
                                     accountSpeedLow ? 55.0 : 78.0,
                                     true,
                                     accountSpeedLow ? QStringLiteral("attention") : QStringLiteral("available"),
                                     accountSpeedLow
                                         ? localized(QStringLiteral("Imported account stats are below the generic speed tuning threshold."))
                                         : localized(QStringLiteral("The profile exposes a speed or turn-tuning priority.")),
                                     result.source));
    }

    if (hasBreak)
    {
        result.metrics.append(metric(QStringLiteral("break_efficiency"),
                                     QStringLiteral("combat"),
                                     localized(QStringLiteral("Break Efficiency")),
                                     accountBreakLow ? 55.0 : 76.0,
                                     true,
                                     accountBreakLow ? QStringLiteral("attention") : QStringLiteral("available"),
                                     accountBreakLow
                                         ? localized(QStringLiteral("Imported account stats are below the generic break efficiency threshold."))
                                         : localized(QStringLiteral("The profile exposes break-oriented combat value.")),
                                     result.source));
    }

    if (hasRotation)
    {
        result.metrics.append(metric(QStringLiteral("rotation_stability"),
                                     QStringLiteral("combat"),
                                     localized(QStringLiteral("Rotation Stability")),
                                     hasResourceStat || hasTeams ? 80.0 : 62.0,
                                     true,
                                     hasResourceStat || hasTeams ? QStringLiteral("stable") : QStringLiteral("attention"),
                                     localized(QStringLiteral("Rotation stability is inferred from build role, resource, and team data.")),
                                     result.source));
    }

    if (hasSurvivability)
    {
        result.metrics.append(metric(QStringLiteral("survivability"),
                                     QStringLiteral("combat"),
                                     localized(QStringLiteral("Survivability")),
                                     76.0,
                                     true,
                                     QStringLiteral("available"),
                                     localized(QStringLiteral("The profile includes sustain, shield, healing, or defensive build signals.")),
                                     result.source));
    }

    result.metrics.append(metric(QStringLiteral("team_synergy"),
                                 QStringLiteral("team"),
                                 localized(QStringLiteral("Team Compatibility")),
                                 accountTeamMissing ? 58.0 : (hasTeams ? 78.0 : 0.0),
                                 hasTeams,
                                 accountTeamMissing ? QStringLiteral("attention") : (hasTeams ? QStringLiteral("available") : QStringLiteral("unknown")),
                                 accountTeamMissing
                                     ? localized(QStringLiteral("Imported account data is missing one or more recommended team members."))
                                     : (hasTeams
                                     ? localized(QStringLiteral("Team recommendations are available for compatibility planning."))
                                     : localized(QStringLiteral("No team recommendation data was supplied; compatibility is unknown."))),
                                 result.source));

    const QStringList ownedEquipmentIds = accountOwnedEquipmentIds(input);
    const double ownedEquipmentRatio = hasAccountData && !input.selectedVariant.equipment.isEmpty()
        ? static_cast<double>(std::count_if(input.selectedVariant.equipment.cbegin(),
                                           input.selectedVariant.equipment.cend(),
                                           [&ownedEquipmentIds](const EquipmentRecommendation &equipment) {
                                               return ownedEquipmentIds.contains(equipment.itemId);
                                           }))
            / static_cast<double>(input.selectedVariant.equipment.size())
        : -1.0;
    double investmentScore = hasUpgrades ? 72.0 + std::min(12, static_cast<int>(input.selectedVariant.upgradePriorities.size()) * 3) : 48.0;
    if (ownedEquipmentRatio >= 0.0)
    {
        investmentScore += ownedEquipmentRatio * 10.0;
    }
    result.metrics.append(metric(QStringLiteral("investment_value"),
                                 QStringLiteral("upgrade"),
                                 localized(QStringLiteral("Investment Efficiency")),
                                 investmentScore,
                                 hasUpgrades,
                                 hasUpgrades ? QStringLiteral("available") : QStringLiteral("attention"),
                                 hasUpgrades
                                     ? localized(QStringLiteral("Upgrade priorities exist and can be ordered into an investment path."))
                                     : localized(QStringLiteral("No upgrade priorities were supplied by the content source.")),
                                 result.source));

    if (!hasStats)
    {
        result.detectedIssues.append(issue(QStringLiteral("missing_stat_priorities"),
                                           QStringLiteral("stat_stability"),
                                           QStringLiteral("high"),
                                           localized(QStringLiteral("The build has no stat priority data.")),
                                           localized(QStringLiteral("Add reviewed stat recommendations before using this build authoritatively.")),
                                           baseConfidence,
                                           result.source));
    }
    if (critApplicable && !hasCrit)
    {
        result.detectedIssues.append(issue(QStringLiteral("crit_balance_needed"),
                                           QStringLiteral("crit_stability"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("Critical consistency is likely important but not represented.")),
                                           localized(QStringLiteral("Add a critical rate or critical damage priority if the game adapter marks this role as crit-scaling.")),
                                           baseConfidence,
                                           result.source));
    }
    if (accountCritLow)
    {
        result.detectedIssues.append(issue(QStringLiteral("account_low_crit_rate"),
                                           QStringLiteral("crit_stability"),
                                           QStringLiteral("high"),
                                           localized(QStringLiteral("Imported account stats show low critical rate.")),
                                           localized(QStringLiteral("Improve critical rate before investing deeper into damage upgrades.")),
                                           baseConfidence,
                                           result.source));
    }
    if (resourceApplicable && !hasResourceStat)
    {
        result.detectedIssues.append(issue(QStringLiteral("resource_stability_gap"),
                                           QStringLiteral("energy_stability"),
                                           QStringLiteral("high"),
                                           localized(QStringLiteral("Resource stability is underspecified for this combat profile.")),
                                           localized(QStringLiteral("Prioritize a resource, recharge, regeneration, or equivalent adapter metric.")),
                                           baseConfidence,
                                           result.source));
    }
    if (accountResourceLow)
    {
        result.detectedIssues.append(issue(QStringLiteral("account_low_resource_stat"),
                                           QStringLiteral("energy_stability"),
                                           QStringLiteral("high"),
                                           localized(QStringLiteral("Imported account stats show low resource or energy stability.")),
                                           localized(QStringLiteral("Improve the resource, recharge, regeneration, or equivalent adapter stat.")),
                                           baseConfidence,
                                           result.source));
    }
    if (accountSpeedLow)
    {
        result.detectedIssues.append(issue(QStringLiteral("account_low_speed_tuning"),
                                           QStringLiteral("speed_tuning"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("Imported account stats show speed below the generic tuning threshold.")),
                                           localized(QStringLiteral("Improve speed only if this adapter/content mode values turn or action timing.")),
                                           baseConfidence,
                                           result.source));
    }
    if (accountBreakLow)
    {
        result.detectedIssues.append(issue(QStringLiteral("account_low_break_efficiency"),
                                           QStringLiteral("break_efficiency"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("Imported account stats show low break efficiency.")),
                                           localized(QStringLiteral("Improve break-related stats only when the selected build profile supports that metric.")),
                                           baseConfidence,
                                           result.source));
    }
    if (!hasTeams)
    {
        result.detectedIssues.append(issue(QStringLiteral("team_compatibility_unknown"),
                                           QStringLiteral("team_synergy"),
                                           QStringLiteral("info"),
                                           localized(QStringLiteral("Team compatibility is unknown because no team data was supplied.")),
                                           localized(QStringLiteral("Add reviewed team recommendations or use account data when available.")),
                                           baseConfidence,
                                           result.source));
    }
    if (!hasUpgrades)
    {
        result.detectedIssues.append(issue(QStringLiteral("upgrade_path_missing"),
                                           QStringLiteral("investment_value"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("No upgrade path was supplied by the content source.")),
                                           localized(QStringLiteral("Add upgrade priority data before using this result as an investment guide.")),
                                           baseConfidence,
                                           result.source));
    }
    if (hasAccountData && ownedEquipmentRatio == 0.0 && !input.selectedVariant.equipment.isEmpty())
    {
        result.detectedIssues.append(issue(QStringLiteral("recommended_equipment_not_owned"),
                                           QStringLiteral("investment_value"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("None of the recommended equipment appears in the provided account snapshot.")),
                                           localized(QStringLiteral("Prioritize accessible replacements or acquire one recommended equipment item first.")),
                                           baseConfidence,
                                           result.source));
    }
    if (accountTeamMissing)
    {
        result.detectedIssues.append(issue(QStringLiteral("account_missing_team_member"),
                                           QStringLiteral("team_synergy"),
                                           QStringLiteral("medium"),
                                           localized(QStringLiteral("Imported account is missing recommended team members: %1").arg(missingTeamMembers.join(QStringLiteral(", ")))),
                                           localized(QStringLiteral("Use compatible replacements or build the missing support/core member later.")),
                                           baseConfidence,
                                           result.source));
    }

    if (hasEquipment)
    {
        result.strengths.append(strength(QStringLiteral("equipment_plan_available"),
                                         QStringLiteral("build_health"),
                                         localized(QStringLiteral("Recommended equipment is available for the selected variant.")),
                                         baseConfidence,
                                         result.source));
    }
    if (hasStats)
    {
        result.strengths.append(strength(QStringLiteral("stat_plan_available"),
                                         QStringLiteral("stat_stability"),
                                         localized(QStringLiteral("The build has explicit stat priorities.")),
                                         baseConfidence,
                                         result.source));
    }
    if (hasTeams)
    {
        result.strengths.append(strength(QStringLiteral("team_plan_available"),
                                         QStringLiteral("team_synergy"),
                                         localized(QStringLiteral("The build includes team recommendations.")),
                                         baseConfidence,
                                         result.source));
    }
    if (hasSpeed || hasBreak || hasRotation)
    {
        result.strengths.append(strength(QStringLiteral("adapter_metric_variety"),
                                         QStringLiteral("combat_readiness"),
                                         localized(QStringLiteral("The build exposes non-generic combat timing or rotation metrics.")),
                                         baseConfidence,
                                         result.source));
    }

    for (const DetectedBuildIssue &detected : result.detectedIssues)
    {
        result.weaknesses.append(weakness(QStringLiteral("weakness.%1").arg(detected.issueId),
                                          detected.metricId,
                                          detected.summary,
                                          detected.confidence,
                                          detected.source));
    }

    result.statStabilityScore = averageAvailable(result.metrics,
                                                 {QStringLiteral("stat_stability"), QStringLiteral("crit_stability")},
                                                 hasStats ? statScore : 42.0);
    result.resourceStabilityScore = averageAvailable(result.metrics, {QStringLiteral("energy_stability")}, -1.0);
    result.teamCompatibilityScore = averageAvailable(result.metrics, {QStringLiteral("team_synergy")}, -1.0);
    result.investmentEfficiencyScore = averageAvailable(result.metrics, {QStringLiteral("investment_value")}, hasUpgrades ? investmentScore : 48.0);

    result.combatReadinessScore = averageAvailable(result.metrics,
                                                   {QStringLiteral("crit_stability"),
                                                    QStringLiteral("energy_stability"),
                                                    QStringLiteral("speed_tuning"),
                                                    QStringLiteral("break_efficiency"),
                                                    QStringLiteral("rotation_stability"),
                                                    QStringLiteral("survivability")},
                                                   62.0);

    double total = result.statStabilityScore + result.combatReadinessScore + result.investmentEfficiencyScore;
    int count = 3;
    if (result.resourceStabilityScore >= 0.0)
    {
        total += result.resourceStabilityScore;
        ++count;
    }
    if (result.teamCompatibilityScore >= 0.0)
    {
        total += result.teamCompatibilityScore;
        ++count;
    }
    result.buildHealthScore = clampScore(total / static_cast<double>(count));

    double confidence = baseConfidence;
    confidence += hasAccountData ? 0.06 : -0.04;
    confidence += hasStats ? 0.04 : -0.12;
    confidence += hasTeams ? 0.03 : -0.05;
    confidence += hasUpgrades ? 0.03 : -0.08;
    result.confidence = std::clamp(confidence, 0.05, 0.95);
    result.source.confidence = result.confidence;

    return result;
}

} // namespace CharacterIntelligence
