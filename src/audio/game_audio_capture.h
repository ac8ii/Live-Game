#pragma once

#include <QObject>

#include "audio/game_audio_session_tracker.h"
#include "audio/game_audio_target_resolver.h"
#include "context/intelligence_context.h"
#include "core/types.h"
#include "audio/process_loopback_capture.h"

class QTimer;

class GameAudioCapture final : public QObject
{
    Q_OBJECT

public:
    explicit GameAudioCapture(QObject *parent = nullptr);
    ~GameAudioCapture() override;

public slots:
    void start();
    void stop();
    void setTargetContext(const GameContextSnapshot &snapshot);

signals:
    void audioChunkReady(const AudioChunk &chunk);
    void audioDeviceChanged(const QString &deviceName);
    void statusChanged(ServiceState state, const QString &detail);
    void errorOccurred(const QString &message);

private slots:
    void pollProcessLoopback();
    void checkHealth();
    void restartAfterRecovery();
    void evaluatePendingSwitch();

private:
    enum class CaptureState
    {
        Idle,
        Binding,
        Running,
        Quiet,
        Recovering
    };

    struct StableTargetKey
    {
        QString gameId;
        quint32 processId = 0;
        quint32 treeRootProcessId = 0;
        QString executablePath;

        bool isValid() const;
    };

    struct PendingTargetSwitch
    {
        bool active = false;
        StableTargetKey key;
        GameAudioTargetSelection selection;
        QString reason;
        qint64 requestedAtMs = 0;
    };

    void bindCurrentTarget(const QString &reason, bool recoveryAttempt);
    void scheduleRecovery(const QString &reason, const QString &failureClass);
    void enterWaitingForTargetState(const QString &reason);
    void reportProcessBoundUnavailable(const QString &reason, const QString &detail, qint64 hresult);
    void stopActiveBackend();
    void clearPendingSwitch(const QString &reason);
    void abortRecovery(const QString &reason);
    bool hasHealthyCapture() const;
    static QString captureStateName(CaptureState state);
    static StableTargetKey buildContextTargetKey(const GameContextSnapshot &snapshot);
    static StableTargetKey buildSelectionTargetKey(const GameContextSnapshot &snapshot,
                                                   const GameAudioTargetSelection &selection);
    static bool sameStableTarget(const StableTargetKey &left, const StableTargetKey &right);

    bool m_comInitialized = false;
    bool m_shouldRun = false;
    bool m_recoveryScheduled = false;
    bool m_waitingForTarget = false;
    bool m_sessionTrackerStarted = false;
    GameContextSnapshot m_targetContext;
    GameAudioTargetSelection m_currentSelection;
    StableTargetKey m_currentTargetKey;
    StableTargetKey m_lastRecoveryTargetKey;
    PendingTargetSwitch m_pendingSwitch;
    QString m_pendingRecoveryReason;
    QString m_lastHardFailureClass;
    CaptureState m_captureState = CaptureState::Idle;
    qint64 m_lastRecoveryAtMs = 0;
    int m_consecutiveHardFailures = 0;
    int m_nextRecoveryBackoffMs = 1500;
    QTimer *m_pollTimer = nullptr;
    QTimer *m_healthTimer = nullptr;
    QTimer *m_recoveryTimer = nullptr;
    QTimer *m_switchTimer = nullptr;
    GameAudioSessionTracker m_sessionTracker;
    GameAudioTargetResolver m_targetResolver;
    ProcessLoopbackCapture m_processLoopback;
};
