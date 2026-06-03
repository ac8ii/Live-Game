#include "ui/nyra/nyra_identity_pack.h"

NyraIdentityPack NyraIdentityPack::defaultPack()
{
    return {
        QColor(QStringLiteral("#78e8ff")),
        QColor(QStringLiteral("#8c6dff")),
        QColor(QStringLiteral("#61d9ff")),
        QColor(QStringLiteral("#f4f8ff")),
        0.80,
        QStringLiteral("Calm"),
        true,
        false,
        false
    };
}

NyraIdentityPack NyraIdentityPack::musicPack()
{
    return {
        QColor(QStringLiteral("#64f1ff")),
        QColor(QStringLiteral("#d66cff")),
        QColor(QStringLiteral("#6eeaff")),
        QColor(QStringLiteral("#ffe7fb")),
        1.18,
        QStringLiteral("Rhythm"),
        true,
        true,
        false
    };
}

NyraIdentityPack NyraIdentityPack::gamePack()
{
    return {
        QColor(QStringLiteral("#7ddcff")),
        QColor(QStringLiteral("#9f7bff")),
        QColor(QStringLiteral("#7ad4ff")),
        QColor(QStringLiteral("#fff1c7")),
        1.00,
        QStringLiteral("Game Focus"),
        true,
        false,
        true
    };
}

NyraIdentityPack NyraIdentityPack::questHelpPack()
{
    return {
        QColor(QStringLiteral("#9ef4ff")),
        QColor(QStringLiteral("#b892ff")),
        QColor(QStringLiteral("#87e8ff")),
        QColor(QStringLiteral("#ffffff")),
        0.92,
        QStringLiteral("Guide"),
        true,
        true,
        true
    };
}

NyraIdentityPack NyraIdentityPack::errorPack()
{
    return {
        QColor(QStringLiteral("#ff8aa0")),
        QColor(QStringLiteral("#ffbf72")),
        QColor(QStringLiteral("#ff788f")),
        QColor(QStringLiteral("#fff0f3")),
        0.70,
        QStringLiteral("Alert"),
        true,
        false,
        true
    };
}

