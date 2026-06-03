#include "audio/wasapi_loopback_capture.h"

#include <QMetaObject>
#include <QFileInfo>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <propvarutil.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace
{

constexpr qint64 kZeroPacketDiagnosticStartMs = 1500;
constexpr qint64 kZeroPacketDiagnosticIntervalMs = 2000;
constexpr qint64 kNoPacketStarvationThresholdMs = 8000;
constexpr qint64 kChunkDiagnosticIntervalMs = 4000;
constexpr qint64 kEndpointRescanIntervalMs = 2500;
constexpr qint64 kEndpointSwitchQuietMs = 2500;
constexpr float kNearSilentPeakThreshold = 0.006f;
constexpr float kEndpointActivePeakThreshold = 0.004f;
constexpr float kEndpointSwitchPeakThreshold = 0.010f;
qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

struct CaptureFormat
{
    bool valid = false;
    bool isFloat = false;
    int bitsPerSample = 0;
    int channels = 0;
    int blockAlign = 0;
};

struct RenderSessionSnapshot
{
    QString processName;
    QString displayName;
    QString executablePath;
    quint32 processId = 0;
    bool active = false;
    bool muted = false;
    float volume = -1.0f;
    float peak = 0.0f;
};

struct EndpointCandidate
{
    ComPtr<IMMDevice> device;
    QString id;
    QString name;
    QString role;
    QStringList roles;
    QString mixFormat;
    float endpointPeak = 0.0f;
    float sessionPeak = 0.0f;
    int activeSessionCount = 0;
    int audibleSessionCount = 0;
    int score = 0;
    QString reason;
    QVector<RenderSessionSnapshot> sessions;
};

class AudioNotificationClient final : public IMMNotificationClient
{
public:
    explicit AudioNotificationClient(WasapiLoopbackCapture *owner)
        : m_owner(owner)
    {
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return InterlockedIncrement(&m_refCount);
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG ref = InterlockedDecrement(&m_refCount);
        if (ref == 0)
        {
            delete this;
        }
        return ref;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObject) override
    {
        if (ppvObject == nullptr)
        {
            return E_POINTER;
        }

        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient))
        {
            *ppvObject = static_cast<IMMNotificationClient *>(this);
            AddRef();
            return S_OK;
        }

        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (flow == eRender && (role == eConsole || role == eMultimedia || role == eCommunications) && m_owner != nullptr)
        {
            QMetaObject::invokeMethod(m_owner, &WasapiLoopbackCapture::handleDeviceRefresh, Qt::QueuedConnection);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override
    {
        if (m_owner != nullptr)
        {
            QMetaObject::invokeMethod(m_owner, &WasapiLoopbackCapture::handleDeviceRefresh, Qt::QueuedConnection);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        if (m_owner != nullptr)
        {
            QMetaObject::invokeMethod(m_owner, &WasapiLoopbackCapture::handleDeviceRefresh, Qt::QueuedConnection);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
    {
        return S_OK;
    }

private:
    ~AudioNotificationClient() = default;

    volatile LONG m_refCount = 1;
    WasapiLoopbackCapture *m_owner = nullptr;
};

CaptureFormat parseCaptureFormat(const WAVEFORMATEX *format)
{
    CaptureFormat parsed;
    if (format == nullptr)
    {
        return parsed;
    }

    parsed.channels = format->nChannels;
    parsed.bitsPerSample = format->wBitsPerSample;
    parsed.blockAlign = format->nBlockAlign;

    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
    {
        parsed.valid = true;
        parsed.isFloat = true;
        return parsed;
    }

    if (format->wFormatTag == WAVE_FORMAT_PCM)
    {
        parsed.valid = true;
        parsed.isFloat = false;
        return parsed;
    }

    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
    {
        const auto *extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(format);
        if (extensible->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)
        {
            parsed.valid = true;
            parsed.isFloat = true;
            parsed.bitsPerSample = extensible->Samples.wValidBitsPerSample > 0
                ? extensible->Samples.wValidBitsPerSample
                : format->wBitsPerSample;
            return parsed;
        }

        if (extensible->SubFormat == KSDATAFORMAT_SUBTYPE_PCM)
        {
            parsed.valid = true;
            parsed.isFloat = false;
            parsed.bitsPerSample = extensible->Samples.wValidBitsPerSample > 0
                ? extensible->Samples.wValidBitsPerSample
                : format->wBitsPerSample;
            return parsed;
        }
    }

    return parsed;
}

float readChannelSample(const BYTE *frame, const int channel, const CaptureFormat &format)
{
    if (format.isFloat && format.bitsPerSample == 32)
    {
        return reinterpret_cast<const float *>(frame)[channel];
    }

    if (!format.isFloat && format.bitsPerSample == 16)
    {
        return static_cast<float>(reinterpret_cast<const qint16 *>(frame)[channel]) / 32768.0f;
    }

    if (!format.isFloat && format.bitsPerSample == 24)
    {
        const BYTE *sample = frame + (channel * 3);
        int value = static_cast<int>(sample[0]) |
            (static_cast<int>(sample[1]) << 8) |
            (static_cast<int>(sample[2]) << 16);
        if (value & 0x00800000)
        {
            value |= ~0x00FFFFFF;
        }
        return static_cast<float>(value) / 8388608.0f;
    }

    if (!format.isFloat && format.bitsPerSample == 32)
    {
        return static_cast<float>(reinterpret_cast<const qint32 *>(frame)[channel]) / 2147483648.0f;
    }

    return 0.0f;
}

int dominantChannelForPacket(const BYTE *data, const UINT32 frames, const CaptureFormat &format)
{
    if (data == nullptr || frames == 0 || format.channels <= 1 || format.blockAlign <= 0)
    {
        return 0;
    }

    QVector<double> channelEnergy(format.channels, 0.0);
    const int bytesPerFrame = format.blockAlign;
    for (UINT32 frameIndex = 0; frameIndex < frames; ++frameIndex)
    {
        const BYTE *frame = data + (frameIndex * bytesPerFrame);
        for (int channel = 0; channel < format.channels; ++channel)
        {
            const double sample = readChannelSample(frame, channel, format);
            channelEnergy[channel] += sample * sample;
        }
    }

    int dominantChannel = 0;
    for (int channel = 1; channel < channelEnergy.size(); ++channel)
    {
        if (channelEnergy.at(channel) > channelEnergy.at(dominantChannel))
        {
            dominantChannel = channel;
        }
    }
    return dominantChannel;
}

float mixFrameToMono(const BYTE *frame, const CaptureFormat &format, const int dominantChannel)
{
    if (format.channels <= 1)
    {
        return readChannelSample(frame, 0, format);
    }

    if (dominantChannel >= 0 && dominantChannel < format.channels)
    {
        return readChannelSample(frame, dominantChannel, format);
    }

    return readChannelSample(frame, 0, format);
}

QString hresultString(const HRESULT hr)
{
    return QStringLiteral("HRESULT 0x%1").arg(QString::number(static_cast<qulonglong>(hr), 16));
}

QString roleLabel(const ERole role)
{
    switch (role)
    {
    case eConsole:
        return QStringLiteral("eConsole");
    case eMultimedia:
        return QStringLiteral("eMultimedia");
    case eCommunications:
        return QStringLiteral("eCommunications");
    }
    return QStringLiteral("unknown");
}

QString readDeviceId(IMMDevice *device)
{
    if (device == nullptr)
    {
        return {};
    }

    LPWSTR id = nullptr;
    QString value;
    if (SUCCEEDED(device->GetId(&id)) && id != nullptr)
    {
        value = QString::fromWCharArray(id);
        CoTaskMemFree(id);
    }
    return value;
}

QString readDeviceName(IMMDevice *device)
{
    if (device == nullptr)
    {
        return QStringLiteral("Unknown device");
    }

    ComPtr<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &properties)))
    {
        return QStringLiteral("Unknown device");
    }

    PROPVARIANT value;
    PropVariantInit(&value);
    QString name = QStringLiteral("Unknown device");
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
    {
        name = QString::fromWCharArray(value.pwszVal);
    }
    PropVariantClear(&value);
    return name;
}

QString queryProcessPath(const quint32 processId)
{
    if (processId == 0)
    {
        return {};
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr)
    {
        return {};
    }

    std::wstring buffer(static_cast<size_t>(MAX_PATH), L'\0');
    DWORD bufferSize = static_cast<DWORD>(buffer.size());
    QString executablePath;
    if (QueryFullProcessImageNameW(processHandle, 0, buffer.data(), &bufferSize) != FALSE && bufferSize > 0)
    {
        executablePath = QString::fromWCharArray(buffer.data(), static_cast<int>(bufferSize)).trimmed();
    }

    CloseHandle(processHandle);
    return executablePath;
}

QString processNameFromPath(const QString &path, const quint32 processId)
{
    const QString fileName = QFileInfo(path).fileName();
    if (!fileName.trimmed().isEmpty())
    {
        return fileName;
    }
    return processId == 0 ? QStringLiteral("system") : QStringLiteral("pid_%1").arg(processId);
}

QString takeComString(LPWSTR value)
{
    QString result;
    if (value != nullptr)
    {
        result = QString::fromWCharArray(value).trimmed();
        CoTaskMemFree(value);
    }
    return result;
}

QString formatDescription(const WAVEFORMATEX *format)
{
    if (format == nullptr)
    {
        return QStringLiteral("unknown");
    }
    return QStringLiteral("%1Hz %2ch %3bit tag=0x%4")
        .arg(QString::number(format->nSamplesPerSec),
             QString::number(format->nChannels),
             QString::number(format->wBitsPerSample),
             QString::number(format->wFormatTag, 16));
}

QString endpointMixFormat(IMMDevice *device)
{
    if (device == nullptr)
    {
        return QStringLiteral("unknown");
    }

    ComPtr<IAudioClient> audioClient;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(audioClient.GetAddressOf())))
        || audioClient == nullptr)
    {
        return QStringLiteral("unknown");
    }

    WAVEFORMATEX *format = nullptr;
    const HRESULT hr = audioClient->GetMixFormat(&format);
    if (FAILED(hr) || format == nullptr)
    {
        return QStringLiteral("unknown");
    }

    const QString description = formatDescription(format);
    CoTaskMemFree(format);
    return description;
}

