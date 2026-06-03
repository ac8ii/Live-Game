#include "audio/game_audio_session_tracker.h"

#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>

#include "core/logging.h"

#include <Audiopolicy.h>
#include <Mmdeviceapi.h>
#include <Propvarutil.h>
#include <propkeydef.h>
#include <QtCore/qt_windows.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <string>
#include <utility>

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace
{

QString hresultString(const HRESULT hr)
{
    return QStringLiteral("HRESULT 0x%1").arg(QString::number(static_cast<qulonglong>(hr), 16));
}

QString disconnectReasonLabel(const AudioSessionDisconnectReason reason)
{
    switch (reason)
    {
    case DisconnectReasonDeviceRemoval:
        return QStringLiteral("device_removal");
    case DisconnectReasonServerShutdown:
        return QStringLiteral("server_shutdown");
    case DisconnectReasonFormatChanged:
        return QStringLiteral("format_changed");
    case DisconnectReasonSessionLogoff:
        return QStringLiteral("session_logoff");
    case DisconnectReasonSessionDisconnected:
        return QStringLiteral("session_disconnected");
    case DisconnectReasonExclusiveModeOverride:
        return QStringLiteral("exclusive_mode_override");
    }

    return QStringLiteral("unknown");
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

QString readDeviceName(IMMDevice *device)
{
    if (device == nullptr)
    {
        return QStringLiteral("Unknown game audio device");
    }

    ComPtr<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &properties)))
    {
        return QStringLiteral("Unknown game audio device");
    }

    PROPVARIANT value;
    PropVariantInit(&value);
    QString name = QStringLiteral("Unknown game audio device");
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
    {
        name = QString::fromWCharArray(value.pwszVal);
    }
    PropVariantClear(&value);
    return name;
}

QString normalizeSessionKey(const QString &instanceIdentifier,
                            const QString &sessionIdentifier,
                            const quint32 processId)
{
    if (!instanceIdentifier.trimmed().isEmpty())
    {
        return instanceIdentifier.trimmed();
    }
    if (!sessionIdentifier.trimmed().isEmpty())
    {
        return sessionIdentifier.trimmed();
    }
    return QStringLiteral("pid:%1").arg(processId);
}

class SessionNotificationClient;
class SessionEventsClient;
class DeviceNotificationClient;

} // namespace

struct GameAudioSessionTrackerPrivate
{
    struct TrackedSession
    {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> control2;
        ComPtr<IAudioSessionEvents> events;
        GameAudioSessionInfo info;
    };

    QMutex mutex;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioSessionManager2> sessionManager;
    ComPtr<IAudioSessionNotification> sessionNotification;
    ComPtr<IMMNotificationClient> deviceNotification;
    QHash<QString, TrackedSession *> sessions;
    QVector<GameAudioSessionEvent> pendingEvents;
    QString deviceName = QStringLiteral("Unknown game audio device");
    bool deviceRefreshRequested = false;

    ~GameAudioSessionTrackerPrivate()
    {
        clearSessions();
    }

    void clearSessions()
    {
        for (auto it = sessions.begin(); it != sessions.end(); ++it)
        {
            TrackedSession *trackedSession = it.value();
            if (trackedSession != nullptr && trackedSession->control != nullptr && trackedSession->events != nullptr)
            {
                trackedSession->control->UnregisterAudioSessionNotification(trackedSession->events.Get());
            }
            delete trackedSession;
        }
        sessions.clear();
    }

    void appendEvent(const QString &marker,
                     const quint32 processId,
                     const QString &executablePath,
                     const QString &detail)
    {
        pendingEvents.append(GameAudioSessionEvent{marker, processId, executablePath, detail});
    }

    void updateSessionState(const QString &key, const AudioSessionState state)
    {
        QMutexLocker locker(&mutex);
        TrackedSession *trackedSession = sessions.value(key, nullptr);
        if (trackedSession == nullptr)
        {
            return;
        }

        trackedSession->info.active = state == AudioSessionStateActive;
        trackedSession->info.disconnected = false;
        trackedSession->info.disconnectReason.clear();
    }

    void markSessionDisconnected(const QString &key, const AudioSessionDisconnectReason reason)
    {
        QMutexLocker locker(&mutex);
        TrackedSession *trackedSession = sessions.value(key, nullptr);
        if (trackedSession == nullptr)
        {
            return;
        }

        trackedSession->info.active = false;
        trackedSession->info.disconnected = true;
        trackedSession->info.disconnectReason = disconnectReasonLabel(reason);
        appendEvent(QStringLiteral("GAME_AUDIO_SESSION_DISCONNECTED"),
                    trackedSession->info.processId,
                    trackedSession->info.executablePath,
                    trackedSession->info.disconnectReason);
    }

    void requestDeviceRefresh()
    {
        QMutexLocker locker(&mutex);
        deviceRefreshRequested = true;
    }

    void trackSession(IAudioSessionControl *sessionControl);
};

namespace
{

class SessionNotificationClient final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IAudioSessionNotification>
{
public:
    explicit SessionNotificationClient(GameAudioSessionTrackerPrivate *owner)
        : m_owner(owner)
    {
    }

