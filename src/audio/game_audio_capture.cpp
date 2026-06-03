#include "audio/game_audio_capture.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include "core/logging.h"

#include <objbase.h>
#include <QtCore/qt_windows.h>

namespace
{

constexpr qint64 kSwitchConfirmationWindowMs = 1200;
constexpr int kRecoveryInitialBackoffMs = 1500;
constexpr int kRecoverySecondBackoffMs = 3000;
constexpr int kRecoverySteadyBackoffMs = 5000;
constexpr int kRecoveryMaximumBackoffMs = 8000;
constexpr auto kStrictUnavailableStatus = "Game audio capture unavailable: no process-bound game audio source";

QString hresultString(const qint64 hr)
{
    return QStringLiteral("HRESULT 0x%1").arg(QString::number(static_cast<qulonglong>(hr), 16));
}

bool processExists(const quint32 processId)
{
    if (processId == 0)
    {
        return false;
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr)
    {
        return false;
    }

    DWORD exitCode = 0;
    const bool running = GetExitCodeProcess(processHandle, &exitCode) != FALSE && exitCode == STILL_ACTIVE;
    CloseHandle(processHandle);
    return running;
}

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString normalizeExecutablePath(const QString &path)
{
    return QDir::toNativeSeparators(path).trimmed().toCaseFolded();
}

QString stateDetailLabel(const QString &detail)
{
    return detail.trimmed().isEmpty() ? QStringLiteral("n/a") : detail.trimmed();
}

QString gameAudioStatusLabel(const GameContextSnapshot &snapshot)
{
    if (!snapshot.activeGameDisplayName.trimmed().isEmpty())
    {
        return snapshot.activeGameDisplayName.trimmed();
    }
    if (!snapshot.targetExecutablePath.trimmed().isEmpty())
    {
        return QFileInfo(snapshot.targetExecutablePath).fileName();
    }
    return QStringLiteral("active game");
}

bool usesTreeSelection(const GameAudioTargetSelection &selection)
{
    return selection.treeRootProcessId != 0 || selection.processId != 0;
}

int recoveryBackoffForAttempt(const int attempt)
{
    if (attempt <= 1)
    {
        return kRecoveryInitialBackoffMs;
    }
    if (attempt == 2)
    {
        return kRecoverySecondBackoffMs;
    }
    return qMin(kRecoveryMaximumBackoffMs, kRecoverySteadyBackoffMs);
}

} // namespace

bool GameAudioCapture::StableTargetKey::isValid() const
{
    return !gameId.trimmed().isEmpty()
        || processId != 0
        || treeRootProcessId != 0
        || !executablePath.trimmed().isEmpty();
}

QString GameAudioCapture::captureStateName(const CaptureState state)
{
    switch (state)
    {
    case CaptureState::Idle:
        return QStringLiteral("idle");
    case CaptureState::Binding:
        return QStringLiteral("binding");
    case CaptureState::Running:
        return QStringLiteral("running");
    case CaptureState::Quiet:
        return QStringLiteral("quiet");
    case CaptureState::Recovering:
        return QStringLiteral("recovering");
    }

    return QStringLiteral("unknown");
}

GameAudioCapture::StableTargetKey GameAudioCapture::buildContextTargetKey(const GameContextSnapshot &snapshot)
{
    StableTargetKey key;
    key.gameId = snapshot.activeGameId.trimmed().toCaseFolded();
    key.processId = snapshot.targetProcessId;
    key.executablePath = normalizeExecutablePath(snapshot.targetExecutablePath);
    return key;
}

GameAudioCapture::StableTargetKey GameAudioCapture::buildSelectionTargetKey(const GameContextSnapshot &snapshot,
                                                                            const GameAudioTargetSelection &selection)
{
    StableTargetKey key = buildContextTargetKey(snapshot);
    if (selection.processId != 0)
    {
        key.processId = selection.processId;
    }
    key.treeRootProcessId = selection.treeRootProcessId != 0
        ? selection.treeRootProcessId
        : key.processId;
    if (!selection.executablePath.trimmed().isEmpty())
    {
        key.executablePath = normalizeExecutablePath(selection.executablePath);
    }
    return key;
}