float endpointPeak(IMMDevice *device)
{
    if (device == nullptr)
    {
        return 0.0f;
    }

    ComPtr<IAudioMeterInformation> meter;
    if (FAILED(device->Activate(__uuidof(IAudioMeterInformation),
                                CLSCTX_ALL,
                                nullptr,
                                reinterpret_cast<void **>(meter.GetAddressOf())))
        || meter == nullptr)
    {
        return 0.0f;
    }

    float peak = 0.0f;
    return SUCCEEDED(meter->GetPeakValue(&peak)) ? peak : 0.0f;
}

QVector<RenderSessionSnapshot> endpointSessions(IMMDevice *device)
{
    QVector<RenderSessionSnapshot> sessions;
    if (device == nullptr)
    {
        return sessions;
    }

    ComPtr<IAudioSessionManager2> sessionManager;
    if (FAILED(device->Activate(__uuidof(IAudioSessionManager2),
                                CLSCTX_ALL,
                                nullptr,
                                reinterpret_cast<void **>(sessionManager.GetAddressOf())))
        || sessionManager == nullptr)
    {
        return sessions;
    }

    ComPtr<IAudioSessionEnumerator> sessionEnumerator;
    if (FAILED(sessionManager->GetSessionEnumerator(&sessionEnumerator)) || sessionEnumerator == nullptr)
    {
        return sessions;
    }

    int count = 0;
    if (FAILED(sessionEnumerator->GetCount(&count)))
    {
        return sessions;
    }

    sessions.reserve(count);
    for (int index = 0; index < count; ++index)
    {
        ComPtr<IAudioSessionControl> control;
        if (FAILED(sessionEnumerator->GetSession(index, &control)) || control == nullptr)
        {
            continue;
        }

        RenderSessionSnapshot session;
        AudioSessionState state = AudioSessionStateInactive;
        if (SUCCEEDED(control->GetState(&state)))
        {
            session.active = state == AudioSessionStateActive;
        }

        LPWSTR displayName = nullptr;
        if (SUCCEEDED(control->GetDisplayName(&displayName)))
        {
            session.displayName = takeComString(displayName);
        }

        ComPtr<IAudioSessionControl2> control2;
        if (SUCCEEDED(control.As(&control2)) && control2 != nullptr)
        {
            DWORD processId = 0;
            if (SUCCEEDED(control2->GetProcessId(&processId)))
            {
                session.processId = processId;
                session.executablePath = queryProcessPath(processId);
                session.processName = processNameFromPath(session.executablePath, processId);
            }
        }

        ComPtr<ISimpleAudioVolume> simpleVolume;
        if (SUCCEEDED(control.As(&simpleVolume)) && simpleVolume != nullptr)
        {
            BOOL muted = FALSE;
            float volume = -1.0f;
            if (SUCCEEDED(simpleVolume->GetMute(&muted)))
            {
                session.muted = muted != FALSE;
            }
            if (SUCCEEDED(simpleVolume->GetMasterVolume(&volume)))
            {
                session.volume = volume;
            }
        }

        ComPtr<IAudioMeterInformation> meter;
        if (SUCCEEDED(control.As(&meter)) && meter != nullptr)
        {
            float peak = 0.0f;
            if (SUCCEEDED(meter->GetPeakValue(&peak)))
            {
                session.peak = peak;
            }
        }

        if (session.processName.isEmpty())
        {
            session.processName = session.processId == 0
                ? QStringLiteral("system")
                : QStringLiteral("pid_%1").arg(session.processId);
        }

        sessions.append(session);
    }

    return sessions;
}

