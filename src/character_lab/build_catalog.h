#pragma once

#include "character_lab/character_catalog.h"
#include "character_lab/character_lab_types.h"

#include <QHash>

namespace CharacterLab
{

class BuildCatalog
{
public:
    CatalogLoadResult loadFromDataRoot(const QString &dataRootPath, const CharacterCatalog &characterCatalog);

    QVector<BuildProfile> buildsForGame(const QString &gameId) const;
    QVector<BuildProfile> buildsForCharacter(const QString &gameId, const QString &characterId) const;
    const BuildProfile *build(const QString &gameId, const QString &buildId) const;

private:
    static QString key(const QString &gameId, const QString &id);

    QHash<QString, BuildProfile> m_builds;
};

} // namespace CharacterLab
