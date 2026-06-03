#include "audio/process_loopback_capture.h"

#include <QDateTime>
#include <QFileInfo>
#include <QList>
#include <QStringList>

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/audio_frontend_analyzer.h"
#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace
{

constexpr qint64 kNoPacketStarvationThresholdMs = 8000;
constexpr qint64 kFrontendDiagnosticIntervalMs = 4000;

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString hresultString(const HRESULT hr)
{
    return QStringLiteral("HRESULT 0x%1").arg(QString::number(static_cast<qulonglong>(hr), 16));
}

bool isUnsupportedActivationHr(const HRESULT hr)
{
    return hr == E_INVALIDARG
        || hr == E_NOTIMPL
        || hr == REGDB_E_CLASSNOTREG
        || hr == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)
        || hr == AUDCLNT_E_ENDPOINT_CREATE_FAILED;
}

bool isRecoverableStreamHr(const HRESULT hr)
{
    return hr == AUDCLNT_E_DEVICE_INVALIDATED
        || hr == AUDCLNT_E_RESOURCES_INVALIDATED
        || hr == AUDCLNT_E_SERVICE_NOT_RUNNING
        || hr == AUDCLNT_E_BUFFER_ERROR;
}

struct CaptureFormat
{
    bool valid = false;
    bool isFloat = false;
    int bitsPerSample = 0;
    int channels = 0;
    int blockAlign = 0;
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

float mixFrameToMono(const BYTE *frame, const CaptureFormat &format)
{
    if (format.channels <= 1)
    {
        return readChannelSample(frame, 0, format);
    }

    float sum = 0.0f;
    float dominant = 0.0f;
    float dominantAbs = 0.0f;
    float secondaryAbs = 0.0f;
    for (int channel = 0; channel < format.channels; ++channel)
    {
        const float sample = readChannelSample(frame, channel, format);
        const float sampleAbs = static_cast<float>(std::fabs(sample));
        sum += sample;
        if (sampleAbs > dominantAbs)
        {
            secondaryAbs = dominantAbs;
            dominantAbs = sampleAbs;
            dominant = sample;
        }
        else
        {
            secondaryAbs = qMax(secondaryAbs, sampleAbs);
        }
    }

    if (dominantAbs >= 0.002f && dominantAbs > secondaryAbs * 1.6f)
    {
        return dominant;
    }

    return sum / static_cast<float>(format.channels);
}

WAVEFORMATEXTENSIBLE buildCandidateFormat(const int sampleRate,
                                          const int channels,
                                          const int bitsPerSample,
                                          const bool floatFormat)
{
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = static_cast<WORD>(channels);
    format.Format.nSamplesPerSec = static_cast<DWORD>(sampleRate);
    format.Format.wBitsPerSample = static_cast<WORD>(bitsPerSample);
    format.Format.nBlockAlign = static_cast<WORD>(channels * bitsPerSample / 8);
    format.Format.nAvgBytesPerSec = format.Format.nSamplesPerSec * format.Format.nBlockAlign;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = static_cast<WORD>(bitsPerSample);
    format.dwChannelMask = channels >= 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT) : SPEAKER_FRONT_CENTER;
    format.SubFormat = floatFormat ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return format;
}

WAVEFORMATEX *cloneWaveFormat(const WAVEFORMATEX *format)
{
    if (format == nullptr)
    {
        return nullptr;
    }

    const size_t size = sizeof(WAVEFORMATEX) + static_cast<size_t>(format->cbSize);
    auto *copy = static_cast<WAVEFORMATEX *>(CoTaskMemAlloc(size));
    if (copy == nullptr)
    {
        return nullptr;
    }

    std::memcpy(copy, format, size);
    return copy;
}

class ActivateAudioInterfaceCompletionHandler final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler>
{
public:
    ActivateAudioInterfaceCompletionHandler()
    {
        m_completedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~ActivateAudioInterfaceCompletionHandler() override
    {
        if (m_completedEvent != nullptr)
        {
            CloseHandle(m_completedEvent);
            m_completedEvent = nullptr;
        }
    }

    IFACEMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation *activateOperation) override
    {
        if (activateOperation == nullptr)
        {
            m_activationResult = E_POINTER;
            SetEvent(m_completedEvent);
            return S_OK;
        }

        HRESULT activationResult = E_FAIL;
        IUnknown *activatedInterface = nullptr;
        m_activationResult = activateOperation->GetActivateResult(&activationResult, &activatedInterface);
        if (SUCCEEDED(m_activationResult))
        {
            m_activationResult = activationResult;
        }
        if (SUCCEEDED(m_activationResult) && activatedInterface != nullptr)
        {
            m_activatedInterface.Attach(activatedInterface);
        }
        SetEvent(m_completedEvent);
        return S_OK;
    }