void addOrUpdateCandidate(QVector<EndpointCandidate> &candidates,
                          IMMDevice *device,
                          const QString &role)
{
    if (device == nullptr)
    {
        return;
    }

    const QString id = readDeviceId(device);
    if (id.trimmed().isEmpty())
    {
        return;
    }

    for (EndpointCandidate &candidate : candidates)
    {
        if (candidate.id == id)
        {
            if (!role.isEmpty() && !candidate.roles.contains(role))
            {
                candidate.roles.append(role);
            }
            return;
        }
    }

    EndpointCandidate candidate;
    candidate.device = device;
    candidate.id = id;
    candidate.name = readDeviceName(device);
    candidate.roles = role.isEmpty() ? QStringList{} : QStringList{role};
    candidate.mixFormat = endpointMixFormat(device);
    candidates.append(candidate);
}

QVector<EndpointCandidate> enumerateRenderEndpointCandidates(IMMDeviceEnumerator *enumerator)
{
    QVector<EndpointCandidate> candidates;
    if (enumerator == nullptr)
    {
        return candidates;
    }

    const QVector<ERole> defaultRoles = {eConsole, eMultimedia, eCommunications};
    for (const ERole role : defaultRoles)
    {
        ComPtr<IMMDevice> defaultDevice;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, role, &defaultDevice)) && defaultDevice != nullptr)
        {
            addOrUpdateCandidate(candidates, defaultDevice.Get(), roleLabel(role));
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) && collection != nullptr)
    {
        UINT count = 0;
        if (SUCCEEDED(collection->GetCount(&count)))
        {
            for (UINT index = 0; index < count; ++index)
            {
                ComPtr<IMMDevice> device;
                if (SUCCEEDED(collection->Item(index, &device)) && device != nullptr)
                {
                    addOrUpdateCandidate(candidates, device.Get(), QStringLiteral("active_render"));
                }
            }
        }
    }

    for (EndpointCandidate &candidate : candidates)
    {
        candidate.endpointPeak = endpointPeak(candidate.device.Get());
        candidate.sessions = endpointSessions(candidate.device.Get());
        candidate.activeSessionCount = 0;
        candidate.audibleSessionCount = 0;
        candidate.sessionPeak = 0.0f;

        for (const RenderSessionSnapshot &session : candidate.sessions)
        {
            if (session.active)
            {
                ++candidate.activeSessionCount;
            }
            if (session.active && !session.muted && session.peak >= kEndpointActivePeakThreshold)
            {
                ++candidate.audibleSessionCount;
                candidate.sessionPeak = qMax(candidate.sessionPeak, session.peak);
            }
        }

        const bool isMultimediaDefault = candidate.roles.contains(QStringLiteral("eMultimedia"));
        const bool isConsoleDefault = candidate.roles.contains(QStringLiteral("eConsole"));
        const bool isCommunicationsDefault = candidate.roles.contains(QStringLiteral("eCommunications"));
        const bool endpointAudible = candidate.endpointPeak >= kEndpointActivePeakThreshold;
        const bool sessionAudible = candidate.sessionPeak >= kEndpointActivePeakThreshold;

        candidate.score = 0;
        if (isMultimediaDefault)
        {
            candidate.score += 60;
        }
        if (isConsoleDefault)
        {
            candidate.score += 50;
        }
        if (isCommunicationsDefault)
        {
            candidate.score += 10;
        }
        if (endpointAudible)
        {
            candidate.score += 200 + static_cast<int>(candidate.endpointPeak * 10000.0f);
        }
        if (sessionAudible)
        {
            candidate.score += 240 + static_cast<int>(candidate.sessionPeak * 10000.0f);
        }
        candidate.score += qMin(candidate.activeSessionCount, 8) * 4;
        candidate.score += qMin(candidate.audibleSessionCount, 8) * 12;

        if (sessionAudible)
        {
            candidate.reason = QStringLiteral("active_audible_session");
        }
        else if (endpointAudible)
        {
            candidate.reason = QStringLiteral("active_endpoint_meter");
        }
        else if (isMultimediaDefault)
        {
            candidate.reason = QStringLiteral("default_render_multimedia");
        }
        else if (isConsoleDefault)
        {
            candidate.reason = QStringLiteral("default_render_console");
        }
        else
        {
            candidate.reason = QStringLiteral("active_render_endpoint");
        }
        candidate.role = candidate.roles.join(QLatin1Char('+'));
    }

    std::sort(candidates.begin(), candidates.end(), [](const EndpointCandidate &left, const EndpointCandidate &right) {
        return left.score > right.score;
    });

    return candidates;
}

