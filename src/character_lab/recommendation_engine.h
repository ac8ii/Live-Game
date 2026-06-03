#pragma once

#include "character_lab/build_catalog.h"
#include "character_lab/character_catalog.h"

namespace CharacterLab
{

class RecommendationEngine
{
public:
    RecommendationEngine(const CharacterCatalog *characterCatalog = nullptr,
                         const BuildCatalog *buildCatalog = nullptr);

    void setCatalogs(const CharacterCatalog *characterCatalog, const BuildCatalog *buildCatalog);

    RecommendationResult recommendBuild(const QString &gameId,
                                        const QString &characterId,
                                        const RecommendationContext &context) const;

private:
    double scoreBuild(const BuildProfile &build,
                      const CharacterProfile &character,
                      const RecommendationContext &context,
                      QStringList *reasons,
                      QStringList *warnings) const;
    QStringList selectEquipment(const BuildProfile &build, const RecommendationContext &context, QStringList *reasons) const;

    const CharacterCatalog *m_characterCatalog = nullptr;
    const BuildCatalog *m_buildCatalog = nullptr;
};

} // namespace CharacterLab