    IFACEMETHODIMP OnSessionCreated(IAudioSessionControl *newSession) override
    {
        if (m_owner == nullptr || newSession == nullptr)
        {
            return S_OK;
        }

        m_owner->trackSession(newSession);
        return S_OK;
    }

    GameAudioSessionTrackerPrivate *m_owner = nullptr;
};

class SessionEventsClient final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IAudioSessionEvents>
{
public:
    SessionEventsClient(GameAudioSessionTrackerPrivate *owner, QString key)
        : m_owner(owner)
        , m_key(std::move(key))
    {
    }

    IFACEMETHODIMP OnDisplayNameChanged(LPCWSTR, LPCGUID) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnIconPathChanged(LPCWSTR, LPCGUID) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnSimpleVolumeChanged(float, BOOL, LPCGUID) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnChannelVolumeChanged(DWORD, float[], DWORD, LPCGUID) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnGroupingParamChanged(LPCGUID, LPCGUID) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnStateChanged(AudioSessionState newState) override
    {
        if (m_owner != nullptr)
        {
            m_owner->updateSessionState(m_key, newState);
        }
        return S_OK;
    }

    IFACEMETHODIMP OnSessionDisconnected(AudioSessionDisconnectReason disconnectReason) override
    {
        if (m_owner != nullptr)
        {
            m_owner->markSessionDisconnected(m_key, disconnectReason);
        }
        return S_OK;
    }

private:
    GameAudioSessionTrackerPrivate *m_owner = nullptr;
    QString m_key;
};

class DeviceNotificationClient final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMMNotificationClient>
{
public:
    explicit DeviceNotificationClient(GameAudioSessionTrackerPrivate *owner)
        : m_owner(owner)
    {
    }

    IFACEMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (m_owner != nullptr && flow == eRender && (role == eConsole || role == eMultimedia))
        {
            m_owner->requestDeviceRefresh();
        }
        return S_OK;
    }

    IFACEMETHODIMP OnDeviceAdded(LPCWSTR) override
    {
        return S_OK;
    }

    IFACEMETHODIMP OnDeviceRemoved(LPCWSTR) override
    {
        if (m_owner != nullptr)
        {
            m_owner->requestDeviceRefresh();
        }
        return S_OK;
    }

    IFACEMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        if (m_owner != nullptr)
        {
            m_owner->requestDeviceRefresh();
        }
        return S_OK;
    }

    IFACEMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
    {
        return S_OK;
    }

private:
    GameAudioSessionTrackerPrivate *m_owner = nullptr;
};

QString sessionIdentifier(IAudioSessionControl2 *control2)
{
    LPWSTR value = nullptr;
    QString identifier;
    if (control2 != nullptr && SUCCEEDED(control2->GetSessionIdentifier(&value)) && value != nullptr)
    {
        identifier = QString::fromWCharArray(value);
        CoTaskMemFree(value);
    }
    return identifier.trimmed();
}

QString sessionInstanceIdentifier(IAudioSessionControl2 *control2)
{
    LPWSTR value = nullptr;
    QString identifier;
    if (control2 != nullptr && SUCCEEDED(control2->GetSessionInstanceIdentifier(&value)) && value != nullptr)
    {
        identifier = QString::fromWCharArray(value);
        CoTaskMemFree(value);
    }
    return identifier.trimmed();
}

bool isSystemSoundsSession(IAudioSessionControl2 *control2)
{
    return control2 != nullptr && control2->IsSystemSoundsSession() == S_OK;
}

} // namespace

void GameAudioSessionTrackerPrivate::trackSession(IAudioSessionControl *sessionControl)
{
    if (sessionControl == nullptr)
    {
        return;
    }

    ComPtr<IAudioSessionControl> control = sessionControl;
    ComPtr<IAudioSessionControl2> control2;
    if (FAILED(control.As(&control2)) || control2 == nullptr)
    {
        return;
    }

    DWORD processId = 0;
    control2->GetProcessId(&processId);

    AudioSessionState state = AudioSessionStateInactive;
    control->GetState(&state);

    const QString sessionId = sessionIdentifier(control2.Get());
    const QString instanceId = sessionInstanceIdentifier(control2.Get());
    const QString key = normalizeSessionKey(instanceId, sessionId, processId);

    auto *trackedSession = new TrackedSession;
    trackedSession->control = control;
    trackedSession->control2 = control2;
    if (auto events = Microsoft::WRL::Make<SessionEventsClient>(this, key))
    {
        events.As(&trackedSession->events);
    }
    trackedSession->info.processId = processId;
    trackedSession->info.executablePath = queryProcessPath(processId);
    trackedSession->info.sessionIdentifier = sessionId;
    trackedSession->info.sessionInstanceIdentifier = instanceId;
    trackedSession->info.active = state == AudioSessionStateActive;
    trackedSession->info.systemSounds = isSystemSoundsSession(control2.Get());

    if (trackedSession->events != nullptr)
    {
        control->RegisterAudioSessionNotification(trackedSession->events.Get());
    }

    QMutexLocker locker(&mutex);
    if (sessions.contains(key))
    {
        TrackedSession *existingSession = sessions.take(key);
        if (existingSession != nullptr && existingSession->control != nullptr && existingSession->events != nullptr)
        {
            existingSession->control->UnregisterAudioSessionNotification(existingSession->events.Get());
        }
        delete existingSession;
    }
    sessions.insert(key, trackedSession);
}