void logEndpointCandidate(const EndpointCandidate &candidate, const QString &prefix)
{
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("%1 endpoint='%2' id='%3' roles='%4' mix='%5' endpoint_peak=%6 active_sessions=%7 audible_sessions=%8 session_peak=%9 score=%10 reason=%11")
                .arg(prefix,
                     candidate.name,
                     candidate.id,
                     candidate.role,
                     candidate.mixFormat,
                     QString::number(candidate.endpointPeak, 'f', 5),
                     QString::number(candidate.activeSessionCount),
                     QString::number(candidate.audibleSessionCount),
                     QString::number(candidate.sessionPeak, 'f', 5),
                     QString::number(candidate.score),
                     candidate.reason));

    for (const RenderSessionSnapshot &session : candidate.sessions)
    {
        if (!session.active && session.peak < kEndpointActivePeakThreshold)
        {
            continue;
        }

        logInfo(QStringLiteral("Audio"),
                QStringLiteral("%1_SESSION endpoint='%2' pid=%3 process='%4' display='%5' active=%6 peak=%7 volume=%8 muted=%9")
                    .arg(prefix,
                         candidate.name,
                         QString::number(session.processId),
                         session.processName,
                         session.displayName,
                         session.active ? QStringLiteral("1") : QStringLiteral("0"),
                         QString::number(session.peak, 'f', 5),
                         session.volume >= 0.0f ? QString::number(session.volume, 'f', 3) : QStringLiteral("unknown"),
                         session.muted ? QStringLiteral("1") : QStringLiteral("0")));
    }
}

}

WasapiLoopbackCapture::WasapiLoopbackCapture(QObject *parent)
    : QObject(parent)
{
}

WasapiLoopbackCapture::~WasapiLoopbackCapture()
{
    stop();
}

void WasapiLoopbackCapture::setGeneralModeFrontendEnabled(const bool enabled)
{
    m_generalModeFrontendEnabled = enabled;
}

void WasapiLoopbackCapture::setSourceIdentity(const QString &sourceId, const QString &sourceType)
{
    m_sourceId = sourceId.trimmed().isEmpty() ? QStringLiteral("general_desktop_loopback") : sourceId.trimmed();
    m_sourceType = sourceType.trimmed().isEmpty() ? QStringLiteral("loopback") : sourceType.trimmed();
}

void WasapiLoopbackCapture::resetPacketDiagnostics()
{
    m_packetStarvationReported = false;
    m_captureStartedAtMs = 0;
    m_firstPacketAtMs = 0;
    m_lastPacketAtMs = 0;
    m_lastNonEmptyChunkAtMs = 0;
    m_lastZeroPacketDiagnosticAtMs = 0;
    m_lastEmptyChunkDiagnosticAtMs = 0;
    m_lastSilentChunkDiagnosticAtMs = 0;
    m_lastActiveChunkDiagnosticAtMs = 0;
    m_lastGeneralFrontendDiagnosticAtMs = 0;
    m_lastEndpointScanAtMs = 0;
    m_lastAudibleChunkAtMs = 0;
    m_lastDominantChannelLogAtMs = 0;
    m_zeroPacketPollCount = 0;
    m_smoothedDominantChannel = 0;
    m_pendingDominantChannel = -1;
    m_pendingDominantChannelPackets = 0;
    m_inputNormalizer.reset();
}

void WasapiLoopbackCapture::start()
{
    if (m_shouldRun)
    {
        return;
    }

    m_noPacketRecoveryAttempted = false;
    resetPacketDiagnostics();
    m_shouldRun = true;
    emit statusChanged(ServiceState::Starting, QStringLiteral("Initializing WASAPI loopback"));

    if (!m_comInitialized)
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE)
        {
            m_comInitialized = SUCCEEDED(hr);
        }
        else
        {
            emit statusChanged(ServiceState::Error, QStringLiteral("COM initialization failed"));
            emit errorOccurred(QStringLiteral("Failed to initialize COM: %1").arg(hresultString(hr)));
            m_shouldRun = false;
            return;
        }
    }

    if (!initializeCapture())
    {
        scheduleRecovery(QStringLiteral("Initialization failed"));
    }
}

void WasapiLoopbackCapture::stop()
{
    const bool wasActive = m_shouldRun || m_recoveryScheduled || m_endpointSwitchScheduled || m_comInitialized;
    if (!wasActive)
    {
        return;
    }

    m_shouldRun = false;
    m_recoveryScheduled = false;
    m_endpointSwitchScheduled = false;
    resetPacketDiagnostics();
    shutdownCapture();

    if (m_comInitialized)
    {
        CoUninitialize();
        m_comInitialized = false;
    }

    emit statusChanged(ServiceState::Stopped, QStringLiteral("Audio capture stopped"));
}

void WasapiLoopbackCapture::handleDeviceRefresh()
{
    if (!m_shouldRun)
    {
        return;
    }

    scheduleRecovery(QStringLiteral("Audio device topology changed"));
}

