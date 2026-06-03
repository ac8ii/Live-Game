#include "ui/chameleon_mode_controller.h"

#include "core/logging.h"

#include <QTimer>

namespace
{

constexpr int kSupportedSwitchDelayMs = 900;
constexpr int kRecentContextSwitchDelayMs = 1300;
constexpr int kFallbackSwitchDelayMs = 2600;

}

ChameleonModeController::ChameleonModeController(QObject *parent)
    : QObject(parent)
    , m_fallbackPack(ChameleonThemeRegistry::builtInDefaultPack())
    , m_activePack(m_fallbackPack)
{
    m_switchTimer = new QTimer(this);
    m_switchTimer->setSingleShot(true);
    connect(m_switchTimer, &QTimer::timeout, this, [this]() {
        if (!m_hasPendingPack)
        {
            return;
        }

        setActivePack(m_pendingPack);
        clearPendingPack();
    });
}

bool ChameleonModeController::initialize(const QString &registryPath, QString *errorMessage)
{
    const bool loaded = m_registry.loadFromFile(registryPath, errorMessage);
    const ChameleonThemePack *defaultPack = m_registry.defaultPack();
    m_activePack = defaultPack != nullptr ? *defaultPack : m_fallbackPack;
    m_hasActivePack = true;
    clearPendingPack();
    return loaded;
}

const ChameleonThemePack &ChameleonModeController::activePack() const
{
    return m_hasActivePack ? m_activePack : m_fallbackPack;
}

void ChameleonModeController::updateRuntimeStatus(const RuntimeStatusSnapshot &snapshot)
{
    if (!m_hasActivePack)
    {
        m_activePack = m_fallbackPack;
        m_hasActivePack = true;
    }

    const QString detectedGameId = snapshot.activeGameId.trimmed();
    const QString activePackBefore = m_hasActivePack ? m_activePack.packId : QString();
    if (detectedGameId.isEmpty())
    {
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("controller_update detectedGameId='' latchedGameId='%1' activePackBefore='%2' action='ignore_empty'")
                     .arg(m_latchedGameId, activePackBefore));
        clearPendingPack();
        return;
    }

    const ChameleonThemePack &desiredPack = resolvedPackForSnapshot(snapshot);
    const bool sameLatchedGame = detectedGameId.compare(m_latchedGameId, Qt::CaseInsensitive) == 0;
    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("controller_update detectedGameId='%1' latchedGameId='%2' activePackBefore='%3' desiredPack='%4'")
                 .arg(detectedGameId,
                      m_latchedGameId,
                      activePackBefore,
                      desiredPack.packId));
    if (sameLatchedGame)
    {
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("controller_update detectedGameId='%1' action='skip_same_game' activePack='%2'")
                     .arg(detectedGameId, activePackBefore));
        clearPendingPack();
        return;
    }

    m_latchedGameId = detectedGameId;
    clearPendingPack();
    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("controller_update detectedGameId='%1' action='set_active_pack' desiredPack='%2'")
                 .arg(detectedGameId, desiredPack.packId));
    setActivePack(desiredPack);
}

const ChameleonThemePack &ChameleonModeController::resolvedPackForSnapshot(const RuntimeStatusSnapshot &snapshot) const
{
    if (snapshot.activeContentType == RuntimeContentType::Game)
    {
        if (const ChameleonThemePack *pack = m_registry.packForGameId(snapshot.activeGameId))
        {
            return *pack;
        }
    }

    if (const ChameleonThemePack *defaultPack = m_registry.defaultPack())
    {
        return *defaultPack;
    }

    return m_fallbackPack;
}

int ChameleonModeController::switchDelayFor(const RuntimeStatusSnapshot &snapshot, const ChameleonThemePack &pack) const
{
    if (pack.isDefaultPack)
    {
        return kFallbackSwitchDelayMs;
    }

    return snapshot.contextRecentlyChanged ? kRecentContextSwitchDelayMs : kSupportedSwitchDelayMs;
}

void ChameleonModeController::setActivePack(const ChameleonThemePack &pack)
{
    if (m_hasActivePack && m_activePack.packId == pack.packId)
    {
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("set_active_pack requested='%1' current='%2' emit='skip_same_pack'")
                     .arg(pack.packId, m_activePack.packId));
        return;
    }

    const QString previousPackId = m_hasActivePack ? m_activePack.packId : QString();
    m_activePack = pack;
    m_hasActivePack = true;
    logDebug(QStringLiteral("ChameleonTrace"),
             QStringLiteral("set_active_pack requested='%1' previous='%2' emit='activePackChanged'")
                 .arg(m_activePack.packId, previousPackId));
    emit activePackChanged(m_activePack);
}

void ChameleonModeController::clearPendingPack()
{
    m_switchTimer->stop();
    m_pendingPack = ChameleonThemePack{};
    m_hasPendingPack = false;
}
