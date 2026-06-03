#pragma once

#include "character_lab/character_catalog.h"

namespace CharacterLab
{

class TeamBuilder
{
public:
    explicit TeamBuilder(const CharacterCatalog *catalog = nullptr);

    void setCatalog(const CharacterCatalog *catalog);
    QVector<TeamTemplate> teamsForBuild(const BuildProfile &build) const;

private:
    const CharacterCatalog *m_catalog = nullptr;
};

} // namespace CharacterLab
