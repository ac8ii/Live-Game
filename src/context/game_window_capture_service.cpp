#include "context/game_window_capture_service.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QIODevice>
#include <QPoint>
#include <QRegularExpression>
#include <QUuid>

#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>

#include <d3d11.h>
#include <qt_windows.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/base.h>

#include "core/logging.h"

namespace
{

const QString kUiGuideCategory = QStringLiteral("UiGuide");

struct D3D11CaptureContext
{
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
};

void ensureCaptureApartment()
{
    thread_local const bool initialized = []() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        return true;
    }();
    Q_UNUSED(initialized);
}

QString normalizedTitleText(QString text)
{
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return text.simplified();
}

QString windowTitleForWindow(const HWND window)
{
    if (window == nullptr)
    {
        return {};
    }
    const int length = GetWindowTextLengthW(window);
    if (length <= 0)
    {
        return {};
    }

    std::wstring buffer(static_cast<size_t>(length + 1), L'\0');
    const int copied = GetWindowTextW(window, buffer.data(), static_cast<int>(buffer.size()));
    return copied > 0 ? QString::fromWCharArray(buffer.data(), copied).trimmed() : QString();
}

QString executablePathForWindow(const HWND window)
{
    if (window == nullptr)
    {
        return {};
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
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
    QString path;
    if (QueryFullProcessImageNameW(processHandle, 0, buffer.data(), &bufferSize) != FALSE && bufferSize > 0)
    {
        path = QString::fromWCharArray(buffer.data(), static_cast<int>(bufferSize)).trimmed();
    }

    CloseHandle(processHandle);
    return path;
}

bool sameExecutablePath(const QString &left, const QString &right)
{
    const QString leftPath = QFileInfo(left.trimmed()).canonicalFilePath();
    const QString rightPath = QFileInfo(right.trimmed()).canonicalFilePath();
    if (!leftPath.isEmpty() && !rightPath.isEmpty())
    {
        return leftPath.compare(rightPath, Qt::CaseInsensitive) == 0;
    }
    return QFileInfo(left.trimmed()).absoluteFilePath().compare(QFileInfo(right.trimmed()).absoluteFilePath(),
                                                               Qt::CaseInsensitive) == 0;
}

bool isSelfExecutablePath(const QString &path)
{
    return !path.trimmed().isEmpty()
        && sameExecutablePath(path, QCoreApplication::applicationFilePath());
}

bool isKnownNonGameProcessName(const QString &processName)
{
    static const QStringList blockedProcesses{
        QStringLiteral("livegame.exe"),
        QStringLiteral("chrome.exe"),
        QStringLiteral("msedge.exe"),
        QStringLiteral("firefox.exe"),
        QStringLiteral("brave.exe"),
        QStringLiteral("opera.exe"),
        QStringLiteral("opera_gx.exe"),
        QStringLiteral("vivaldi.exe"),
        QStringLiteral("iexplore.exe"),
        QStringLiteral("applicationframehost.exe")
    };
    return blockedProcesses.contains(processName.toCaseFolded());
}

bool titleLooksLikeGameWindow(const QString &windowTitle, const QString &gameTitle)
{
    const QString normalizedWindowTitle = normalizedTitleText(windowTitle);
    const QString normalizedGameTitle = normalizedTitleText(gameTitle);
    if (normalizedWindowTitle.isEmpty() || normalizedGameTitle.isEmpty())
    {
        return false;
    }
    if (normalizedWindowTitle.contains(normalizedGameTitle))
    {
        return true;
    }

    const QStringList tokens = normalizedGameTitle.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int matches = 0;
    for (const QString &token : tokens)
    {
        if (token.size() >= 4 && normalizedWindowTitle.contains(token))
        {
            ++matches;
        }
    }
    return matches >= 2 || (tokens.size() == 1 && matches == 1);
}

bool windowIsTopLevelCandidate(const HWND window)
{
    if (window == nullptr || IsWindow(window) == FALSE || IsWindowVisible(window) == FALSE || IsIconic(window) != FALSE)
    {
        return false;
    }
    if (GetAncestor(window, GA_ROOT) != window)
    {
        return false;
    }
    RECT rect{};
    if (GetWindowRect(window, &rect) == FALSE)
    {
        return false;
    }
    return rect.right > rect.left && rect.bottom > rect.top;
}

bool windowMatchesTarget(const HWND window,
                         const QString &targetExecutablePath,
                         const QString &gameTitle,
                         QString *reason)
{
    const QString windowExecutablePath = executablePathForWindow(window);
    const QString processName = QFileInfo(windowExecutablePath).fileName().toCaseFolded();
    if (windowExecutablePath.trimmed().isEmpty())
    {
        if (reason != nullptr) *reason = QStringLiteral("window_executable_unknown");
        return false;
    }
    if (isSelfExecutablePath(windowExecutablePath))
    {
        if (reason != nullptr) *reason = QStringLiteral("livegame_window_rejected");
        return false;
    }
    if (isKnownNonGameProcessName(processName))
    {
        if (reason != nullptr) *reason = QStringLiteral("non_game_window_rejected");
        return false;
    }

    const QString targetExecutable = targetExecutablePath.trimmed();
    if (!targetExecutable.isEmpty())
    {
        const QString targetProcessName = QFileInfo(targetExecutable).fileName().toCaseFolded();
        if (sameExecutablePath(windowExecutablePath, targetExecutable)
            || (!targetProcessName.isEmpty() && processName == targetProcessName)
            || titleLooksLikeGameWindow(windowTitleForWindow(window), gameTitle))
        {
            return true;
        }
        if (reason != nullptr) *reason = QStringLiteral("target_executable_mismatch");
        return false;
    }

    if (!gameTitle.trimmed().isEmpty() && titleLooksLikeGameWindow(windowTitleForWindow(window), gameTitle))
    {
        return true;
    }

    if (reason != nullptr) *reason = QStringLiteral("target_executable_missing");
    return false;
}

struct WindowSearchContext
{
    QString targetExecutablePath;
    QString gameTitle;
    HWND bestWindow = nullptr;
    int bestArea = 0;
};

BOOL CALLBACK findTargetWindowProc(HWND window, LPARAM parameter)
{
    auto *context = reinterpret_cast<WindowSearchContext *>(parameter);
    if (context == nullptr || !windowIsTopLevelCandidate(window))
    {
        return TRUE;
    }

    QString reason;
    if (!windowMatchesTarget(window, context->targetExecutablePath, context->gameTitle, &reason))
    {
        return TRUE;
    }

    RECT rect{};
    if (GetWindowRect(window, &rect) == FALSE)
    {
        return TRUE;
    }

    const int area = qMax(0, rect.right - rect.left) * qMax(0, rect.bottom - rect.top);
    if (area > context->bestArea)
    {
        context->bestArea = area;
        context->bestWindow = window;
    }
    return TRUE;
}

QRect clientRectForWindow(const HWND window, const QRect &fallback)
{
    if (window != nullptr)
    {
        RECT clientRect{};
        if (GetClientRect(window, &clientRect) != FALSE)
        {
            POINT topLeft{clientRect.left, clientRect.top};
            POINT bottomRight{clientRect.right, clientRect.bottom};
            if (ClientToScreen(window, &topLeft) != FALSE && ClientToScreen(window, &bottomRight) != FALSE)
            {
                const QRect screenRect(topLeft.x,
                                       topLeft.y,
                                       bottomRight.x - topLeft.x,
                                       bottomRight.y - topLeft.y);
                if (screenRect.isValid())
                {
                    return screenRect;
                }
            }
        }
    }
    return fallback;
}

QRect windowRectForWindow(const HWND window)
{
    RECT rect{};
    if (window == nullptr || GetWindowRect(window, &rect) == FALSE)
    {
        return {};
    }
    return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
}

HWND resolveWindow(const UiGuideCaptureRequest &request, QString *reason)
{
    if (reason != nullptr)
    {
        reason->clear();
    }

    HWND requestedWindow = reinterpret_cast<HWND>(request.windowHandle);
    if (windowIsTopLevelCandidate(requestedWindow))
    {
        QString mismatchReason;
        if (windowMatchesTarget(requestedWindow, request.targetExecutablePath, request.gameTitle, &mismatchReason)
            || request.targetExecutablePath.trimmed().isEmpty())
        {
            return requestedWindow;
        }
        if (reason != nullptr)
        {
            *reason = mismatchReason;
        }
    }

    WindowSearchContext context;
    context.targetExecutablePath = request.targetExecutablePath.trimmed();
    context.gameTitle = request.gameTitle.trimmed();
    if (!context.targetExecutablePath.isEmpty() || !context.gameTitle.isEmpty())
    {
        EnumWindows(findTargetWindowProc, reinterpret_cast<LPARAM>(&context));
        if (context.bestWindow != nullptr)
        {
            return context.bestWindow;
        }
    }

    if (reason != nullptr && reason->isEmpty())
    {
        *reason = QStringLiteral("game_window_not_found");
    }
    return nullptr;
}

D3D11CaptureContext createD3D11CaptureContext(QString *reason)
{
    static constexpr std::array<D3D_FEATURE_LEVEL, 4> featureLevels{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    D3D11CaptureContext result;
    D3D_FEATURE_LEVEL createdLevel{};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    HRESULT hr = D3D11CreateDevice(nullptr,
                                   D3D_DRIVER_TYPE_HARDWARE,
                                   nullptr,
                                   flags,
                                   featureLevels.data(),
                                   static_cast<UINT>(featureLevels.size()),
                                   D3D11_SDK_VERSION,
                                   result.device.put(),
                                   &createdLevel,
                                   result.context.put());
#if defined(_DEBUG)
    if (FAILED(hr))
    {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr,
                               D3D_DRIVER_TYPE_HARDWARE,
                               nullptr,
                               flags,
                               featureLevels.data(),
                               static_cast<UINT>(featureLevels.size()),
                               D3D11_SDK_VERSION,
                               result.device.put(),
                               &createdLevel,
                               result.context.put());
    }
#endif
    if (FAILED(hr) && reason != nullptr)
    {
        *reason = QStringLiteral("d3d11_device_create_failed");
    }
    return result;
}

winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice direct3DDeviceFromD3D11(
    const winrt::com_ptr<ID3D11Device> &device,
    QString *reason)
{
    if (!device)
    {
        if (reason != nullptr) *reason = QStringLiteral("d3d11_device_missing");
        return nullptr;
    }

    winrt::com_ptr<IDXGIDevice> dxgiDevice;
    try
    {
        dxgiDevice = device.as<IDXGIDevice>();
    }
    catch (...)
    {
        if (reason != nullptr) *reason = QStringLiteral("dxgi_device_query_failed");
        return nullptr;
    }

    winrt::com_ptr<IInspectable> inspectable;
    HRESULT hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put());
    if (FAILED(hr))
    {
        if (reason != nullptr) *reason = QStringLiteral("direct3d_device_create_failed");
        return nullptr;
    }

    return inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
}