void WasapiLoopbackCapture::pollAudio()
{
    if (m_captureClient == nullptr || m_audioClient == nullptr || m_mixFormat == nullptr)
    {
        return;
    }

    UINT32 packetLength = 0;
    HRESULT hr = m_captureClient->GetNextPacketSize(&packetLength);
    if (FAILED(hr))
    {
        scheduleRecovery(QStringLiteral("Failed to query packet size: %1").arg(hresultString(hr)));
        return;
    }

    const qint64 nowMs = currentWallClockMs();
    if (packetLength == 0)
    {
        ++m_zeroPacketPollCount;

        if (m_captureStartedAtMs > 0)
        {
            const qint64 elapsedMs = qMax<qint64>(0, nowMs - m_captureStartedAtMs);
            if (elapsedMs >= kZeroPacketDiagnosticStartMs
                && (m_lastZeroPacketDiagnosticAtMs <= 0
                    || (nowMs - m_lastZeroPacketDiagnosticAtMs) >= kZeroPacketDiagnosticIntervalMs))
            {
                m_lastZeroPacketDiagnosticAtMs = nowMs;
                logDebug(QStringLiteral("Audio"),
                         QStringLiteral("LOOPBACK_ZERO_PACKET_POLLING device=%1 elapsed_ms=%2 zero_polls=%3 first_packet_seen=%4")
                             .arg(m_deviceName)
                             .arg(elapsedMs)
                             .arg(m_zeroPacketPollCount)
                             .arg(m_firstPacketAtMs > 0 ? 1 : 0));
            }

            if (m_firstPacketAtMs <= 0
                && !m_packetStarvationReported
                && elapsedMs >= kNoPacketStarvationThresholdMs)
            {
                m_packetStarvationReported = true;
                const QString reason =
                    QStringLiteral("Loopback capture is running but no audio packets arrived for %1 ms on %2.")
                        .arg(elapsedMs)
                        .arg(m_deviceName);
                logWarning(QStringLiteral("Audio"),
                           QStringLiteral("LOOPBACK_STARVED_NO_PACKETS device=%1 elapsed_ms=%2 zero_polls=%3")
                               .arg(m_deviceName)
                               .arg(elapsedMs)
                               .arg(m_zeroPacketPollCount));
                if (!m_noPacketRecoveryAttempted)
                {
                    m_noPacketRecoveryAttempted = true;
                    logWarning(QStringLiteral("Audio"),
                               QStringLiteral("LOOPBACK_RECOVERY_TRIGGERED device=%1 reason=no_packets_after_startup")
                                   .arg(m_deviceName));
                    scheduleRecovery(reason);
                }
                else
                {
                    emit statusChanged(ServiceState::Error, reason);
                    emit errorOccurred(reason);
                }
            }
        }
        evaluateEndpointSwitch();
        return;
    }

    if (m_firstPacketAtMs <= 0)
    {
        m_firstPacketAtMs = nowMs;
        const qint64 elapsedMs = m_captureStartedAtMs > 0 ? qMax<qint64>(0, nowMs - m_captureStartedAtMs) : -1;
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("LOOPBACK_FIRST_PACKET device=%1 elapsed_ms=%2 packet_frames=%3")
                    .arg(m_deviceName)
                    .arg(elapsedMs)
                    .arg(packetLength));
        emit statusChanged(ServiceState::Running, QStringLiteral("Capturing %1").arg(m_deviceName));
    }

    m_lastPacketAtMs = nowMs;

    const CaptureFormat parsedFormat = parseCaptureFormat(m_mixFormat);
    if (!parsedFormat.valid || parsedFormat.channels <= 0)
    {
        scheduleRecovery(QStringLiteral("Unsupported device mix format"));
        return;
    }

    while (packetLength > 0)
    {
        BYTE *data = nullptr;
        UINT32 numFrames = 0;
        DWORD flags = 0;

        hr = m_captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
        if (FAILED(hr))
        {
            scheduleRecovery(QStringLiteral("GetBuffer failed: %1").arg(hresultString(hr)));
            return;
        }

        AudioChunk chunk;
        chunk.sampleRate = m_mixFormat->nSamplesPerSec;
        chunk.channels = 1;
        chunk.sequence = ++m_sequence;
        chunk.isSilent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
        chunk.sourceId = m_sourceId;
        chunk.sourceType = m_sourceType;
        chunk.deviceName = m_deviceName;
        chunk.bufferFrames = static_cast<int>(numFrames);
        chunk.samples.reserve(static_cast<int>(numFrames));
        float chunkPeakAbs = 0.0f;

        if (chunk.isSilent || data == nullptr)
        {
            chunk.samples.fill(0.0f, static_cast<int>(numFrames));
        }
        else
        {
            const int bytesPerFrame = parsedFormat.blockAlign;
            const int packetDominantChannel = dominantChannelForPacket(data, numFrames, parsedFormat);
            if (parsedFormat.channels <= 1)
            {
                m_smoothedDominantChannel = 0;
                m_pendingDominantChannel = -1;
                m_pendingDominantChannelPackets = 0;
            }
            else if (packetDominantChannel != m_smoothedDominantChannel)
            {
                if (m_pendingDominantChannel == packetDominantChannel)
                {
                    ++m_pendingDominantChannelPackets;
                }
                else
                {
                    m_pendingDominantChannel = packetDominantChannel;
                    m_pendingDominantChannelPackets = 1;
                }
                if (m_pendingDominantChannelPackets >= 3)
                {
                    const int previousDominantChannel = m_smoothedDominantChannel;
                    m_smoothedDominantChannel = packetDominantChannel;
                    m_pendingDominantChannel = -1;
                    m_pendingDominantChannelPackets = 0;
                    if (m_lastDominantChannelLogAtMs <= 0
                        || (nowMs - m_lastDominantChannelLogAtMs) >= kChunkDiagnosticIntervalMs)
                    {
                        m_lastDominantChannelLogAtMs = nowMs;
                        logInfo(QStringLiteral("Audio"),
                                QStringLiteral("LOOPBACK_MONO_STRATEGY strategy=dominant_biased_smoothed endpoint='%1' previous_channel=%2 new_channel=%3 channels=%4 reason=hysteresis_switch")
                                    .arg(m_deviceName,
                                         QString::number(previousDominantChannel),
                                         QString::number(m_smoothedDominantChannel),
                                         QString::number(parsedFormat.channels)));
                    }
                }
            }
            else
            {
                m_pendingDominantChannel = -1;
                m_pendingDominantChannelPackets = 0;
            }
            for (UINT32 frameIndex = 0; frameIndex < numFrames; ++frameIndex)
            {
                const BYTE *frame = data + (frameIndex * bytesPerFrame);
                const float monoSample = mixFrameToMono(frame, parsedFormat, m_smoothedDominantChannel);
                chunkPeakAbs = qMax(chunkPeakAbs, static_cast<float>(std::fabs(monoSample)));
                chunk.samples.append(monoSample);
            }
        }

        hr = m_captureClient->ReleaseBuffer(numFrames);
        if (FAILED(hr))
        {
            scheduleRecovery(QStringLiteral("ReleaseBuffer failed: %1").arg(hresultString(hr)));
            return;
        }

        const qint64 chunkNowMs = currentWallClockMs();
        if (m_generalModeFrontendEnabled)
        {
            const AudioInputNormalizationStats frontendStats = m_inputNormalizer.process(&chunk.samples,
                                                                                         chunk.sampleRate,
                                                                                         1);
            chunkPeakAbs = static_cast<float>(frontendStats.normalizedPeak);

            if (m_lastGeneralFrontendDiagnosticAtMs <= 0
                || (chunkNowMs - m_lastGeneralFrontendDiagnosticAtMs) >= kChunkDiagnosticIntervalMs)
            {
                m_lastGeneralFrontendDiagnosticAtMs = chunkNowMs;
                logInfo(QStringLiteral("Audio"),
                        QStringLiteral("LOW_VOLUME_AUDIO_FRONTEND scenario=general mode=general backend=general_desktop_loopback endpoint='%1' packet_count=%2 frames=%3 raw_rms=%4 raw_peak=%5 raw_dbfs=%6 applied_gain_db=%7 normalized_rms=%8 normalized_peak=%9 clipping_events=%10 decision=%11 reason=%12")
                            .arg(m_deviceName)
                            .arg(frontendStats.packetCount)
                            .arg(frontendStats.frameCount)
                            .arg(frontendStats.rawRms, 0, 'f', 6)
                            .arg(frontendStats.rawPeak, 0, 'f', 6)
                            .arg(frontendStats.rawDbfs, 0, 'f', 2)
                            .arg(frontendStats.appliedGainDb, 0, 'f', 2)
                            .arg(frontendStats.normalizedRms, 0, 'f', 6)
                            .arg(frontendStats.normalizedPeak, 0, 'f', 6)
                            .arg(frontendStats.clippingEvents)
                            .arg(frontendStats.decision,
                                 frontendStats.reason));
                PipelineDiagnostics::logEvent(QStringLiteral("low_volume_audio_frontend"),
                                              {
                                                  {QStringLiteral("scenario"), QStringLiteral("general")},
                                                  {QStringLiteral("mode"), QStringLiteral("general")},
                                                  {QStringLiteral("backend"), QStringLiteral("general_desktop_loopback")},
                                                  {QStringLiteral("endpoint_name"), m_deviceName},
                                                  {QStringLiteral("packet_count"), frontendStats.packetCount},
                                                  {QStringLiteral("frames"), frontendStats.frameCount},
                                                  {QStringLiteral("raw_rms"), frontendStats.rawRms},
                                                  {QStringLiteral("raw_peak"), frontendStats.rawPeak},
                                                  {QStringLiteral("raw_dbfs"), frontendStats.rawDbfs},
                                                  {QStringLiteral("applied_gain_db"), frontendStats.appliedGainDb},
                                                  {QStringLiteral("normalized_rms"), frontendStats.normalizedRms},
                                                  {QStringLiteral("normalized_peak"), frontendStats.normalizedPeak},
                                                  {QStringLiteral("clipping_events"), frontendStats.clippingEvents},
                                                  {QStringLiteral("decision"), frontendStats.decision},
                                                  {QStringLiteral("reason"), frontendStats.reason}
                                              });
            }
        }
        m_lastPacketAtMs = chunkNowMs;
        if (!chunk.isSilent && chunkPeakAbs >= kNearSilentPeakThreshold)
        {
            m_lastAudibleChunkAtMs = chunkNowMs;
        }
        if (numFrames == 0 || chunk.samples.isEmpty())
        {
            if (m_lastEmptyChunkDiagnosticAtMs <= 0
                || (chunkNowMs - m_lastEmptyChunkDiagnosticAtMs) >= kChunkDiagnosticIntervalMs)
            {
                m_lastEmptyChunkDiagnosticAtMs = chunkNowMs;
                const qint64 elapsedMs = m_captureStartedAtMs > 0 ? qMax<qint64>(0, chunkNowMs - m_captureStartedAtMs) : -1;
                logWarning(QStringLiteral("Audio"),
                           QStringLiteral("LOOPBACK_EMPTY_CHUNK device=%1 elapsed_ms=%2 packet_frames=%3 flags=0x%4")
                               .arg(m_deviceName)
                               .arg(elapsedMs)
                               .arg(numFrames)
                               .arg(QString::number(static_cast<qulonglong>(flags), 16)));
            }
        }
        else
        {
            m_lastNonEmptyChunkAtMs = chunkNowMs;
            const qint64 elapsedMs = m_captureStartedAtMs > 0 ? qMax<qint64>(0, chunkNowMs - m_captureStartedAtMs) : -1;
            if (chunk.isSilent || chunkPeakAbs < kNearSilentPeakThreshold)
            {
                if (m_lastSilentChunkDiagnosticAtMs <= 0
                    || (chunkNowMs - m_lastSilentChunkDiagnosticAtMs) >= kChunkDiagnosticIntervalMs)
                {
                    m_lastSilentChunkDiagnosticAtMs = chunkNowMs;
                    logDebug(QStringLiteral("Audio"),
                             QStringLiteral("LOOPBACK_CHUNK_SILENT device=%1 elapsed_ms=%2 frames=%3 peak_abs=%4 flag_silent=%5")
                                 .arg(m_deviceName)
                                 .arg(elapsedMs)
                                 .arg(numFrames)
                                 .arg(chunkPeakAbs, 0, 'f', 4)
                                 .arg(chunk.isSilent ? 1 : 0));
                }
            }
            else if (m_lastActiveChunkDiagnosticAtMs <= 0
                     || (chunkNowMs - m_lastActiveChunkDiagnosticAtMs) >= kChunkDiagnosticIntervalMs)
            {
                m_lastActiveChunkDiagnosticAtMs = chunkNowMs;
                logDebug(QStringLiteral("Audio"),
                         QStringLiteral("LOOPBACK_CHUNK_ACTIVE device=%1 elapsed_ms=%2 frames=%3 peak_abs=%4")
                             .arg(m_deviceName)
                             .arg(elapsedMs)
                             .arg(numFrames)
                             .arg(chunkPeakAbs, 0, 'f', 4));
            }
        }

        emit audioChunkReady(chunk);
        evaluateEndpointSwitch();

        hr = m_captureClient->GetNextPacketSize(&packetLength);
        if (FAILED(hr))
        {
            scheduleRecovery(QStringLiteral("Packet read failed: %1").arg(hresultString(hr)));
            return;
        }
    }
}

