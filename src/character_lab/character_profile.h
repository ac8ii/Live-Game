#pragma once

#include "character_lab/character_lab_types.h"

#include <QJsonObject>

namespace CharacterLab
{

CharacterProfile characterProfileFromJson(const QJsonObject &object, QStringList *errors = nullptr);
EquipmentItem equipmentItemFromJson(const QJsonObject &object, QStringList *errors = nullptr);
GearSet gearSetFromJson(const QJsonObject &object, QStringList *errors = nullptr);

} // namespace CharacterLab
