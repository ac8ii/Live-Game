#include "character_lab/recommendation_engine.h"

#include <algorithm>

namespace CharacterLab
{

namespace
{
bool hasOverlap(const QStringList &left, const QStringList &right)
{
    for (const QString &value : left)
    {
        if (right.contains(value, Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

bool containsAnyContentMode(const TeamTemplate *team, const QString &contentMode)
{
    return team != nullptr && (contentMode.isEmpty() || team->contentModes.contains(contentMode, Qt::CaseInsensitive));
}
} // namespace

RecommendationEngine::RecommendationEngine(const CharacterCatalog *characterCatalog,
                                           const BuildCatalog *buildCatalog)
    : m_characterCatalog(characterCatalog)
    , m_buildCatalog(buildCatalog)
{
}

void RecommendationEngine::setCatalogs(const CharacterCatalog *characterCatalog, const BuildCatalog *buildCatalog)
{
    m_characterCatalog = characterCatalog;
    m_buildCatalog = buildCatalog;
}

RecommendationResult RecommendationEngine::recommendBuild(const QString &gameId,
                                                          const QString &characterId,
                                                          const RecommendationContext &context) const
{
    RecommendationResult result;
    if (m_characterCatalog == nullptr || m_buildCatalog == nullptr)
    {
        result.errorCode = QStringLiteral("catalog_unavailable");
        result.errorMessage = QStringLiteral("Character Lab catalogs are not loaded.");
        return result;
    }

    const CharacterProfile *character = m_characterCatalog->character(gameId, characterId);
    if (character == nullptr)
    {
        result.errorCode = QStringLiteral("unknown_character");
        result.errorMessage = QStringLiteral("No character profile exists for %1/%2.").arg(gameId, characterId);
        return result;
    }

    QVector<BuildProfile> builds = m_buildCatalog->buildsForCharacter(gameId, characterId);
    if (builds.isEmpty())
    {
        result.errorCode = QStringLiteral("no_build");
        result.errorMessage = QStringLiteral("No build profile exists for %1/%2.").arg(gameId, characterId);
        return result;
    }

    struct Candidate
    {
        BuildProfile build;
        double score = 0.0;
        QStringList reasons;
        QStringList warnings;
    };

    QVector<Candidate> candidates;
    for (const BuildProfile &build : builds)
    {
        Candidate candidate;
        candidate.build = build;
        candidate.score = scoreBuild(build, *character, context, &candidate.reasons, &candidate.warnings);
        candidates.append(candidate);
    }

    std::sort(candidates.begin(), candidates.end(), [](const Candidate &left, const Candidate &right) {
        if (left.score == right.score)
        {
            return left.build.buildId < right.build.buildId;
        }
        return left.score > right.score;
    });

    const Candidate selected = candidates.first();
    result.success = true;
    result.selectedBuild = selected.build;
    result.score = selected.score;
    result.confidence = std::clamp(selected.score / 100.0, 0.10, 0.95);
    result.reasons = selected.reasons;
    result.warnings = selected.warnings + selected.build.warnings;
    result.selectedEquipmentIds = selectEquipment(selected.build, context, &result.reasons);
    result.selectedGearSetIds = selected.build.recommendedGearSetIds;
    result.selectedTeamTemplateIds = selected.build.teamTemplateIds;
    for (int i = 1; i < candidates.size(); ++i)
    {
        result.alternatives.append(candidates.at(i).build);
    }
    if (selected.build.recommendationStatus == QStringLiteral("experimental")
        || selected.build.recommendationStatus == QStringLiteral("needs_review"))
    {
        result.warnings.append(QStringLiteral("This build is %1 and should not be treated as official.")
                                   .arg(selected.build.recommendationStatus));
    }
    return result;
}

double RecommendationEngine::scoreBuild(const BuildProfile &build,
                                        const CharacterProfile &character,
                                        const RecommendationContext &context,
                                        QStringList *reasons,
                                        QStringList *warnings) const
{
    double score = 0.0;

    if (context.desiredRole.isEmpty() || build.role.compare(context.desiredRole, Qt::CaseInsensitive) == 0)
    {
        score += 30.0;
        reasons->append(QStringLiteral("Role fit matches %1.").arg(build.role));
    }
    else if (character.roles.contains(build.role, Qt::CaseInsensitive))
    {
        score += 15.0;
        reasons->append(QStringLiteral("Role is valid for this character, but differs from the requested role."));
    }
    else
    {
        score -= 15.0;
        warnings->append(QStringLiteral("Requested role does not match this build."));
    }

    for (const QString &equipmentId : build.recommendedEquipmentIds)
    {
        const EquipmentItem *item = m_characterCatalog->equipment(build.gameId, equipmentId);
        if (item != nullptr && hasOverlap(item->compatibleTags + item->statTags, character.tags + character.roles))
        {
            score += 12.0;
            reasons->append(QStringLiteral("Equipment synergy found: %1.").arg(item->displayName));
        }
        if (item != nullptr && context.freeToPlayMode && item->premium)
        {
            score -= 8.0;
            warnings->append(QStringLiteral("Premium equipment is deprioritized in F2P mode: %1.").arg(item->displayName));
        }
    }

    for (const QString &gearSetId : build.recommendedGearSetIds)
    {
        const GearSet *set = m_characterCatalog->gearSet(build.gameId, gearSetId);
        if (set != nullptr && hasOverlap(set->compatibleTags, character.tags + character.roles))
        {
            score += 12.0;
            reasons->append(QStringLiteral("Gear set synergy found: %1.").arg(set->displayName));
        }
    }

    if (!build.mainStatPriority.isEmpty())
    {
        score += 10.0;
        reasons->append(QStringLiteral("Main stat priorities are defined."));
    }
    if (!build.subStatPriority.isEmpty())
    {
        score += 8.0;
        reasons->append(QStringLiteral("Sub-stat priorities are defined."));
    }

    bool contentMatched = context.contentMode.isEmpty();
    for (const QString &teamId : build.teamTemplateIds)
    {
        const TeamTemplate *team = m_characterCatalog->team(build.gameId, teamId);
        if (team != nullptr)
        {
            score += 8.0;
            if (containsAnyContentMode(team, context.contentMode))
            {
                contentMatched = true;
                score += 8.0;
            }
            if (hasOverlap(team->synergyTags, character.tags + character.roles))
            {
                score += 6.0;
            }
        }
    }
    if (!contentMatched)
    {
        score -= 8.0;
        warnings->append(QStringLiteral("No team template is marked for the requested content mode."));
    }

    if (!context.ownedEquipmentIds.isEmpty() && hasOverlap(context.ownedEquipmentIds, build.recommendedEquipmentIds + build.alternativeEquipmentIds))
    {
        score += 8.0;
        reasons->append(QStringLiteral("Owned inventory improves this build fit."));
    }
    if (!context.ownedGearSetIds.isEmpty() && hasOverlap(context.ownedGearSetIds, build.recommendedGearSetIds))
    {
        score += 6.0;
        reasons->append(QStringLiteral("Owned gear set improves this build fit."));
    }
    if (context.beginnerMode)
    {
        score -= 4.0;
        warnings->append(QStringLiteral("Beginner mode should verify resource cost before heavy farming."));
    }

    return score;
}

QStringList RecommendationEngine::selectEquipment(const BuildProfile &build,
                                                  const RecommendationContext &context,
                                                  QStringList *reasons) const
{
    QStringList selected = build.recommendedEquipmentIds;
    if (m_characterCatalog == nullptr)
    {
        return selected;
    }

    if (context.freeToPlayMode)
    {
        for (const QString &equipmentId : build.alternativeEquipmentIds)
        {
            const EquipmentItem *item = m_characterCatalog->equipment(build.gameId, equipmentId);
            if (item != nullptr && !item->premium)
            {
                selected.prepend(equipmentId);
                selected.removeDuplicates();
                reasons->append(QStringLiteral("F2P mode selected non-premium equipment alternative: %1.").arg(item->displayName));
                return selected;
            }
        }
    }

    if (!context.ownedEquipmentIds.isEmpty())
    {
        for (const QString &equipmentId : build.recommendedEquipmentIds + build.alternativeEquipmentIds)
        {
            if (context.ownedEquipmentIds.contains(equipmentId))
            {
                selected.prepend(equipmentId);
                selected.removeDuplicates();
                return selected;
            }
        }
    }
    return selected;
}

} // namespace CharacterLab