QImage imageFromD3D11Texture(const winrt::com_ptr<ID3D11Texture2D> &texture,
                             const D3D11CaptureContext &context,
                             QString *reason)
{
    if (!texture || !context.device || !context.context)
    {
        if (reason != nullptr) *reason = QStringLiteral("d3d11_texture_missing");
        return {};
    }

    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0)
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_failed_invalid_size");
        return {};
    }

    D3D11_TEXTURE2D_DESC stagingDesc = desc;
    stagingDesc.BindFlags = 0;
    stagingDesc.MiscFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.SampleDesc.Quality = 0;

    winrt::com_ptr<ID3D11Texture2D> stagingTexture;
    HRESULT hr = context.device->CreateTexture2D(&stagingDesc, nullptr, stagingTexture.put());
    if (FAILED(hr))
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_staging_texture_failed");
        return {};
    }

    context.context->CopyResource(stagingTexture.get(), texture.get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context.context->Map(stagingTexture.get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr))
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_frame_map_failed");
        return {};
    }

    QImage image(static_cast<int>(desc.Width), static_cast<int>(desc.Height), QImage::Format_ARGB32);
    const int bytesPerLine = image.width() * 4;
    for (int y = 0; y < image.height(); ++y)
    {
        const auto *sourceLine = static_cast<const uchar *>(mapped.pData) + (static_cast<size_t>(y) * mapped.RowPitch);
        memcpy(image.scanLine(y), sourceLine, static_cast<size_t>(bytesPerLine));
    }
    context.context->Unmap(stagingTexture.get(), 0);
    return image;
}