GameAudioSessionTracker::GameAudioSessionTracker()
    : d(new GameAudioSessionTrackerPrivate)
{
}

GameAudioSessionTracker::~GameAudioSessionTracker()
{
    stop();
    delete d;
    d = nullptr;
}

bool GameAudioSessionTracker::start(QString *errorMessage)
{
    return refresh(errorMessage);
}

bool GameAudioSessionTracker::refresh(QString *errorMessage)
{
    stop();

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d->enumerator));
    if (FAILED(hr) || d->enumerator == nullptr)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to create MMDeviceEnumerator: %1").arg(hresultString(hr));
        }
        return false;
    }

    if (auto deviceNotification = Microsoft::WRL::Make<DeviceNotificationClient>(d))
    {
        deviceNotification.As(&d->deviceNotification);
        d->enumerator->RegisterEndpointNotificationCallback(d->deviceNotification.Get());
    }

    hr = d->enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &d->device);
    if (FAILED(hr) || d->device == nullptr)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open default render endpoint: %1").arg(hresultString(hr));
        }
        return false;
    }

    d->deviceName = readDeviceName(d->device.Get());

    hr = d->device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(d->sessionManager.GetAddressOf()));
    if (FAILED(hr) || d->sessionManager == nullptr)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to activate IAudioSessionManager2: %1").arg(hresultString(hr));
        }
        return false;
    }

    if (auto sessionNotification = Microsoft::WRL::Make<SessionNotificationClient>(d))
    {
        sessionNotification.As(&d->sessionNotification);
        d->sessionManager->RegisterSessionNotification(d->sessionNotification.Get());
    }

    ComPtr<IAudioSessionEnumerator> sessionEnumerator;
    hr = d->sessionManager->GetSessionEnumerator(&sessionEnumerator);
    if (FAILED(hr) || sessionEnumerator == nullptr)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to enumerate audio sessions: %1").arg(hresultString(hr));
        }
        return false;
    }

    int sessionCount = 0;
    hr = sessionEnumerator->GetCount(&sessionCount);
    if (FAILED(hr))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to query audio session count: %1").arg(hresultString(hr));
        }
        return false;
    }

    for (int index = 0; index < sessionCount; ++index)
    {
        ComPtr<IAudioSessionControl> sessionControl;
        hr = sessionEnumerator->GetSession(index, &sessionControl);
        if (FAILED(hr) || sessionControl == nullptr)
        {
            continue;
        }

        d->trackSession(sessionControl.Get());
    }

    d->deviceRefreshRequested = false;
    return true;
}

void GameAudioSessionTracker::stop()
{
    if (d == nullptr)
    {
        return;
    }

    {
        QMutexLocker locker(&d->mutex);
        d->clearSessions();
        d->pendingEvents.clear();
        d->deviceRefreshRequested = false;
    }

    if (d->enumerator != nullptr && d->deviceNotification != nullptr)
    {
        d->enumerator->UnregisterEndpointNotificationCallback(d->deviceNotification.Get());
    }
    if (d->sessionManager != nullptr && d->sessionNotification != nullptr)
    {
        d->sessionManager->UnregisterSessionNotification(d->sessionNotification.Get());
    }

    d->sessionNotification.Reset();
    d->deviceNotification.Reset();
    d->sessionManager.Reset();
    d->device.Reset();
    d->enumerator.Reset();
    d->deviceName = QStringLiteral("Unknown game audio device");
}

QVector<GameAudioSessionInfo> GameAudioSessionTracker::sessions() const
{
    QVector<GameAudioSessionInfo> snapshot;
    if (d == nullptr)
    {
        return snapshot;
    }

    QMutexLocker locker(&d->mutex);
    snapshot.reserve(d->sessions.size());
    for (auto it = d->sessions.cbegin(); it != d->sessions.cend(); ++it)
    {
        if (it.value() != nullptr)
        {
            snapshot.append(it.value()->info);
        }
    }
    return snapshot;
}

QVector<GameAudioSessionEvent> GameAudioSessionTracker::takeEvents()
{
    QVector<GameAudioSessionEvent> events;
    if (d == nullptr)
    {
        return events;
    }

    QMutexLocker locker(&d->mutex);
    events = d->pendingEvents;
    d->pendingEvents.clear();
    return events;
}

bool GameAudioSessionTracker::takeDeviceRefreshRequested()
{
    if (d == nullptr)
    {
        return false;
    }

    QMutexLocker locker(&d->mutex);
    const bool requested = d->deviceRefreshRequested;
    d->deviceRefreshRequested = false;
    return requested;
}

QString GameAudioSessionTracker::deviceName() const
{
    if (d == nullptr)
    {
        return QStringLiteral("Unknown game audio device");
    }

    QMutexLocker locker(&d->mutex);
    return d->deviceName;
}