bool GameAudioCapture::sameStableTarget(const StableTargetKey &left, const StableTargetKey &right)
{
    return left.gameId == right.gameId
        && left.processId == right.processId
        && left.treeRootProcessId == right.treeRootProcessId
        && left.executablePath == right.executablePath;
}

GameAudioCapture::GameAudioCapture(QObject *parent)
    : QObject(parent)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setTimerType(Qt::PreciseTimer);
    connect(m_pollTimer, &QTimer::timeout, this, &GameAudioCapture::pollProcessLoopback);

    m_healthTimer = new QTimer(this);
    m_healthTimer->setInterval(1000);
    connect(m_healthTimer, &QTimer::timeout, this, &GameAudioCapture::checkHealth);

    m_recoveryTimer = new QTimer(this);
    m_recoveryTimer->setSingleShot(true);
    connect(m_recoveryTimer, &QTimer::timeout, this, &GameAudioCapture::restartAfterRecovery);

    m_switchTimer = new QTimer(this);
    m_switchTimer->setSingleShot(true);
    connect(m_switchTimer, &QTimer::timeout, this, &GameAudioCapture::evaluatePendingSwitch);
}

GameAudioCapture::~GameAudioCapture()
{
    stop();
}

void GameAudioCapture::start()
{
    if (m_shouldRun)
    {
        return;
    }

    m_shouldRun = true;
    m_waitingForTarget = false;
    m_recoveryScheduled = false;
    m_captureState = CaptureState::Binding;
    emit statusChanged(ServiceState::Starting, QStringLiteral("Initializing game-only audio capture"));

    if (!m_comInitialized)
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE)
        {
            m_comInitialized = SUCCEEDED(hr);
        }
        else
        {
            m_shouldRun = false;
            m_captureState = CaptureState::Idle;
            emit statusChanged(ServiceState::Error, QStringLiteral("Game audio COM initialization failed"));
            emit errorOccurred(QStringLiteral("GAME_AUDIO_BIND_FAILED reason=com_init_failed hresult=%1 fallback=0").arg(hresultString(hr)));
            return;
        }
    }

    QString trackerError;
    m_sessionTrackerStarted = m_sessionTracker.start(&trackerError);
    if (!m_sessionTrackerStarted && !trackerError.trimmed().isEmpty())
    {
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("GAME_AUDIO_BIND_FAILED reason=session_tracker_start detail=%1 fallback=0")
                       .arg(trackerError));
    }

    m_healthTimer->start();
    bindCurrentTarget(QStringLiteral("startup"), false);
}

void GameAudioCapture::stop()
{
    const bool wasActive = m_shouldRun
        || m_recoveryScheduled
        || m_waitingForTarget
        || m_sessionTrackerStarted
        || m_processLoopback.isActive()
        || m_captureState != CaptureState::Idle;
    if (!wasActive)
    {
        return;
    }

    if (m_recoveryScheduled)
    {
        abortRecovery(QStringLiteral("session_stopped"));
    }
    clearPendingSwitch(QStringLiteral("session_stopped"));

    m_shouldRun = false;
    m_waitingForTarget = false;

    if (m_healthTimer != nullptr)
    {
        m_healthTimer->stop();
    }
    if (m_pollTimer != nullptr)
    {
        m_pollTimer->stop();
    }

    stopActiveBackend();
    if (m_sessionTrackerStarted)
    {
        m_sessionTracker.stop();
        m_sessionTrackerStarted = false;
    }

    if (m_comInitialized)
    {
        CoUninitialize();
        m_comInitialized = false;
    }

    if (usesTreeSelection(m_currentSelection))
    {
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_CAPTURE_STOPPED pid=%1 tree_root=%2 process_tree_mode=1 fallback=0")
                    .arg(QString::number(m_currentSelection.processId),
                         QString::number(m_currentSelection.treeRootProcessId)));
    }

    m_captureState = CaptureState::Idle;
    m_currentSelection = GameAudioTargetSelection{};
    m_currentTargetKey = StableTargetKey{};
    m_lastRecoveryTargetKey = StableTargetKey{};
    m_lastHardFailureClass.clear();
    m_pendingRecoveryReason.clear();
    m_consecutiveHardFailures = 0;
    m_nextRecoveryBackoffMs = kRecoveryInitialBackoffMs;
    emit statusChanged(ServiceState::Stopped, QStringLiteral("Game audio capture stopped"));
}