void WasapiLoopbackCapture::restart()
{
    if (!m_shouldRun)
    {
        return;
    }

    m_recoveryScheduled = false;
    shutdownCapture();
    if (!initializeCapture())
    {
        scheduleRecovery(QStringLiteral("Restart failed"));
    }
}

bool WasapiLoopbackCapture::initializeCapture()
{
    shutdownCapture();
    resetPacketDiagnostics();

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&m_enumerator));
    if (FAILED(hr) || m_enumerator == nullptr)
    {
        emit statusChanged(ServiceState::Error, QStringLiteral("Default render device unavailable"));
        emit errorOccurred(QStringLiteral("Failed to create MMDeviceEnumerator: %1").arg(hresultString(hr)));
        return false;
    }

    m_notificationClient = new AudioNotificationClient(this);
    hr = m_enumerator->RegisterEndpointNotificationCallback(m_notificationClient);
    if (FAILED(hr))
    {
        m_notificationClient->Release();
        m_notificationClient = nullptr;
    }

    const QVector<EndpointCandidate> candidates = enumerateRenderEndpointCandidates(m_enumerator);
    if (candidates.isEmpty())
    {
        emit statusChanged(ServiceState::Error, QStringLiteral("No default render device"));
        emit errorOccurred(QStringLiteral("Unable to find an active render endpoint for system audio capture."));
        return false;
    }

    for (const EndpointCandidate &candidate : candidates)
    {
        logEndpointCandidate(candidate, QStringLiteral("SYSTEM_AUDIO_ENDPOINT_CANDIDATE"));
    }

    const EndpointCandidate selected = candidates.constFirst();
    m_device = selected.device.Get();
    if (m_device == nullptr)
    {
        emit statusChanged(ServiceState::Error, QStringLiteral("No render device"));
        emit errorOccurred(QStringLiteral("Selected render endpoint is unavailable."));
        return false;
    }
    m_device->AddRef();

    m_deviceName = selected.name;
    m_deviceId = selected.id;
    m_deviceRole = selected.role;
    m_deviceSelectionReason = selected.reason;
    m_endpointSwitchScheduled = false;
    emit audioDeviceChanged(m_deviceName);
    m_captureStartedAtMs = currentWallClockMs();
    m_lastAudibleChunkAtMs = 0;
    if (m_generalModeFrontendEnabled)
    {
        logInfo(QStringLiteral("Audio"),
                QStringLiteral("GENERAL_MODE_ENDPOINT_SELECTED endpoint='%1' endpoint_id='%2' role='%3' reason=%4 frontend=bounded_gain endpoint_peak=%5 session_peak=%6 active_sessions=%7 audible_sessions=%8")
                    .arg(m_deviceName,
                         m_deviceId,
                         m_deviceRole,
                         m_deviceSelectionReason,
                         QString::number(selected.endpointPeak, 'f', 5),
                         QString::number(selected.sessionPeak, 'f', 5),
                         QString::number(selected.activeSessionCount),
                         QString::number(selected.audibleSessionCount)));
    }

    hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&m_audioClient));
    if (FAILED(hr) || m_audioClient == nullptr)
    {
        emit errorOccurred(QStringLiteral("Unable to activate IAudioClient: %1").arg(hresultString(hr)));
        return false;
    }

    hr = m_audioClient->GetMixFormat(&m_mixFormat);
    if (FAILED(hr) || m_mixFormat == nullptr)
    {
        emit errorOccurred(QStringLiteral("Unable to read device mix format: %1").arg(hresultString(hr)));
        return false;
    }
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GENERAL_MODE_CAPTURE_FORMAT endpoint='%1' endpoint_id='%2' role='%3' mix='%4'")
                .arg(m_deviceName, m_deviceId, m_deviceRole, formatDescription(m_mixFormat)));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("AUDIO_ENDPOINT_SOURCE_DIAGNOSTIC source=desktop_loopback endpoint='%1' endpoint_id='%2' role='%3' score=%4 selection_reason=%5 endpoint_peak=%6 session_peak=%7 active_sessions=%8 audible_sessions=%9 process_specific_capture=false foreground_context_binding=heuristic_not_audio_bound mono_strategy=dominant_biased_smoothed warning=foreground_game_and_audio_endpoint_relation_unproven")
                .arg(m_deviceName,
                     m_deviceId,
                     m_deviceRole,
                     QString::number(selected.score),
                     m_deviceSelectionReason,
                     QString::number(selected.endpointPeak, 'f', 5),
                     QString::number(selected.sessionPeak, 'f', 5),
                     QString::number(selected.activeSessionCount),
                     QString::number(selected.audibleSessionCount)));
    logWarning(QStringLiteral("Audio"),
               QStringLiteral("GAME_AUDIO_SESSION_UNCONFIRMED source=desktop_loopback process_specific_capture=false foreground_context_binding=heuristic_not_audio_bound"));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("AUDIO_CONTEXT_HEURISTIC_CONFIRMED_VISIBLE source_label='System Audio / WASAPI Loopback' foreground_context='heuristic'"));
    PipelineDiagnostics::logEvent(QStringLiteral("audio_endpoint_source_diagnostic"),
                                  {
                                      {QStringLiteral("source"), QStringLiteral("desktop_loopback")},
                                      {QStringLiteral("endpoint_name"), m_deviceName},
                                      {QStringLiteral("endpoint_id"), m_deviceId},
                                      {QStringLiteral("role"), m_deviceRole},
                                      {QStringLiteral("score"), selected.score},
                                      {QStringLiteral("selection_reason"), m_deviceSelectionReason},
                                      {QStringLiteral("endpoint_peak"), selected.endpointPeak},
                                      {QStringLiteral("session_peak"), selected.sessionPeak},
                                      {QStringLiteral("active_sessions"), selected.activeSessionCount},
                                      {QStringLiteral("audible_sessions"), selected.audibleSessionCount},
                                      {QStringLiteral("process_specific_capture"), false},
                                      {QStringLiteral("foreground_context_binding"), QStringLiteral("heuristic_not_audio_bound")},
                                      {QStringLiteral("mono_strategy"), QStringLiteral("dominant_biased_smoothed")}
                                  });

    hr = m_audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                   AUDCLNT_STREAMFLAGS_LOOPBACK,
                                   0,
                                   0,
                                   m_mixFormat,
                                   nullptr);
    if (FAILED(hr))
    {
        emit errorOccurred(QStringLiteral("WASAPI loopback initialization failed: %1").arg(hresultString(hr)));
        return false;
    }

    hr = m_audioClient->GetService(IID_PPV_ARGS(&m_captureClient));
    if (FAILED(hr) || m_captureClient == nullptr)
    {
        emit errorOccurred(QStringLiteral("Unable to acquire capture client: %1").arg(hresultString(hr)));
        return false;
    }

    hr = m_audioClient->Start();
    if (FAILED(hr))
    {
        emit errorOccurred(QStringLiteral("Failed to start loopback stream: %1").arg(hresultString(hr)));
        return false;
    }

    REFERENCE_TIME defaultPeriod = 0;
    m_audioClient->GetDevicePeriod(&defaultPeriod, nullptr);
    const int pollIntervalMs = qBound(5, static_cast<int>(defaultPeriod / 10000 / 2), 20);

    if (m_pollTimer == nullptr)
    {
        m_pollTimer = new QTimer(this);
        m_pollTimer->setTimerType(Qt::PreciseTimer);
        connect(m_pollTimer, &QTimer::timeout, this, &WasapiLoopbackCapture::pollAudio);
    }
    m_pollTimer->start(pollIntervalMs);

    emit statusChanged(ServiceState::Running, QStringLiteral("Capturing %1").arg(m_deviceName));
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_SOURCE_REGISTERED] source_id=%1 type=%2 sample_rate=%3 channel_count=%4 buffer_size=%5 device_name='%6'")
                .arg(m_sourceId,
                     m_sourceType,
                     QString::number(m_mixFormat != nullptr ? m_mixFormat->nSamplesPerSec : 0),
                     QString::number(1),
                     QStringLiteral("dynamic"),
                     m_deviceName));
    logInfo(QStringLiteral("Audio"), QStringLiteral("WASAPI loopback capture started on %1").arg(m_deviceName));
    logDebug(QStringLiteral("Audio"),
             QStringLiteral("LOOPBACK_STARTED_WAITING_FOR_FRAMES device=%1")
                 .arg(m_deviceName));
    return true;
}

