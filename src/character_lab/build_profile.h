#pragma once

#include "character_lab/character_lab_types.h"

#include <QJsonObject>

namespace CharacterLab
{

BuildProfile buildProfileFromJson(const QJsonObject &object,
                                  const QString &fallbackSourceType = QString(),
                                  const QString &fallbackLastUpdated = QString(),
                                  QStringList *errors = nullptr);
TeamTemplate teamTemplateFromJson(const QJsonObject &object, QStringList *errors = nullptr);
FarmingPlan farmingPlanFromBuild(const BuildProfile &build);

} // namespace CharacterLab