void GameAudioCapture::setTargetContext(const GameContextSnapshot &snapshot)
{
    const bool changed = snapshot.activeGameId != m_targetContext.activeGameId
        || snapshot.targetProcessId != m_targetContext.targetProcessId
        || snapshot.targetExecutablePath != m_targetContext.targetExecutablePath
        || snapshot.targetWindowHandle != m_targetContext.targetWindowHandle
        || snapshot.contextSource != m_targetContext.contextSource;
    m_targetContext = snapshot;
    if (!m_shouldRun || !changed)
    {
        return;
    }

    bindCurrentTarget(QStringLiteral("context_changed"), false);
}

void GameAudioCapture::pollProcessLoopback()
{
    if (!m_shouldRun || !m_processLoopback.isActive())
    {
        return;
    }

    const ProcessLoopbackCapture::PollResult pollResult = m_processLoopback.poll();
    for (const AudioChunk &chunk : pollResult.chunks)
    {
        emit audioChunkReady(chunk);
    }

    switch (pollResult.classification)
    {
    case ProcessLoopbackCapture::PollClassification::Active:
        if (pollResult.quietRecovered || m_captureState == CaptureState::Quiet)
        {
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_TARGET_QUIET_RECOVERED pid=%1 tree_root=%2 exe=%3 state=%4 fallback=0 detail=%5")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             m_currentSelection.executablePath,
                             captureStateName(m_captureState),
                             stateDetailLabel(pollResult.detail)));
        }
        m_captureState = CaptureState::Running;
        return;

    case ProcessLoopbackCapture::PollClassification::Quiet:
    {
        if (pollResult.quietEntered)
        {
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_TARGET_QUIET pid=%1 tree_root=%2 exe=%3 state=%4 fallback=0 detail=%5")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             m_currentSelection.executablePath,
                             captureStateName(m_captureState),
                             stateDetailLabel(pollResult.detail)));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_QUIET_TARGET pid=%1 tree_root=%2 state=%3 detail=%4")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                            captureStateName(m_captureState),
                            stateDetailLabel(pollResult.detail)));
        }
        m_captureState = CaptureState::Quiet;
        return;
    }

    case ProcessLoopbackCapture::PollClassification::TargetGone:
        scheduleRecovery(pollResult.detail, QStringLiteral("target_gone"));
        return;

    case ProcessLoopbackCapture::PollClassification::Unsupported:
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("GAME_AUDIO_HARD_FAILURE pid=%1 tree_root=%2 exe=%3 state=%4 classification=unsupported fallback=0 hresult=%5 detail=%6")
                       .arg(QString::number(m_currentSelection.processId),
                            QString::number(m_currentSelection.treeRootProcessId),
                            m_currentSelection.executablePath,
                            captureStateName(m_captureState),
                            pollResult.hresult != 0 ? hresultString(pollResult.hresult) : QStringLiteral("n/a"),
                            stateDetailLabel(pollResult.detail)));
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_TRANSIENT_CHURN pid=%1 tree_root=%2 state=%3 detail=%4")
                    .arg(QString::number(m_currentSelection.processId),
                         QString::number(m_currentSelection.treeRootProcessId),
                         captureStateName(m_captureState),
                         QStringLiteral("unsupported poll classification is not a normal runtime fallback path")));
        scheduleRecovery(pollResult.detail, QStringLiteral("unsupported_poll"));
        return;

    case ProcessLoopbackCapture::PollClassification::HardFailure:
        scheduleRecovery(pollResult.detail, QStringLiteral("poll_failure"));
        return;
    }
}