QImage captureWindowWithWgc(const HWND window, QString *failureReason)
{
    if (failureReason != nullptr)
    {
        failureReason->clear();
    }
    if (window == nullptr)
    {
        if (failureReason != nullptr) *failureReason = QStringLiteral("invalid_window_handle");
        return {};
    }

    try
    {
        QString reason;
        const D3D11CaptureContext d3d = createD3D11CaptureContext(&reason);
        if (!d3d.device || !d3d.context)
        {
            if (failureReason != nullptr) *failureReason = reason.isEmpty() ? QStringLiteral("d3d11_device_create_failed") : reason;
            return {};
        }

        auto direct3dDevice = direct3DDeviceFromD3D11(d3d.device, &reason);
        if (direct3dDevice == nullptr)
        {
            if (failureReason != nullptr) *failureReason = reason.isEmpty() ? QStringLiteral("direct3d_device_create_failed") : reason;
            return {};
        }

        using winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool;
        using winrt::Windows::Graphics::Capture::GraphicsCaptureItem;
        using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;

        auto interopFactory = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        GraphicsCaptureItem item{nullptr};
        winrt::check_hresult(interopFactory->CreateForWindow(
            window,
            winrt::guid_of<winrt::Windows::Graphics::Capture::IGraphicsCaptureItem>(),
            winrt::put_abi(item)));
        if (item == nullptr)
        {
            if (failureReason != nullptr) *failureReason = QStringLiteral("wgc_item_create_failed");
            return {};
        }

        const auto itemSize = item.Size();
        if (itemSize.Width <= 0 || itemSize.Height <= 0)
        {
            if (failureReason != nullptr) *failureReason = QStringLiteral("capture_failed_invalid_size");
            return {};
        }

        auto framePool = Direct3D11CaptureFramePool::CreateFreeThreaded(
            direct3dDevice,
            DirectXPixelFormat::B8G8R8A8UIntNormalized,
            1,
            itemSize);
        auto session = framePool.CreateCaptureSession(item);
        try
        {
            session.IsCursorCaptureEnabled(false);
        }
        catch (...)
        {
        }

        std::mutex mutex;
        std::condition_variable frameArrived;
        bool hasFrame = false;
        const auto token = framePool.FrameArrived([&](auto &&, auto &&) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                hasFrame = true;
            }
            frameArrived.notify_one();
        });

        session.StartCapture();
        {
            std::unique_lock<std::mutex> lock(mutex);
            frameArrived.wait_for(lock, std::chrono::milliseconds(750), [&]() { return hasFrame; });
        }

        auto frame = framePool.TryGetNextFrame();
        framePool.FrameArrived(token);
        session.Close();
        framePool.Close();
        if (frame == nullptr)
        {
            if (failureReason != nullptr) *failureReason = QStringLiteral("wgc_frame_unavailable");
            return {};
        }

        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        QImage image = imageFromD3D11Texture(texture, d3d, &reason);
        if (image.isNull() && failureReason != nullptr)
        {
            *failureReason = reason.isEmpty() ? QStringLiteral("capture_failed") : reason;
        }
        return image;
    }
    catch (const winrt::hresult_error &error)
    {
        if (failureReason != nullptr)
        {
            *failureReason = QStringLiteral("wgc_failed_0x%1")
                .arg(static_cast<quint32>(error.code()), 8, 16, QLatin1Char('0'));
        }
        return {};
    }
    catch (...)
    {
        if (failureReason != nullptr) *failureReason = QStringLiteral("wgc_failed");
        return {};
    }
}