    bool wait(const DWORD timeoutMs) const
    {
        return m_completedEvent != nullptr && WaitForSingleObject(m_completedEvent, timeoutMs) == WAIT_OBJECT_0;
    }

    HRESULT activationResult() const
    {
        return m_activationResult;
    }

    IUnknown *activatedInterface() const
    {
        return m_activatedInterface.Get();
    }

private:
    HANDLE m_completedEvent = nullptr;
    HRESULT m_activationResult = E_FAIL;
    ComPtr<IUnknown> m_activatedInterface;
};

} // namespace

struct ProcessLoopbackCapture::Private
{
    QString sourceName;
    quint32 targetProcessId = 0;
    quint32 treeRootProcessId = 0;
    quint64 sequence = 0;
    qint64 captureStartedAtMs = 0;
    qint64 firstPacketAtMs = 0;
    qint64 lastPacketAtMs = 0;
    qint64 lastFrontendDiagnosticAtMs = 0;
    bool quiet = false;
    AudioInputNormalizer inputNormalizer;
    WAVEFORMATEX *mixFormat = nullptr;
    ComPtr<IAudioClient> audioClient;
    ComPtr<IAudioCaptureClient> captureClient;
};

ProcessLoopbackCapture::ProcessLoopbackCapture()
    : d(new Private)
{
}

ProcessLoopbackCapture::~ProcessLoopbackCapture()
{
    stop();
    delete d;
    d = nullptr;
}