void GameAudioCapture::checkHealth()
{
    if (!m_shouldRun)
    {
        return;
    }

    for (const GameAudioSessionEvent &event : m_sessionTracker.takeEvents())
    {
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("%1 pid=%2 exe=%3 detail=%4")
                       .arg(event.marker,
                            QString::number(event.processId),
                            event.executablePath,
                            event.detail));
        if (event.processId != 0
            && (event.processId == m_currentSelection.processId
                || event.processId == m_currentSelection.treeRootProcessId))
        {
            scheduleRecovery(QStringLiteral("Game audio session disconnected: %1").arg(event.detail),
                             QStringLiteral("session_disconnect"));
        }
    }

    if (m_sessionTracker.takeDeviceRefreshRequested())
    {
        QString refreshError;
        m_sessionTrackerStarted = m_sessionTracker.refresh(&refreshError);
        scheduleRecovery(QStringLiteral("Audio device topology changed: %1").arg(refreshError),
                         QStringLiteral("device_refresh"));
        return;
    }

    if (m_waitingForTarget && !m_recoveryScheduled)
    {
        QString refreshError;
        if (m_sessionTrackerStarted)
        {
            m_sessionTrackerStarted = m_sessionTracker.refresh(&refreshError);
        }
        bindCurrentTarget(QStringLiteral("waiting_retry"), false);
        return;
    }

    if (m_processLoopback.isActive()
        && m_currentSelection.treeRootProcessId != 0
        && !processExists(m_currentSelection.treeRootProcessId))
    {
        scheduleRecovery(QStringLiteral("Target game process tree exited"), QStringLiteral("target_gone"));
    }
}

void GameAudioCapture::restartAfterRecovery()
{
    if (!m_shouldRun)
    {
        abortRecovery(QStringLiteral("session_stopped"));
        return;
    }

    m_recoveryScheduled = false;
    m_captureState = CaptureState::Recovering;
    m_lastRecoveryAtMs = currentWallClockMs();
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_RECOVERY_RETRY pid=%1 tree_root=%2 state=%3 reason=%4 attempt=%5")
                .arg(QString::number(m_currentSelection.processId),
                     QString::number(m_currentSelection.treeRootProcessId),
                     captureStateName(m_captureState),
                     stateDetailLabel(m_pendingRecoveryReason),
                     QString::number(m_consecutiveHardFailures)));
    bindCurrentTarget(QStringLiteral("recovery"), true);
}

void GameAudioCapture::evaluatePendingSwitch()
{
    if (!m_shouldRun)
    {
        clearPendingSwitch(QStringLiteral("session_stopped"));
        return;
    }

    if (!m_pendingSwitch.active)
    {
        return;
    }

    bindCurrentTarget(QStringLiteral("switch_confirmation"), false);
}

