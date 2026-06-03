#include "visual/visual_region.h"

QString visualTextTypeName(const VisualTextType type)
{
    switch (type)
    {
    case VisualTextType::Dialogue:
        return QStringLiteral("dialogue");
    case VisualTextType::Choice:
        return QStringLiteral("choice");
    case VisualTextType::Quest:
        return QStringLiteral("quest");
    case VisualTextType::Tooltip:
        return QStringLiteral("tooltip");
    case VisualTextType::Menu:
        return QStringLiteral("menu");
    case VisualTextType::Unknown:
        return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

VisualTextType visualTextTypeFromName(const QString &name)
{
    const QString normalized = name.trimmed().toCaseFolded();
    if (normalized == QStringLiteral("dialogue"))
    {
        return VisualTextType::Dialogue;
    }
    if (normalized == QStringLiteral("choice"))
    {
        return VisualTextType::Choice;
    }
    if (normalized == QStringLiteral("quest"))
    {
        return VisualTextType::Quest;
    }
    if (normalized == QStringLiteral("tooltip"))
    {
        return VisualTextType::Tooltip;
    }
    if (normalized == QStringLiteral("menu"))
    {
        return VisualTextType::Menu;
    }
    return VisualTextType::Unknown;
}

