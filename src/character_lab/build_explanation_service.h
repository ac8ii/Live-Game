#pragma once

#include "character_lab/character_catalog.h"
#include "character_lab/character_lab_types.h"

namespace CharacterLab
{

class BuildExplanationService
{
public:
    explicit BuildExplanationService(const CharacterCatalog *catalog = nullptr);

    void setCatalog(const CharacterCatalog *catalog);
    QString explainArabic(const RecommendationResult &result) const;
    QStringList validateKnownReferences(const RecommendationResult &result, const QString &explanation) const;

private:
    QStringList displayNamesForIds(const QString &gameId, const QStringList &equipmentIds, const QStringList &gearSetIds, const QStringList &teamIds) const;

    const CharacterCatalog *m_catalog = nullptr;
};

} // namespace CharacterLab
