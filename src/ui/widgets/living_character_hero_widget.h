#pragma once

#include "character_intelligence/character_asset_resolver.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QTimer>
#include <QWidget>

struct LivingCharacterHeroModel
{
    QString characterName;
    QString gameName;
    QStringList badges;
    CharacterIntelligence::ResolvedCharacterAssetDescriptor asset;
    double buildHealthScore = -1.0;
    double combatReadinessScore = -1.0;
    double teamCompatibilityScore = -1.0;
    double confidence = 0.0;
    QString mainIssue;
    QString nextUpgrade;
    QString previewTypeId = QStringLiteral("generic_preview");
    QString visualStateId = QStringLiteral("generic_preview");
    QString dataVersion;
    QString sourceLabel;
};

// Lightweight Qt Widgets scene for the Character Lab hero. This intentionally
// avoids QML, network loading, and high-frequency rendering.
class LivingCharacterHeroWidget final : public QWidget
{
public:
    explicit LivingCharacterHeroWidget(QWidget *parent = nullptr);

    void setModel(const LivingCharacterHeroModel &model);
    LivingCharacterHeroModel model() const;

    void setLowMotionMode(bool enabled);
    bool lowMotionMode() const;
    bool animationActiveForTest() const;
    void advanceForTest(qint64 elapsedMs);

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void startAnimationIfNeeded();
    void stopAnimation();
    void onAnimationTick();

    QTimer m_timer;
    QElapsedTimer m_clock;
    LivingCharacterHeroModel m_model;
    bool m_lowMotionMode = false;
    qreal m_phase = 0.0;
    QString m_loadedPixmapPath;
    QPixmap m_loadedPixmap;
};