bool validateCapturedFrame(const QImage &image, QString *reason)
{
    if (image.isNull())
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_failed");
        return false;
    }
    if (image.width() < 320 || image.height() < 180)
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_failed_invalid_size");
        return false;
    }

    const QImage sample = image.convertToFormat(QImage::Format_Grayscale8)
                              .scaled(160, 90, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    int minValue = 255;
    int maxValue = 0;
    qint64 sum = 0;
    qint64 sumSquares = 0;
    int nonBlackPixels = 0;
    const int pixelCount = sample.width() * sample.height();
    for (int y = 0; y < sample.height(); ++y)
    {
        const uchar *line = sample.constScanLine(y);
        for (int x = 0; x < sample.width(); ++x)
        {
            const int value = line[x];
            minValue = qMin(minValue, value);
            maxValue = qMax(maxValue, value);
            sum += value;
            sumSquares += value * value;
            if (value > 8)
            {
                ++nonBlackPixels;
            }
        }
    }

    const double mean = pixelCount > 0 ? static_cast<double>(sum) / static_cast<double>(pixelCount) : 0.0;
    const double variance = pixelCount > 0
        ? (static_cast<double>(sumSquares) / static_cast<double>(pixelCount)) - (mean * mean)
        : 0.0;
    const double contrast = std::sqrt(qMax(0.0, variance));
    if (maxValue < 12 || mean < 4.0 || nonBlackPixels < pixelCount / 100)
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_failed_black_frame");
        return false;
    }
    if ((maxValue - minValue) < 12 || contrast < 3.5)
    {
        if (reason != nullptr) *reason = QStringLiteral("capture_failed_low_contrast");
        return false;
    }
    return true;
}

