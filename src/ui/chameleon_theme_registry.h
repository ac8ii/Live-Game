#pragma once

#include <QColor>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

struct ChameleonAccentPalette
{
    QColor primary;
    QColor secondary;
    QColor highlight;
    QColor rim;
    QColor plaqueStart;
    QColor plaqueEnd;
    QColor textPrimary;
    QColor textSecondary;
    QColor mist;
};

struct ChameleonAmbientGlow
{
    QColor halo;
    QColor aura;
    QColor bloom;
};

struct ChameleonAnimationPreset
{
    QString id;
    int loopDurationMs = 7600;
    qreal swayAmplitude = 1.0;
    qreal liftAmplitude = 1.0;
    qreal glowPulseAmplitude = 1.0;
    qreal moteOrbitAmplitude = 1.0;
};

struct ChameleonPerformancePolicy
{
    int frameIntervalMs = 96;
    int reducedFrameIntervalMs = 160;
    qreal reducedMotionScale = 0.55;
    bool allowStaticWhenConstrained = true;
};

struct ChameleonThemePack
{
    QString packId;
    QString gameId;
    QString canonicalGameTitle;
    QString signatureCharacterName;
    QStringList artworkPaths;
    QString fallbackArtworkPath;
    QStringList idleFramePaths;
    ChameleonAccentPalette accent;
    ChameleonAmbientGlow glow;
    ChameleonAnimationPreset animation;
    ChameleonPerformancePolicy performance;
    QString motifFamily;
    QString titleText;
    QString subtitleText;
    bool isDefaultPack = false;

    bool isValid() const;
    bool matchesGameId(const QString &candidateGameId) const;
    QString resolvedTitleText() const;
    QString resolvedSubtitleText() const;
};
Q_DECLARE_METATYPE(ChameleonThemePack)

class ChameleonThemeRegistry final
{
public:
    bool loadFromFile(const QString &path, QString *errorMessage = nullptr);
    bool isEmpty() const;
    const QVector<ChameleonThemePack> &packs() const;
    const ChameleonThemePack *defaultPack() const;
    const ChameleonThemePack *packForGameId(const QString &gameId) const;

    static ChameleonThemePack builtInDefaultPack();

private:
    QVector<ChameleonThemePack> m_packs;
    QString m_defaultPackId;
};
