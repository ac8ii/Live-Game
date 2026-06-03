#include "character_lab/build_explanation_service.h"

namespace CharacterLab
{

BuildExplanationService::BuildExplanationService(const CharacterCatalog *catalog)
    : m_catalog(catalog)
{
}

void BuildExplanationService::setCatalog(const CharacterCatalog *catalog)
{
    m_catalog = catalog;
}

QString BuildExplanationService::explainArabic(const RecommendationResult &result) const
{
    if (!result.success || m_catalog == nullptr)
    {
        return QStringLiteral("لا توجد توصية صالحة لشرحها.");
    }

    const CharacterProfile *character = m_catalog->character(result.selectedBuild.gameId, result.selectedBuild.characterId);
    const QString characterName = character != nullptr ? character->displayName : result.selectedBuild.characterId;
    const QStringList names = displayNamesForIds(result.selectedBuild.gameId,
                                                result.selectedEquipmentIds,
                                                result.selectedGearSetIds,
                                                result.selectedTeamTemplateIds);
    const QString equipmentText = names.value(0, QStringLiteral("العتاد المحدد"));
    const QString gearText = names.value(result.selectedEquipmentIds.size(), QStringLiteral("مجموعة العتاد المحددة"));

    QString explanation;
    explanation += QStringLiteral("التوصية لـ %1 هي دور %2 بحالة %3، وليست بيانات رسمية. ")
                       .arg(characterName, result.selectedBuild.role, result.selectedBuild.recommendationStatus);
    explanation += QStringLiteral("تم اختيار %1 مع %2 لأن نقاط البناء تركز على: %3. ")
                       .arg(equipmentText, gearText, result.selectedBuild.mainStatPriority.join(QStringLiteral("، ")));
    if (!result.selectedBuild.subStatPriority.isEmpty())
    {
        explanation += QStringLiteral("الأولوية الفرعية هي: %1. ")
                           .arg(result.selectedBuild.subStatPriority.join(QStringLiteral("، ")));
    }
    if (!result.selectedBuild.explanationKeyPoints.isEmpty())
    {
        explanation += QStringLiteral("سبب الاختيار: %1. ")
                           .arg(result.selectedBuild.explanationKeyPoints.join(QStringLiteral("، ")));
    }
    if (names.size() > result.selectedEquipmentIds.size() + result.selectedGearSetIds.size())
    {
        explanation += QStringLiteral("قالب الفريق المقترح: %1. ")
                           .arg(names.last());
    }
    if (!result.warnings.isEmpty())
    {
        explanation += QStringLiteral("تنبيه: %1.").arg(result.warnings.join(QStringLiteral("، ")));
    }
    return explanation.trimmed();
}

QStringList BuildExplanationService::validateKnownReferences(const RecommendationResult &result, const QString &explanation) const
{
    QStringList errors;
    if (m_catalog == nullptr || !result.success)
    {
        return errors;
    }

    QStringList allowedNames = displayNamesForIds(result.selectedBuild.gameId,
                                                 result.selectedEquipmentIds,
                                                 result.selectedGearSetIds,
                                                 result.selectedTeamTemplateIds);
    const CharacterProfile *character = m_catalog->character(result.selectedBuild.gameId, result.selectedBuild.characterId);
    if (character != nullptr)
    {
        allowedNames.append(character->displayName);
    }

    for (const EquipmentItem &item : m_catalog->equipmentForGame(result.selectedBuild.gameId))
    {
        if (explanation.contains(item.displayName) && !allowedNames.contains(item.displayName))
        {
            errors.append(QStringLiteral("Explanation mentions unselected equipment: %1").arg(item.displayName));
        }
    }
    for (const GearSet &set : m_catalog->gearSetsForGame(result.selectedBuild.gameId))
    {
        if (explanation.contains(set.displayName) && !allowedNames.contains(set.displayName))
        {
            errors.append(QStringLiteral("Explanation mentions unselected gear set: %1").arg(set.displayName));
        }
    }
    for (const TeamTemplate &team : m_catalog->teamsForGame(result.selectedBuild.gameId))
    {
        if (explanation.contains(team.displayName) && !allowedNames.contains(team.displayName))
        {
            errors.append(QStringLiteral("Explanation mentions unselected team: %1").arg(team.displayName));
        }
    }
    return errors;
}

QStringList BuildExplanationService::displayNamesForIds(const QString &gameId,
                                                        const QStringList &equipmentIds,
                                                        const QStringList &gearSetIds,
                                                        const QStringList &teamIds) const
{
    QStringList names;
    if (m_catalog == nullptr)
    {
        return names;
    }
    for (const QString &equipmentId : equipmentIds)
    {
        const EquipmentItem *item = m_catalog->equipment(gameId, equipmentId);
        if (item != nullptr)
        {
            names.append(item->displayName);
        }
    }
    for (const QString &gearSetId : gearSetIds)
    {
        const GearSet *set = m_catalog->gearSet(gameId, gearSetId);
        if (set != nullptr)
        {
            names.append(set->displayName);
        }
    }
    for (const QString &teamId : teamIds)
    {
        const TeamTemplate *team = m_catalog->team(gameId, teamId);
        if (team != nullptr)
        {
            names.append(team->displayName);
        }
    }
    return names;
}

} // namespace CharacterLab