void WasapiLoopbackCapture::shutdownCapture()
{
    if (m_pollTimer != nullptr)
    {
        m_pollTimer->stop();
    }

    if (m_audioClient != nullptr)
    {
        m_audioClient->Stop();
    }

    if (m_enumerator != nullptr && m_notificationClient != nullptr)
    {
        m_enumerator->UnregisterEndpointNotificationCallback(m_notificationClient);
        m_notificationClient->Release();
        m_notificationClient = nullptr;
    }

    if (m_captureClient != nullptr)
    {
        m_captureClient->Release();
        m_captureClient = nullptr;
    }

    if (m_audioClient != nullptr)
    {
        m_audioClient->Release();
        m_audioClient = nullptr;
    }

    if (m_device != nullptr)
    {
        m_device->Release();
        m_device = nullptr;
    }

    if (m_enumerator != nullptr)
    {
        m_enumerator->Release();
        m_enumerator = nullptr;
    }

    if (m_mixFormat != nullptr)
    {
        CoTaskMemFree(m_mixFormat);
        m_mixFormat = nullptr;
    }

    m_deviceId.clear();
    m_deviceRole.clear();
    m_deviceSelectionReason.clear();
}

void WasapiLoopbackCapture::scheduleEndpointSwitch(const QString &reason)
{
    if (!m_shouldRun || m_endpointSwitchScheduled)
    {
        return;
    }

    m_endpointSwitchScheduled = true;
    logWarning(QStringLiteral("Audio"), QStringLiteral("Scheduling system audio endpoint switch: %1").arg(reason));
    emit statusChanged(ServiceState::Starting, QStringLiteral("Switching system audio endpoint"));
    QTimer::singleShot(250, this, &WasapiLoopbackCapture::restart);
}

