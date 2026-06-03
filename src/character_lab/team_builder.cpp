#include "character_lab/team_builder.h"

namespace CharacterLab
{

TeamBuilder::TeamBuilder(const CharacterCatalog *catalog)
    : m_catalog(catalog)
{
}

void TeamBuilder::setCatalog(const CharacterCatalog *catalog)
{
    m_catalog = catalog;
}

QVector<TeamTemplate> TeamBuilder::teamsForBuild(const BuildProfile &build) const
{
    QVector<TeamTemplate> teams;
    if (m_catalog == nullptr)
    {
        return teams;
    }
    for (const QString &teamId : build.teamTemplateIds)
    {
        const TeamTemplate *team = m_catalog->team(build.gameId, teamId);
        if (team != nullptr)
        {
            teams.append(*team);
        }
    }
    return teams;
}

} // namespace CharacterLab