void GameAudioCapture::bindCurrentTarget(const QString &reason, const bool recoveryAttempt)
{
    if (!m_shouldRun)
    {
        return;
    }

    const bool healthyCapture = hasHealthyCapture();
    const StableTargetKey requestedKey = buildContextTargetKey(m_targetContext);
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_REBIND_REQUEST reason=%1 previous_pid=%2 previous_tree_root=%3 requested_pid=%4 requested_exe=%5 state=%6 fallback=%7")
                .arg(reason,
                     QString::number(m_currentTargetKey.processId),
                     QString::number(m_currentTargetKey.treeRootProcessId),
                     QString::number(requestedKey.processId),
                     requestedKey.executablePath,
                     captureStateName(m_captureState),
                     QStringLiteral("0")));

    const bool hasTargetIdentity = requestedKey.isValid();
    if (!hasTargetIdentity)
    {
        if (healthyCapture)
        {
            clearPendingSwitch(QStringLiteral("same_capture_no_target_identity"));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_BIND_REUSED_HEALTHY_CAPTURE pid=%1 tree_root=%2 state=%3 reason=no_target_identity_preserve_current")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_TRANSIENT_CHURN pid=%1 tree_root=%2 state=%3 detail=no_target_identity_preserve_current")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            return;
        }

        if (recoveryAttempt)
        {
            abortRecovery(QStringLiteral("no_target_identity"));
        }
        enterWaitingForTargetState(QStringLiteral("no_target_identity"));
        return;
    }

    const QVector<GameAudioSessionInfo> sessions = m_sessionTracker.sessions();
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_BIND_BEGIN reason=%1 game=%2 pid=%3 exe=%4 process_tree_mode=1 fallback=0")
                .arg(reason,
                     m_targetContext.activeGameId,
                     QString::number(m_targetContext.targetProcessId),
                     m_targetContext.targetExecutablePath));

    const GameAudioTargetSelection selection = m_targetResolver.resolve(m_targetContext, sessions);
    for (const GameAudioBindCandidate &candidate : selection.candidates)
    {
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_BIND_CANDIDATE pid=%1 tree_root=%2 exe=%3 score=%4 active_session=%5 within_target_tree=%6 reason=%7")
                    .arg(QString::number(candidate.processId),
                         QString::number(candidate.treeRootProcessId),
                         candidate.executablePath,
                         QString::number(candidate.score),
                         candidate.hasActiveSession ? QStringLiteral("1") : QStringLiteral("0"),
                         candidate.withinTargetTree ? QStringLiteral("1") : QStringLiteral("0"),
                         candidate.reason));
    }

    const StableTargetKey candidateKey = selection.valid
        ? buildSelectionTargetKey(m_targetContext, selection)
        : requestedKey;

    if (healthyCapture && m_currentTargetKey.isValid())
    {
        if (selection.valid && sameStableTarget(candidateKey, m_currentTargetKey))
        {
            clearPendingSwitch(QStringLiteral("same_target"));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_REBIND_SUPPRESSED_SAME_TARGET previous_pid=%1 previous_tree_root=%2 new_pid=%3 new_tree_root=%4 state=%5 reason=%6")
                        .arg(QString::number(m_currentTargetKey.processId),
                             QString::number(m_currentTargetKey.treeRootProcessId),
                             QString::number(candidateKey.processId),
                             QString::number(candidateKey.treeRootProcessId),
                             captureStateName(m_captureState),
                             reason));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_BIND_REUSED_HEALTHY_CAPTURE pid=%1 tree_root=%2 state=%3 reason=same_target")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_TRANSIENT_CHURN pid=%1 tree_root=%2 state=%3 detail=same_target")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            return;
        }

        if (!selection.valid)
        {
            clearPendingSwitch(QStringLiteral("resolver_ambiguity"));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_BIND_REUSED_HEALTHY_CAPTURE pid=%1 tree_root=%2 state=%3 reason=no_resolved_candidate")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_TRANSIENT_CHURN pid=%1 tree_root=%2 state=%3 detail=no_resolved_candidate")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            return;
        }

        const qint64 nowMs = currentWallClockMs();
        if (!m_pendingSwitch.active || !sameStableTarget(candidateKey, m_pendingSwitch.key))
        {
            m_pendingSwitch.active = true;
            m_pendingSwitch.key = candidateKey;
            m_pendingSwitch.selection = selection;
            m_pendingSwitch.reason = reason;
            m_pendingSwitch.requestedAtMs = nowMs;
            if (m_switchTimer != nullptr)
            {
                m_switchTimer->start(static_cast<int>(kSwitchConfirmationWindowMs));
            }
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_SYSTEM_LOOPBACK_DISABLED_TRANSIENT_CHURN pid=%1 tree_root=%2 state=%3 detail=switch_confirmation_pending")
                        .arg(QString::number(m_currentSelection.processId),
                             QString::number(m_currentSelection.treeRootProcessId),
                             captureStateName(m_captureState)));
            return;
        }

        if ((nowMs - m_pendingSwitch.requestedAtMs) < kSwitchConfirmationWindowMs)
        {
            return;
        }

        if (m_recoveryScheduled)
        {
            abortRecovery(QStringLiteral("target_superseded"));
        }

        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_REBIND_CONFIRMED_SWITCH previous_pid=%1 previous_tree_root=%2 new_pid=%3 new_tree_root=%4 previous_exe=%5 new_exe=%6 reason=%7")
                    .arg(QString::number(m_currentTargetKey.processId),
                         QString::number(m_currentTargetKey.treeRootProcessId),
                         QString::number(candidateKey.processId),
                         QString::number(candidateKey.treeRootProcessId),
                         m_currentTargetKey.executablePath,
                         candidateKey.executablePath,
                         reason));
        clearPendingSwitch(QStringLiteral("confirmed_switch"));
    }
    else
    {
        clearPendingSwitch(QStringLiteral("capture_not_healthy"));
    }

    if (!selection.valid || (selection.treeRootProcessId == 0 && selection.processId == 0))
    {
        if (recoveryAttempt)
        {
            abortRecovery(QStringLiteral("no_target_candidate"));
        }
        enterWaitingForTargetState(QStringLiteral("no_target_candidate"));
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("GAME_AUDIO_BIND_FAILED reason=no_target_candidate game=%1 pid=%2 exe=%3 fallback=0")
                       .arg(m_targetContext.activeGameId,
                            QString::number(m_targetContext.targetProcessId),
                            m_targetContext.targetExecutablePath));
        return;
    }

    if (!selection.hasActiveRenderSessions)
    {
        if (recoveryAttempt)
        {
            abortRecovery(QStringLiteral("no_audio_session"));
        }
        enterWaitingForTargetState(QStringLiteral("no_audio_session"));
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("GAME_AUDIO_BIND_FAILED reason=no_audio_session game=%1 pid=%2 exe=%3 backend=game_process_loopback fallback=0")
                       .arg(m_targetContext.activeGameId,
                            QString::number(m_targetContext.targetProcessId),
                            m_targetContext.targetExecutablePath));
        return;
    }

    stopActiveBackend();
    m_captureState = CaptureState::Binding;
    m_currentSelection = selection;

    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_BIND_SELECTED pid=%1 tree_root=%2 exe=%3 active_sessions=%4 used_ancestor=%5 reason=%6")
                .arg(QString::number(selection.processId),
                     QString::number(selection.treeRootProcessId),
                     selection.executablePath,
                     selection.hasActiveRenderSessions ? QStringLiteral("1") : QStringLiteral("0"),
                     selection.usedAncestor ? QStringLiteral("1") : QStringLiteral("0"),
                     selection.reason));
    logInfo(QStringLiteral("Audio"), QStringLiteral("GAME_AUDIO_TARGET_PID pid=%1").arg(QString::number(selection.processId)));
    logInfo(QStringLiteral("Audio"), QStringLiteral("GAME_AUDIO_TARGET_EXE exe=%1").arg(selection.executablePath));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_TARGET_TREE_ROOT pid=%1").arg(QString::number(selection.treeRootProcessId)));

    const ProcessLoopbackCapture::StartResult startResult = m_processLoopback.start(selection);
    if (startResult.success)
    {
        m_waitingForTarget = false;
        m_captureState = CaptureState::Running;
        m_currentTargetKey = candidateKey;
        m_lastRecoveryTargetKey = candidateKey;
        m_lastHardFailureClass.clear();
        m_pendingRecoveryReason.clear();
        m_consecutiveHardFailures = 0;
        m_nextRecoveryBackoffMs = kRecoveryInitialBackoffMs;
        clearPendingSwitch(QStringLiteral("capture_started"));

        emit audioDeviceChanged(startResult.sourceName);
        emit statusChanged(ServiceState::Running,
                           QStringLiteral("Capturing game-only audio for %1").arg(gameAudioStatusLabel(m_targetContext)));
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_CAPTURE_STARTED pid=%1 tree_root=%2 exe=%3 process_tree_mode=1 fallback=0")
                    .arg(QString::number(selection.processId),
                         QString::number(selection.treeRootProcessId),
                         selection.executablePath));
        if (recoveryAttempt)
        {
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("GAME_AUDIO_RECOVERY_SUCCESS pid=%1 tree_root=%2 exe=%3")
                        .arg(QString::number(selection.processId),
                             QString::number(selection.treeRootProcessId),
                             selection.executablePath));
        }
        m_pollTimer->start(startResult.pollIntervalMs);
        pollProcessLoopback();
        return;
    }

    if (startResult.unsupported)
    {
        reportProcessBoundUnavailable(QStringLiteral("process_loopback_unsupported"),
                                       startResult.detail,
                                       startResult.hresult);
        return;
    }

    logWarning(QStringLiteral("Audio"),
               QStringLiteral("GAME_AUDIO_BIND_FAILED pid=%1 tree_root=%2 exe=%3 process_tree_mode=1 fallback=0 hresult=%4 detail=%5")
                   .arg(QString::number(selection.processId),
                        QString::number(selection.treeRootProcessId),
                        selection.executablePath,
                        startResult.hresult != 0 ? hresultString(startResult.hresult) : QStringLiteral("n/a"),
                        startResult.detail));
    scheduleRecovery(startResult.detail, QStringLiteral("bind_failed"));
}