ProcessLoopbackCapture::StartResult ProcessLoopbackCapture::start(const GameAudioTargetSelection &selection)
{
    stop();

    StartResult result;
    const quint32 treeRootProcessId = selection.treeRootProcessId != 0
        ? selection.treeRootProcessId
        : selection.processId;
    if (treeRootProcessId == 0)
    {
        result.detail = QStringLiteral("Process-loopback target PID is unavailable.");
        result.recoverable = false;
        return result;
    }

    AUDIOCLIENT_ACTIVATION_PARAMS activationParams{};
    activationParams.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    activationParams.ProcessLoopbackParams.TargetProcessId = treeRootProcessId;
    activationParams.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT activationVariant;
    PropVariantInit(&activationVariant);
    activationVariant.vt = VT_BLOB;
    activationVariant.blob.cbSize = sizeof(activationParams);
    activationVariant.blob.pBlobData = reinterpret_cast<BYTE *>(&activationParams);

    auto completionHandler = Microsoft::WRL::Make<ActivateAudioInterfaceCompletionHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> activationOperation;

    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                             __uuidof(IAudioClient),
                                             &activationVariant,
                                             completionHandler.Get(),
                                             &activationOperation);
    if (FAILED(hr))
    {
        result.detail = QStringLiteral("ActivateAudioInterfaceAsync failed: %1").arg(hresultString(hr));
        result.hresult = hr;
        result.unsupported = isUnsupportedActivationHr(hr);
        result.recoverable = !result.unsupported;
        return result;
    }

    if (!completionHandler->wait(5000))
    {
        result.detail = QStringLiteral("Process-loopback activation timed out.");
        result.recoverable = true;
        return result;
    }

    hr = completionHandler->activationResult();
    if (FAILED(hr) || completionHandler->activatedInterface() == nullptr)
    {
        result.detail = QStringLiteral("Process-loopback activation failed: %1").arg(hresultString(hr));
        result.hresult = hr;
        result.unsupported = isUnsupportedActivationHr(hr);
        result.recoverable = !result.unsupported;
        return result;
    }

    hr = completionHandler->activatedInterface()->QueryInterface(IID_PPV_ARGS(&d->audioClient));
    if (FAILED(hr) || d->audioClient == nullptr)
    {
        result.detail = QStringLiteral("Unable to query IAudioClient from activation result: %1").arg(hresultString(hr));
        result.hresult = hr;
        result.recoverable = true;
        return result;
    }

    WAVEFORMATEX *mixFormat = nullptr;
    hr = d->audioClient->GetMixFormat(&mixFormat);
    if (SUCCEEDED(hr) && mixFormat != nullptr)
    {
        d->mixFormat = mixFormat;
    }

    WAVEFORMATEXTENSIBLE candidateFloat48 = buildCandidateFormat(48000, 2, 32, true);
    WAVEFORMATEXTENSIBLE candidatePcm48 = buildCandidateFormat(48000, 2, 16, false);
    WAVEFORMATEXTENSIBLE candidateFloat44 = buildCandidateFormat(44100, 2, 32, true);
    WAVEFORMATEXTENSIBLE candidatePcm44 = buildCandidateFormat(44100, 2, 16, false);

    QList<const WAVEFORMATEX *> candidateFormats;
    if (d->mixFormat != nullptr)
    {
        candidateFormats.append(d->mixFormat);
    }
    candidateFormats.append(reinterpret_cast<const WAVEFORMATEX *>(&candidateFloat48));
    candidateFormats.append(reinterpret_cast<const WAVEFORMATEX *>(&candidatePcm48));
    candidateFormats.append(reinterpret_cast<const WAVEFORMATEX *>(&candidateFloat44));
    candidateFormats.append(reinterpret_cast<const WAVEFORMATEX *>(&candidatePcm44));

    QStringList initializationErrors;
    bool initialized = false;
    for (const WAVEFORMATEX *candidate : candidateFormats)
    {
        if (candidate == nullptr)
        {
            continue;
        }

        WAVEFORMATEX *closestMatch = nullptr;
        const HRESULT supportHr = d->audioClient->IsFormatSupported(AUDCLNT_SHAREMODE_SHARED, candidate, &closestMatch);
        const WAVEFORMATEX *selectedCandidate = candidate;
        if (supportHr == S_FALSE && closestMatch != nullptr)
        {
            selectedCandidate = closestMatch;
        }
        else if (FAILED(supportHr) && supportHr != AUDCLNT_E_UNSUPPORTED_FORMAT && supportHr != E_NOTIMPL)
        {
            initializationErrors.append(QStringLiteral("IsFormatSupported failed: %1").arg(hresultString(supportHr)));
        }

        hr = d->audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                        AUDCLNT_STREAMFLAGS_LOOPBACK,
                                        0,
                                        0,
                                        selectedCandidate,
                                        nullptr);
        if (SUCCEEDED(hr))
        {
            if (d->mixFormat == nullptr || d->mixFormat != selectedCandidate)
            {
                if (d->mixFormat != nullptr && d->mixFormat != mixFormat)
                {
                    CoTaskMemFree(d->mixFormat);
                }
                d->mixFormat = cloneWaveFormat(selectedCandidate);
            }
            initialized = true;
            if (closestMatch != nullptr)
            {
                CoTaskMemFree(closestMatch);
            }
            break;
        }

        initializationErrors.append(QStringLiteral("Initialize failed: %1").arg(hresultString(hr)));
        if (closestMatch != nullptr)
        {
            CoTaskMemFree(closestMatch);
        }
    }

    if (!initialized || d->mixFormat == nullptr)
    {
        if (mixFormat != nullptr && mixFormat == d->mixFormat)
        {
            d->mixFormat = nullptr;
        }
        if (mixFormat != nullptr)
        {
            CoTaskMemFree(mixFormat);
        }
        result.detail = initializationErrors.isEmpty()
            ? QStringLiteral("Process-loopback stream initialization failed without a supported format.")
            : initializationErrors.join(QStringLiteral(" | "));
        result.hresult = hr;
        result.unsupported = isUnsupportedActivationHr(hr);
        result.recoverable = !result.unsupported || isRecoverableStreamHr(hr);
        return result;
    }

    if (mixFormat != nullptr && d->mixFormat != mixFormat)
    {
        CoTaskMemFree(mixFormat);
    }

    hr = d->audioClient->GetService(IID_PPV_ARGS(&d->captureClient));
    if (FAILED(hr) || d->captureClient == nullptr)
    {
        result.detail = QStringLiteral("Unable to acquire process-loopback capture client: %1").arg(hresultString(hr));
        result.hresult = hr;
        result.recoverable = true;
        return result;
    }

    hr = d->audioClient->Start();
    if (FAILED(hr))
    {
        result.detail = QStringLiteral("Unable to start process-loopback stream: %1").arg(hresultString(hr));
        result.hresult = hr;
        result.recoverable = true;
        return result;
    }

    d->targetProcessId = selection.processId != 0 ? selection.processId : treeRootProcessId;
    d->treeRootProcessId = treeRootProcessId;
    d->sequence = 0;
    d->captureStartedAtMs = currentWallClockMs();
    d->firstPacketAtMs = 0;
    d->lastPacketAtMs = 0;
    d->lastFrontendDiagnosticAtMs = 0;
    d->quiet = false;
    d->inputNormalizer.reset();
    d->sourceName = QStringLiteral("Game audio: %1 (pid %2, tree %3)")
                        .arg(selection.executablePath.trimmed().isEmpty()
                                 ? QStringLiteral("unknown")
                                 : QFileInfo(selection.executablePath).fileName(),
                             QString::number(d->targetProcessId),
                             QString::number(d->treeRootProcessId));

    REFERENCE_TIME defaultPeriod = 0;
    d->audioClient->GetDevicePeriod(&defaultPeriod, nullptr);

    result.success = true;
    result.sourceName = d->sourceName;
    result.pollIntervalMs = qBound(5, static_cast<int>(defaultPeriod / 10000 / 2), 20);
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("[AUDIO_SOURCE_REGISTERED] source_id=game_process_loopback type=loopback sample_rate=%1 channel_count=%2 buffer_size=%3 device_name='%4'")
                .arg(QString::number(d->mixFormat != nullptr ? d->mixFormat->nSamplesPerSec : 0),
                     QString::number(1),
                     QStringLiteral("dynamic"),
                     d->sourceName));
    return result;
}

