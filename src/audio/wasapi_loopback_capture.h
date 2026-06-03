#pragma once

#include <QObject>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include "audio/audio_frontend_analyzer.h"
#include "core/types.h"

struct IMMNotificationClient;
class QTimer;

class WasapiLoopbackCapture final : public QObject
{
    Q_OBJECT

public:
    explicit WasapiLoopbackCapture(QObject *parent = nullptr);
    ~WasapiLoopbackCapture() override;

public slots:
    void setSourceIdentity(const QString &sourceId, const QString &sourceType);
    void setGeneralModeFrontendEnabled(bool enabled);
    void start();
    void stop();
    Q_INVOKABLE void handleDeviceRefresh();

signals:
    void audioChunkReady(const AudioChunk &chunk);
    void audioDeviceChanged(const QString &deviceName);
    void statusChanged(ServiceState state, const QString &detail);
    void errorOccurred(const QString &message);

private slots:
    void pollAudio();
    void restart();

private:
    void resetPacketDiagnostics();
    bool initializeCapture();
    void shutdownCapture();
    void scheduleRecovery(const QString &reason);
    void scheduleEndpointSwitch(const QString &reason);
    void evaluateEndpointSwitch();
    QString readDeviceName() const;

    bool m_comInitialized = false;
    bool m_shouldRun = false;
    bool m_recoveryScheduled = false;
    bool m_endpointSwitchScheduled = false;
    bool m_packetStarvationReported = false;
    bool m_noPacketRecoveryAttempted = false;
    quint64 m_sequence = 0;
    qint64 m_captureStartedAtMs = 0;
    qint64 m_firstPacketAtMs = 0;
    qint64 m_lastPacketAtMs = 0;
    qint64 m_lastNonEmptyChunkAtMs = 0;
    qint64 m_lastZeroPacketDiagnosticAtMs = 0;
    qint64 m_lastEmptyChunkDiagnosticAtMs = 0;
    qint64 m_lastSilentChunkDiagnosticAtMs = 0;
    qint64 m_lastActiveChunkDiagnosticAtMs = 0;
    qint64 m_lastGeneralFrontendDiagnosticAtMs = 0;
    qint64 m_lastEndpointScanAtMs = 0;
    qint64 m_lastAudibleChunkAtMs = 0;
    qint64 m_lastDominantChannelLogAtMs = 0;
    int m_zeroPacketPollCount = 0;
    int m_smoothedDominantChannel = 0;
    int m_pendingDominantChannel = -1;
    int m_pendingDominantChannelPackets = 0;
    bool m_generalModeFrontendEnabled = false;
    AudioInputNormalizer m_inputNormalizer;
    QString m_deviceName;
    QString m_deviceId;
    QString m_deviceRole;
    QString m_deviceSelectionReason;
    QString m_sourceId = QStringLiteral("general_desktop_loopback");
    QString m_sourceType = QStringLiteral("loopback");
    QTimer *m_pollTimer = nullptr;
    WAVEFORMATEX *m_mixFormat = nullptr;
    IMMNotificationClient *m_notificationClient = nullptr;
    IMMDeviceEnumerator *m_enumerator = nullptr;
    IMMDevice *m_device = nullptr;
    IAudioClient *m_audioClient = nullptr;
    IAudioCaptureClient *m_captureClient = nullptr;
};