void GameAudioCapture::scheduleRecovery(const QString &reason, const QString &failureClass)
{
    if (!m_shouldRun)
    {
        return;
    }

    if (failureClass.trimmed().isEmpty())
    {
        return;
    }

    if (m_recoveryScheduled)
    {
        return;
    }

    const StableTargetKey recoveryKey = m_currentTargetKey.isValid()
        ? m_currentTargetKey
        : buildSelectionTargetKey(m_targetContext, m_currentSelection);
    if (sameStableTarget(recoveryKey, m_lastRecoveryTargetKey))
    {
        ++m_consecutiveHardFailures;
    }
    else
    {
        m_lastRecoveryTargetKey = recoveryKey;
        m_consecutiveHardFailures = 1;
    }

    m_lastHardFailureClass = failureClass;
    m_pendingRecoveryReason = reason;
    m_nextRecoveryBackoffMs = recoveryBackoffForAttempt(m_consecutiveHardFailures);
    m_captureState = CaptureState::Recovering;

    emit statusChanged(ServiceState::Error, QString::fromLatin1(kStrictUnavailableStatus));
    emit errorOccurred(QStringLiteral("%1 reason=%2 detail=%3")
                           .arg(QString::fromLatin1(kStrictUnavailableStatus),
                                failureClass,
                                stateDetailLabel(reason)));

    logWarning(QStringLiteral("Audio"),
               QStringLiteral("GAME_AUDIO_HARD_FAILURE pid=%1 tree_root=%2 exe=%3 state=%4 classification=%5 fallback=0 detail=%6")
                   .arg(QString::number(m_currentSelection.processId),
                        QString::number(m_currentSelection.treeRootProcessId),
                        m_currentSelection.executablePath,
                        captureStateName(m_captureState),
                        failureClass,
                        stateDetailLabel(reason)));

    m_recoveryScheduled = true;
    stopActiveBackend();
    logWarning(QStringLiteral("Audio"),
               QStringLiteral("GAME_AUDIO_RECOVERY_BACKOFF pid=%1 tree_root=%2 state=%3 classification=%4 delay_ms=%5 detail=%6")
                   .arg(QString::number(m_currentSelection.processId),
                        QString::number(m_currentSelection.treeRootProcessId),
                        captureStateName(m_captureState),
                        failureClass,
                        QString::number(m_nextRecoveryBackoffMs),
                        stateDetailLabel(reason)));
    if (m_recoveryTimer != nullptr)
    {
        m_recoveryTimer->start(m_nextRecoveryBackoffMs);
    }
}