ProcessLoopbackCapture::PollResult ProcessLoopbackCapture::poll()
{
    PollResult result;
    if (d->captureClient == nullptr || d->audioClient == nullptr || d->mixFormat == nullptr)
    {
        result.success = false;
        result.recoverable = true;
        result.classification = PollClassification::HardFailure;
        result.detail = QStringLiteral("Process-loopback capture is not initialized.");
        return result;
    }

    const CaptureFormat parsedFormat = parseCaptureFormat(d->mixFormat);
    if (!parsedFormat.valid || parsedFormat.channels <= 0)
    {
        result.success = false;
        result.recoverable = true;
        result.classification = PollClassification::HardFailure;
        result.detail = QStringLiteral("Unsupported game audio mix format.");
        return result;
    }

    UINT32 packetLength = 0;
    HRESULT hr = d->captureClient->GetNextPacketSize(&packetLength);
    if (FAILED(hr))
    {
        result.success = false;
        result.recoverable = isRecoverableStreamHr(hr);
        result.classification = PollClassification::HardFailure;
        result.hresult = hr;
        result.detail = QStringLiteral("Unable to query game audio packet size: %1").arg(hresultString(hr));
        return result;
    }

    if (packetLength == 0)
    {
        const qint64 nowMs = currentWallClockMs();
        const qint64 referenceMs = d->lastPacketAtMs > 0
            ? d->lastPacketAtMs
            : d->captureStartedAtMs;
        if (referenceMs > 0
            && (nowMs - referenceMs) >= kNoPacketStarvationThresholdMs)
        {
            result.classification = PollClassification::Quiet;
            result.quietEntered = !d->quiet;
            result.detail = d->lastPacketAtMs > 0
                ? QStringLiteral("Target process tree is quiet; no game audio packets arrived recently.")
                : QStringLiteral("Target process tree has not produced game audio packets yet.");
            d->quiet = true;
        }
        return result;
    }

    if (d->quiet)
    {
        result.quietRecovered = true;
        result.detail = QStringLiteral("Game audio packets resumed after quiet period.");
        d->quiet = false;
    }

    if (d->firstPacketAtMs <= 0)
    {
        d->firstPacketAtMs = currentWallClockMs();
    }
    d->lastPacketAtMs = currentWallClockMs();

    while (packetLength > 0)
    {
        BYTE *data = nullptr;
        UINT32 numFrames = 0;
        DWORD flags = 0;

        hr = d->captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
        if (FAILED(hr))
        {
            result.success = false;
            result.recoverable = isRecoverableStreamHr(hr);
            result.classification = PollClassification::HardFailure;
            result.hresult = hr;
            result.detail = QStringLiteral("Unable to read game audio capture buffer: %1").arg(hresultString(hr));
            return result;
        }

        AudioChunk chunk;
        chunk.sampleRate = d->mixFormat->nSamplesPerSec;
        chunk.channels = 1;
        chunk.sequence = ++d->sequence;
        chunk.isSilent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
        chunk.sourceId = QStringLiteral("game_process_loopback");
        chunk.sourceType = QStringLiteral("loopback");
        chunk.deviceName = d->sourceName;
        chunk.bufferFrames = static_cast<int>(numFrames);
        chunk.samples.reserve(static_cast<int>(numFrames));

        if (chunk.isSilent || data == nullptr)
        {
            chunk.samples.fill(0.0f, static_cast<int>(numFrames));
        }
        else
        {
            for (UINT32 frameIndex = 0; frameIndex < numFrames; ++frameIndex)
            {
                const BYTE *frame = data + (frameIndex * parsedFormat.blockAlign);
                chunk.samples.append(mixFrameToMono(frame, parsedFormat));
            }
        }

        hr = d->captureClient->ReleaseBuffer(numFrames);
        if (FAILED(hr))
        {
            result.success = false;
            result.recoverable = isRecoverableStreamHr(hr);
            result.classification = PollClassification::HardFailure;
            result.hresult = hr;
            result.detail = QStringLiteral("Unable to release game audio capture buffer: %1").arg(hresultString(hr));
            return result;
        }

        const AudioInputNormalizationStats frontendStats = d->inputNormalizer.process(&chunk.samples,
                                                                                       chunk.sampleRate,
                                                                                       1);
        const qint64 chunkNowMs = currentWallClockMs();
        if (d->lastFrontendDiagnosticAtMs <= 0
            || (chunkNowMs - d->lastFrontendDiagnosticAtMs) >= kFrontendDiagnosticIntervalMs)
        {
            d->lastFrontendDiagnosticAtMs = chunkNowMs;
            logInfo(QStringLiteral("Audio"),
                    QStringLiteral("LOW_VOLUME_AUDIO_FRONTEND scenario=game mode=game backend=game_process_loopback endpoint='%1' packet_count=%2 frames=%3 raw_rms=%4 raw_peak=%5 raw_dbfs=%6 applied_gain_db=%7 normalized_rms=%8 normalized_peak=%9 clipping_events=%10 decision=%11 reason=%12")
                        .arg(d->sourceName)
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
                                              {QStringLiteral("scenario"), QStringLiteral("game")},
                                              {QStringLiteral("mode"), QStringLiteral("game")},
                                              {QStringLiteral("backend"), QStringLiteral("game_process_loopback")},
                                              {QStringLiteral("endpoint_name"), d->sourceName},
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

        if (!chunk.samples.isEmpty())
        {
            result.chunks.append(chunk);
        }

        d->lastPacketAtMs = chunkNowMs;

        hr = d->captureClient->GetNextPacketSize(&packetLength);
        if (FAILED(hr))
        {
            result.success = false;
            result.recoverable = isRecoverableStreamHr(hr);
            result.classification = PollClassification::HardFailure;
            result.hresult = hr;
            result.detail = QStringLiteral("Unable to continue reading game audio packets: %1").arg(hresultString(hr));
            return result;
        }
    }

    return result;
}

void ProcessLoopbackCapture::stop()
{
    if (d == nullptr)
    {
        return;
    }

    if (d->audioClient != nullptr)
    {
        d->audioClient->Stop();
    }

    d->captureClient.Reset();
    d->audioClient.Reset();
    if (d->mixFormat != nullptr)
    {
        CoTaskMemFree(d->mixFormat);
        d->mixFormat = nullptr;
    }
    d->sourceName.clear();
    d->targetProcessId = 0;
    d->treeRootProcessId = 0;
    d->sequence = 0;
    d->captureStartedAtMs = 0;
    d->firstPacketAtMs = 0;
    d->lastPacketAtMs = 0;
    d->lastFrontendDiagnosticAtMs = 0;
    d->quiet = false;
    d->inputNormalizer.reset();
}

bool ProcessLoopbackCapture::isActive() const
{
    return d != nullptr && d->audioClient != nullptr && d->captureClient != nullptr;
}

QString ProcessLoopbackCapture::sourceName() const
{
    return d != nullptr ? d->sourceName : QString();
}

quint32 ProcessLoopbackCapture::targetProcessId() const
{
    return d != nullptr ? d->targetProcessId : 0;
}

quint32 ProcessLoopbackCapture::treeRootProcessId() const
{
    return d != nullptr ? d->treeRootProcessId : 0;
}
