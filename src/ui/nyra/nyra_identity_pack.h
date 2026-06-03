#pragma once

#include <QColor>
#include <QString>

struct NyraIdentityPack
{
    QColor primaryColor;
    QColor secondaryColor;
    QColor glowColor;
    QColor accentColor;
    qreal motionIntensity = 1.0;
    QString mood;
    bool haloAccessory = true;
    bool ribbonAccessory = false;
    bool crestAccessory = false;

    static NyraIdentityPack defaultPack();
    static NyraIdentityPack musicPack();
    static NyraIdentityPack gamePack();
    static NyraIdentityPack questHelpPack();
    static NyraIdentityPack errorPack();
};