void WasapiLoopbackCapture::evaluateEndpointSwitch()
{
    if (!m_shouldRun || m_endpointSwitchScheduled || m_enumerator == nullptr || m_deviceId.trimmed().isEmpty())
    {
        return;
    }

    const qint64 nowMs = currentWallClockMs();
    if (m_lastEndpointScanAtMs > 0 && (nowMs - m_lastEndpointScanAtMs) < kEndpointRescanIntervalMs)
    {
        return;
    }
    m_lastEndpointScanAtMs = nowMs;

    const qint64 activeReferenceMs = m_lastAudibleChunkAtMs > 0 ? m_lastAudibleChunkAtMs : m_firstPacketAtMs;
    const bool currentRecentlyAudible = activeReferenceMs > 0 && (nowMs - activeReferenceMs) < kEndpointSwitchQuietMs;
    if (currentRecentlyAudible)
    {
        return;
    }

    const QVector<EndpointCandidate> candidates = enumerateRenderEndpointCandidates(m_enumerator);
    if (candidates.isEmpty())
    {
        return;
    }

    const EndpointCandidate best = candidates.constFirst();
    if (best.id == m_deviceId
        || best.endpointPeak < kEndpointSwitchPeakThreshold
        || best.score < 220)
    {
        return;
    }

    logWarning(QStringLiteral("Audio"),
               QStringLiteral("SYSTEM_AUDIO_ROUTING_MISMATCH captured_endpoint='%1' captured_endpoint_id='%2' captured_role='%3' active_endpoint='%4' active_endpoint_id='%5' active_role='%6' active_peak=%7 active_session_peak=%8 active_sessions=%9 reason=%10")
                   .arg(m_deviceName,
                        m_deviceId,
                        m_deviceRole,
                        best.name,
                        best.id,
                        best.role,
                        QString::number(best.endpointPeak, 'f', 5),
                        QString::number(best.sessionPeak, 'f', 5),
                        QString::number(best.activeSessionCount),
                        best.reason));
    logEndpointCandidate(best, QStringLiteral("SYSTEM_AUDIO_ROUTING_MISMATCH_ACTIVE"));

    scheduleEndpointSwitch(QStringLiteral("active audio moved from '%1' to '%2'").arg(m_deviceName, best.name));
}

void WasapiLoopbackCapture::scheduleRecovery(const QString &reason)
{
    if (!m_shouldRun)
    {
        return;
    }

    emit statusChanged(ServiceState::Error, reason);
    emit errorOccurred(reason);

    if (m_recoveryScheduled)
    {
        return;
    }

    m_recoveryScheduled = true;
    logWarning(QStringLiteral("Audio"), QStringLiteral("Scheduling loopback recovery: %1").arg(reason));
    QTimer::singleShot(1500, this, &WasapiLoopbackCapture::restart);
}

QString WasapiLoopbackCapture::readDeviceName() const
{
    return ::readDeviceName(m_device);
}