void GameAudioCapture::enterWaitingForTargetState(const QString &reason)
{
    m_waitingForTarget = true;
    m_captureState = CaptureState::Idle;
    emit audioDeviceChanged(QStringLiteral("Waiting for process-bound game audio"));
    emit statusChanged(ServiceState::Starting, QString::fromLatin1(kStrictUnavailableStatus));
    if (!reason.trimmed().isEmpty())
    {
        logWarning(QStringLiteral("Audio"),
                QStringLiteral("GAME_AUDIO_CAPTURE_UNAVAILABLE backend=game_process_loopback pid=%1 tree_root=%2 state=%3 reason=%4 fallback=0")
                    .arg(QString::number(m_currentSelection.processId),
                         QString::number(m_currentSelection.treeRootProcessId),
                         captureStateName(m_captureState),
                         reason));
    }
}

void GameAudioCapture::reportProcessBoundUnavailable(const QString &reason,
                                                     const QString &detail,
                                                     const qint64 hresult)
{
    stopActiveBackend();
    clearPendingSwitch(reason);
    m_waitingForTarget = true;
    m_captureState = CaptureState::Idle;
    const QString status = QString::fromLatin1(kStrictUnavailableStatus);
    emit audioDeviceChanged(QStringLiteral("Game process audio unavailable"));
    emit statusChanged(ServiceState::Error, status);
    emit errorOccurred(QStringLiteral("%1 reason=%2 detail=%3 hresult=%4")
                           .arg(status,
                                reason,
                                stateDetailLabel(detail),
                                hresult != 0 ? hresultString(hresult) : QStringLiteral("n/a")));
    logWarning(QStringLiteral("Audio"),
               QStringLiteral("GAME_AUDIO_CAPTURE_UNAVAILABLE backend=game_process_loopback pid=%1 tree_root=%2 process_tree_mode=1 fallback=0 reason=%3 hresult=%4 detail=%5")
                   .arg(QString::number(m_currentSelection.processId),
                        QString::number(m_currentSelection.treeRootProcessId),
                        reason,
                        hresult != 0 ? hresultString(hresult) : QStringLiteral("n/a"),
                        stateDetailLabel(detail)));
}

