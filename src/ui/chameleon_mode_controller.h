#pragma once

#include <QObject>

#include "core/session_state.h"
#include "ui/chameleon_theme_registry.h"

class QTimer;

class ChameleonModeController final : public QObject
{
    Q_OBJECT

public:
    explicit ChameleonModeController(QObject *parent = nullptr);

    bool initialize(const QString &registryPath, QString *errorMessage = nullptr);
    const ChameleonThemePack &activePack() const;
    void updateRuntimeStatus(const RuntimeStatusSnapshot &snapshot);

signals:
    void activePackChanged(const ChameleonThemePack &pack);

private:
    const ChameleonThemePack &resolvedPackForSnapshot(const RuntimeStatusSnapshot &snapshot) const;
    int switchDelayFor(const RuntimeStatusSnapshot &snapshot, const ChameleonThemePack &pack) const;
    void setActivePack(const ChameleonThemePack &pack);
    void clearPendingPack();

    ChameleonThemeRegistry m_registry;
    ChameleonThemePack m_fallbackPack;
    ChameleonThemePack m_activePack;
    ChameleonThemePack m_pendingPack;
    QString m_latchedGameId;
    bool m_hasActivePack = false;
    bool m_hasPendingPack = false;
    QTimer *m_switchTimer = nullptr;
};