QByteArray encodedPngBytes(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

QString visualHashForImage(const QImage &image)
{
    if (image.isNull())
    {
        return {};
    }
    const QImage fingerprint = image.convertToFormat(QImage::Format_Grayscale8)
                                   .scaled(96, 54, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    return QString::fromLatin1(
        QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(fingerprint.constBits()),
                                            fingerprint.sizeInBytes()),
                                 QCryptographicHash::Sha256)
            .toHex());
}

QImage cropToClientAreaIfPossible(const HWND window, const QImage &image, const QRect &clientRect, QRect *contentRect)
{
    if (contentRect != nullptr)
    {
        *contentRect = clientRect;
    }
    if (window == nullptr || image.isNull() || !clientRect.isValid())
    {
        return image;
    }
    const QRect windowRect = windowRectForWindow(window);
    if (!windowRect.isValid())
    {
        return image;
    }

    const QRect imageBounds(QPoint(0, 0), image.size());
    const QRect localClient = clientRect.translated(-windowRect.topLeft()).intersected(imageBounds);
    if (!localClient.isValid()
        || localClient.width() < 320
        || localClient.height() < 180
        || localClient.width() > image.width()
        || localClient.height() > image.height())
    {
        return image;
    }
    return image.copy(localClient);
}

} // namespace

GameWindowCaptureWorker::GameWindowCaptureWorker(QObject *parent)
    : QObject(parent)
{
}