void GameAudioCapture::stopActiveBackend()
{
    if (m_pollTimer != nullptr)
    {
        m_pollTimer->stop();
    }

    if (m_processLoopback.isActive())
    {
        m_processLoopback.stop();
    }
}

void GameAudioCapture::clearPendingSwitch(const QString &reason)
{
    if (!m_pendingSwitch.active)
    {
        return;
    }

    if (m_switchTimer != nullptr)
    {
        m_switchTimer->stop();
    }
    m_pendingSwitch = PendingTargetSwitch{};
    if (!reason.trimmed().isEmpty())
    {
        logDebug(QStringLiteral("Audio"),
                 QStringLiteral("GAME_AUDIO_REBIND_PENDING_CLEARED reason=%1").arg(reason));
    }
}

void GameAudioCapture::abortRecovery(const QString &reason)
{
    if (!m_recoveryScheduled && (m_recoveryTimer == nullptr || !m_recoveryTimer->isActive()))
    {
        return;
    }

    if (m_recoveryTimer != nullptr)
    {
        m_recoveryTimer->stop();
    }
    m_recoveryScheduled = false;
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_RECOVERY_ABORTED pid=%1 tree_root=%2 state=%3 reason=%4")
                .arg(QString::number(m_currentSelection.processId),
                     QString::number(m_currentSelection.treeRootProcessId),
                     captureStateName(m_captureState),
                     reason));
}

bool GameAudioCapture::hasHealthyCapture() const
{
    return m_processLoopback.isActive()
        && (m_captureState == CaptureState::Running || m_captureState == CaptureState::Quiet);
}
