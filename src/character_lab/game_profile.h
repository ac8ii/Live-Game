#pragma once

#include "character_lab/character_lab_types.h"

#include <QJsonObject>

namespace CharacterLab
{

GameProfile gameProfileFromJson(const QJsonObject &object, QStringList *errors = nullptr);
QJsonObject gameProfileToJson(const GameProfile &profile);

} // namespace CharacterLab