void GameWindowCaptureWorker::capture(const UiGuideCaptureRequest &request)
{
    ensureCaptureApartment();

    UiGuideCaptureResult result;
    result.requestId = request.requestId;
    result.gameId = request.gameId;
    result.gameTitle = request.gameTitle;
    result.capturedAt = QDateTime::currentDateTimeUtc();
    result.backend = QStringLiteral("WGC");
    result.trusted = true;

    QString resolveReason;
    const HWND window = resolveWindow(request, &resolveReason);
    if (window == nullptr)
    {
        result.failureReason = resolveReason.isEmpty() ? QStringLiteral("game_window_not_found") : resolveReason;
        logWarning(kUiGuideCategory,
                   QStringLiteral("capture_failed component='GameWindowCaptureWorker' requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, result.failureReason));
        emit captured(result);
        return;
    }

    const QRect clientRect = clientRectForWindow(window, request.windowRect);
    if (!clientRect.isValid())
    {
        result.failureReason = QStringLiteral("capture_rect_invalid");
        emit captured(result);
        return;
    }

    QString failureReason;
    QImage image = captureWindowWithWgc(window, &failureReason);
    if (image.isNull())
    {
        result.failureReason = failureReason.isEmpty() ? QStringLiteral("trusted_capture_unavailable") : failureReason;
        emit captured(result);
        return;
    }

    QRect contentRect;
    image = cropToClientAreaIfPossible(window, image, clientRect, &contentRect);
    QString validationReason;
    if (!validateCapturedFrame(image, &validationReason))
    {
        result.failureReason = validationReason.isEmpty() ? QStringLiteral("capture_validation_failed") : validationReason;
        emit captured(result);
        return;
    }

    const QImage normalized = image.convertToFormat(QImage::Format_ARGB32);
    result.success = true;
    result.image = normalized;
    result.imagePng = encodedPngBytes(normalized);
    result.imageHash = QString::fromLatin1(QCryptographicHash::hash(result.imagePng, QCryptographicHash::Sha256).toHex());
    result.visualFingerprint = visualHashForImage(normalized);
    result.captureRect = contentRect.isValid() ? contentRect : clientRect;

    logInfo(kUiGuideCategory,
            QStringLiteral("capture_ready component='GameWindowCaptureWorker' requestId='%1' gameId='%2' backend='%3' frame='%4x%5' hash='%6'")
                .arg(result.requestId,
                     result.gameId,
                     result.backend,
                     QString::number(result.image.width()),
                     QString::number(result.image.height()),
                     result.imageHash));
    emit captured(result);
}

GameWindowCaptureService::GameWindowCaptureService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<UiGuideCaptureRequest>();
    qRegisterMetaType<UiGuideCaptureResult>();
}

GameWindowCaptureService::~GameWindowCaptureService()
{
    stop();
}

QString GameWindowCaptureService::requestCapture(const UiGuideCaptureRequest &request)
{
    UiGuideCaptureRequest normalized = request;
    normalized.requestId = normalized.requestId.trimmed().isEmpty()
        ? QStringLiteral("ui_guide_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
        : normalized.requestId.trimmed();
    normalized.enqueuedAtMs = QDateTime::currentMSecsSinceEpoch();
    ensureWorkerStarted();

    if (m_busy)
    {
        m_queuedRequest = normalized;
        m_hasQueuedRequest = true;
        return normalized.requestId;
    }

    dispatchRequest(normalized);
    return normalized.requestId;
}

void GameWindowCaptureService::stop()
{
    m_busy = false;
    m_hasQueuedRequest = false;
    m_queuedRequest = UiGuideCaptureRequest{};

    if (m_workerThread.isRunning())
    {
        m_workerThread.quit();
        m_workerThread.wait();
    }
    m_worker = nullptr;
}

void GameWindowCaptureService::handleCaptureReady(const UiGuideCaptureResult &result)
{
    m_busy = false;
    emit captureReady(result);

    if (!m_hasQueuedRequest)
    {
        return;
    }
    const UiGuideCaptureRequest next = m_queuedRequest;
    m_hasQueuedRequest = false;
    m_queuedRequest = UiGuideCaptureRequest{};
    dispatchRequest(next);
}

void GameWindowCaptureService::ensureWorkerStarted()
{
    if (m_worker != nullptr)
    {
        return;
    }

    m_worker = new GameWindowCaptureWorker();
    m_worker->moveToThread(&m_workerThread);
    connect(&m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &QObject::destroyed, this, [this]() {
        m_worker = nullptr;
    });
    connect(this,
            &GameWindowCaptureService::captureRequested,
            m_worker,
            &GameWindowCaptureWorker::capture,
            Qt::QueuedConnection);
    connect(m_worker,
            &GameWindowCaptureWorker::captured,
            this,
            &GameWindowCaptureService::handleCaptureReady,
            Qt::QueuedConnection);
    m_workerThread.setObjectName(QStringLiteral("UiGuideCaptureWorker"));
    m_workerThread.start();
}

void GameWindowCaptureService::dispatchRequest(const UiGuideCaptureRequest &request)
{
    m_busy = true;
    emit captureRequested(request);
}
