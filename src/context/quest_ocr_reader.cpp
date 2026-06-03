#include "context/quest_ocr_reader.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPoint>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <robuffer.h>
#include <qt_windows.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>

#include "core/logging.h"
#include "core/utility.h"
#include "context/quest_help_flow.h"

namespace
{

const QString kQuestHelpCategory = QStringLiteral("QuestHelp");

QString canonicalQuestOcrFailure(const QString &reason,
                                 const QString &fallback = QStringLiteral("quest_evidence_too_weak"))
{
    const QString normalized = reason.trimmed();
    if (normalized.isEmpty())
    {
        return fallback;
    }

    if (normalized == QStringLiteral("quest_screen_not_visible"))
    {
        return normalized;
    }
    if (normalized == QStringLiteral("trusted_target_missing")
        || normalized == QStringLiteral("capture_untrusted")
        || normalized == QStringLiteral("capture_failed")
        || normalized == QStringLiteral("quest_evidence_too_weak"))
    {
        return normalized;
    }
    if (normalized == QStringLiteral("game_window_not_found")
        || normalized == QStringLiteral("target_executable_missing")
        || normalized == QStringLiteral("target_executable_mismatch")
        || normalized == QStringLiteral("window_executable_unknown")
        || normalized == QStringLiteral("livegame_window_rejected")
        || normalized == QStringLiteral("non_game_window_rejected")
        || normalized == QStringLiteral("live_target_unavailable"))
    {
        return QStringLiteral("trusted_target_missing");
    }
    if (normalized == QStringLiteral("capture_not_trusted")
        || normalized == QStringLiteral("trusted_capture_unavailable")
        || normalized == QStringLiteral("untrusted_capture_source")
        || normalized == QStringLiteral("region_occluded"))
    {
        return QStringLiteral("capture_untrusted");
    }
    if (normalized.startsWith(QStringLiteral("capture_failed"))
        || normalized == QStringLiteral("wgc_frame_unavailable")
        || normalized == QStringLiteral("dxgi_frame_unavailable")
        || normalized == QStringLiteral("dxgi_frame_timeout")
        || normalized == QStringLiteral("vision_capture_missing")
        || normalized == QStringLiteral("capture_rect_invalid")
        || normalized == QStringLiteral("invalid_capture_frame")
        || normalized == QStringLiteral("window_minimized"))
    {
        return QStringLiteral("capture_failed");
    }
    if (normalized == QStringLiteral("field_shape_rejected")
        || normalized == QStringLiteral("quest_text_not_found")
        || normalized == QStringLiteral("insufficient_grounded_fields")
        || normalized == QStringLiteral("ambiguous_quest_selection")
        || normalized == QStringLiteral("ambiguous_quest_source")
        || normalized == QStringLiteral("unsupported_layout_requires_quest_journal")
        || normalized == QStringLiteral("unsupported_layout_requires_quest_screen")
        || normalized == QStringLiteral("quest_journal_layout_not_detected")
        || normalized == QStringLiteral("cross_family_source_inconsistent"))
    {
        return QStringLiteral("quest_evidence_too_weak");
    }

    return fallback;
}

void ensureOcrApartment()
{
    thread_local const bool initialized = []() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        return true;
    }();
    Q_UNUSED(initialized);
}

winrt::Windows::Media::Ocr::OcrEngine createOcrEngine()
{
    const winrt::Windows::Globalization::Language englishLanguage(L"en");
    if (const auto english =
            winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromLanguage(englishLanguage);
        english != nullptr)
    {
        return english;
    }

    return winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages();
}

winrt::Windows::Graphics::Imaging::SoftwareBitmap softwareBitmapFromImage(const QImage &image)
{
    QImage prepared = image.convertToFormat(QImage::Format_ARGB32);
    const uint32_t byteCount = static_cast<uint32_t>(prepared.sizeInBytes());
    winrt::Windows::Storage::Streams::Buffer buffer(byteCount);
    buffer.Length(byteCount);

    auto byteAccess = buffer.as<::Windows::Storage::Streams::IBufferByteAccess>();
    uint8_t *bytes = nullptr;
    byteAccess->Buffer(&bytes);
    memcpy(bytes, prepared.constBits(), byteCount);

    return winrt::Windows::Graphics::Imaging::SoftwareBitmap::CreateCopyFromBuffer(
        buffer,
        winrt::Windows::Graphics::Imaging::BitmapPixelFormat::Bgra8,
        prepared.width(),
        prepared.height(),
        winrt::Windows::Graphics::Imaging::BitmapAlphaMode::Ignore);
}

QImage grayscaleImage(const QImage &image)
{
    return image.convertToFormat(QImage::Format_Grayscale8);
}

QImage contrastBoostedImage(const QImage &image, const double scale)
{
    if (image.isNull())
    {
        return {};
    }

    QImage boosted = grayscaleImage(image);
    for (int y = 0; y < boosted.height(); ++y)
    {
        uchar *line = boosted.scanLine(y);
        for (int x = 0; x < boosted.width(); ++x)
        {
            const int centered = static_cast<int>(line[x]) - 128;
            const int value = qBound(0, static_cast<int>(128 + (centered * scale)), 255);
            line[x] = static_cast<uchar>(value);
        }
    }
    return boosted;
}

QImage thresholdImage(const QImage &image, const int threshold)
{
    if (image.isNull())
    {
        return {};
    }

    QImage binary = grayscaleImage(image);
    for (int y = 0; y < binary.height(); ++y)
    {
        uchar *line = binary.scanLine(y);
        for (int x = 0; x < binary.width(); ++x)
        {
            line[x] = static_cast<uchar>(line[x] >= threshold ? 255 : 0);
        }
    }
    return binary;
}

QImage sharpenedImage(const QImage &image)
{
    if (image.isNull())
    {
        return {};
    }

    QImage source = grayscaleImage(image);
    QImage sharpened = source.copy();
    for (int y = 1; y < source.height() - 1; ++y)
    {
        uchar *line = sharpened.scanLine(y);
        for (int x = 1; x < source.width() - 1; ++x)
        {
            const int center = source.constScanLine(y)[x] * 5;
            const int north = source.constScanLine(y - 1)[x];
            const int south = source.constScanLine(y + 1)[x];
            const int west = source.constScanLine(y)[x - 1];
            const int east = source.constScanLine(y)[x + 1];
            line[x] = static_cast<uchar>(qBound(0, center - north - south - west - east, 255));
        }
    }
    return sharpened;
}

bool debugArtifactsEnabled()
{
    return qEnvironmentVariableIsSet("LIVEGAME_QUEST_HELP_DEBUG");
}

QImage normalizedVisionImage(QImage image)
{
    if (image.isNull())
    {
        return {};
    }

    image = image.convertToFormat(QImage::Format_ARGB32);
    const int maxWidth = 1440;
    const int maxHeight = 1440;
    if (image.width() > maxWidth || image.height() > maxHeight)
    {
        image = image.scaled(maxWidth,
                             maxHeight,
                             Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    return image;
}

QByteArray encodedPngBytes(const QImage &image)
{
    if (image.isNull())
    {
        return {};
    }

    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG"))
    {
        return {};
    }
    return bytes;
}

QString visualHashForImage(const QImage &image)
{
    if (image.isNull())
    {
        return {};
    }

    const QImage fingerprint = image.convertToFormat(QImage::Format_Grayscale8)
                                   .scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return QString::fromLatin1(
        QCryptographicHash::hash(QByteArray(reinterpret_cast<const char *>(fingerprint.constBits()),
                                            fingerprint.sizeInBytes()),
                                 QCryptographicHash::Sha256)
            .toHex());
}

QString saveQuestHelpFullCaptureArtifact(const QString &requestId,
                                         const QString &method,
                                         const QImage &image)
{
    if (image.isNull())
    {
        return {};
    }

    QDir directory(QDir::currentPath());
    if (!directory.mkpath(QStringLiteral("diagnostics/quest_help_captures")))
    {
        return {};
    }

    QString safeMethod = method.trimmed().isEmpty() ? QStringLiteral("unknown") : method.trimmed();
    safeMethod.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_\\-]+")), QStringLiteral("_"));
    const QString safeRequestId = requestId.trimmed().isEmpty() ? QStringLiteral("unknown") : requestId.trimmed();
    const QString fileName = QStringLiteral("quest_help_full_%1_%2.png").arg(safeRequestId, safeMethod);
    const QString path = directory.filePath(QStringLiteral("diagnostics/quest_help_captures/%1").arg(fileName));
    return image.save(path) ? path : QString();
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

    const QStringList titleTokens = normalizedGameTitle.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int strongMatches = 0;
    for (const QString &token : titleTokens)
    {
        if (token.size() >= 4 && normalizedWindowTitle.contains(token))
        {
            ++strongMatches;
        }
    }
    return strongMatches >= 2 || (titleTokens.size() == 1 && strongMatches == 1);
}

QString scanPurposeName(const QuestOcrScanPurpose purpose)
{
    switch (purpose)
    {
    case QuestOcrScanPurpose::InitialSemanticCapture:
        return QStringLiteral("initial_semantic_capture");
    case QuestOcrScanPurpose::MonitorProbe:
        return QStringLiteral("monitor_probe");
    case QuestOcrScanPurpose::RefreshSemanticCapture:
        return QStringLiteral("refresh_semantic_capture");
    }

    return QStringLiteral("initial_semantic_capture");
}

QString ocrPriorityName(const QuestOcrRequestPriority priority)
{
    return priority == QuestOcrRequestPriority::UserInitiated
        ? QStringLiteral("user")
        : QStringLiteral("background");
}

QString ocrLifecycleStateName(const QuestOcrLifecycleState state)
{
    switch (state)
    {
    case QuestOcrLifecycleState::Queued:
        return QStringLiteral("queued");
    case QuestOcrLifecycleState::Dispatched:
        return QStringLiteral("dispatched");
    case QuestOcrLifecycleState::Capturing:
        return QStringLiteral("capturing");
    case QuestOcrLifecycleState::OcrProcessing:
        return QStringLiteral("ocr_processing");
    case QuestOcrLifecycleState::Completed:
        return QStringLiteral("completed");
    case QuestOcrLifecycleState::Cancelled:
        return QStringLiteral("cancelled");
    case QuestOcrLifecycleState::Superseded:
        return QStringLiteral("superseded");
    }

    return QStringLiteral("queued");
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
        if (reason != nullptr)
        {
            *reason = QStringLiteral("window_executable_unknown");
        }
        return false;
    }
    if (isSelfExecutablePath(windowExecutablePath))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("livegame_window_rejected");
        }
        return false;
    }
    if (isKnownNonGameProcessName(processName))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("non_game_window_rejected");
        }
        return false;
    }
    if (targetExecutablePath.trimmed().isEmpty())
    {
        if (titleLooksLikeGameWindow(windowTitleForWindow(window), gameTitle))
        {
            return true;
        }
        if (reason != nullptr)
        {
            *reason = QStringLiteral("target_executable_missing");
        }
        return false;
    }
    const QString targetProcessName = QFileInfo(targetExecutablePath).fileName().toCaseFolded();
    if (sameExecutablePath(windowExecutablePath, targetExecutablePath)
        || (!targetProcessName.isEmpty() && processName == targetProcessName)
        || titleLooksLikeGameWindow(windowTitleForWindow(window), gameTitle))
    {
        return true;
    }

    if (!sameExecutablePath(windowExecutablePath, targetExecutablePath))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("target_executable_mismatch");
        }
        return false;
    }
    return true;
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

struct D3D11CaptureContext
{
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
};

struct FrameValidationResult
{
    bool valid = false;
    QString reason;
};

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
    if (FAILED(hr))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("d3d11_device_create_failed");
        }
        return {};
    }

    return result;
}

winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice direct3DDeviceFromD3D11(
    const winrt::com_ptr<ID3D11Device> &device,
    QString *reason)
{
    if (!device)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("d3d11_device_missing");
        }
        return nullptr;
    }

    winrt::com_ptr<IDXGIDevice> dxgiDevice;
    try
    {
        dxgiDevice = device.as<IDXGIDevice>();
    }
    catch (...)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("dxgi_device_query_failed");
        }
        return nullptr;
    }

    winrt::com_ptr<IInspectable> inspectable;
    HRESULT hr = CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put());
    if (FAILED(hr))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("direct3d_device_create_failed");
        }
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
        if (reason != nullptr)
        {
            *reason = QStringLiteral("d3d11_texture_missing");
        }
        return {};
    }

    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("capture_failed_invalid_size");
        }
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
        if (reason != nullptr)
        {
            *reason = QStringLiteral("capture_staging_texture_failed");
        }
        return {};
    }

    context.context->CopyResource(stagingTexture.get(), texture.get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context.context->Map(stagingTexture.get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr))
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("capture_frame_map_failed");
        }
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

FrameValidationResult validateCapturedQuestFrame(const QImage &image)
{
    if (image.isNull())
    {
        return {false, QStringLiteral("capture_failed")};
    }
    if (image.width() < 320 || image.height() < 180)
    {
        return {false, QStringLiteral("capture_failed_invalid_size")};
    }

    const QImage sample = image.convertToFormat(QImage::Format_Grayscale8)
                              .scaled(160, 90, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    if (sample.isNull())
    {
        return {false, QStringLiteral("vision_capture_missing")};
    }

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
        return {false, QStringLiteral("capture_failed_black_frame")};
    }
    if ((maxValue - minValue) < 12 || contrast < 3.5)
    {
        return {false, QStringLiteral("capture_failed_low_contrast")};
    }

    return {true, QString()};
}

CapturedQuestFrame captureWindowWithWgc(const HWND window, const QRect &clientRect)
{
    CapturedQuestFrame result;
    result.backend = QStringLiteral("WGC");
    result.trusted = true;
    if (window == nullptr)
    {
        result.failureReason = QStringLiteral("invalid_window_handle");
        return result;
    }

    try
    {
        QString reason;
        const D3D11CaptureContext d3d = createD3D11CaptureContext(&reason);
        if (!d3d.device || !d3d.context)
        {
            result.failureReason = reason.isEmpty() ? QStringLiteral("d3d11_device_create_failed") : reason;
            return result;
        }

        auto direct3dDevice = direct3DDeviceFromD3D11(d3d.device, &reason);
        if (direct3dDevice == nullptr)
        {
            result.failureReason = reason.isEmpty() ? QStringLiteral("direct3d_device_create_failed") : reason;
            return result;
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
            result.failureReason = QStringLiteral("wgc_item_create_failed");
            return result;
        }

        const auto itemSize = item.Size();
        if (itemSize.Width <= 0 || itemSize.Height <= 0)
        {
            result.failureReason = QStringLiteral("capture_failed_invalid_size");
            return result;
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
            result.failureReason = QStringLiteral("wgc_frame_unavailable");
            return result;
        }

        auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(access->GetInterface(__uuidof(ID3D11Texture2D), texture.put_void()));
        result.image = imageFromD3D11Texture(texture, d3d, &reason);
        if (result.image.isNull())
        {
            result.failureReason = reason.isEmpty() ? QStringLiteral("capture_failed") : reason;
            return result;
        }
        result.contentRect = QRect(clientRect.topLeft(), result.image.size());
        return result;
    }
    catch (const winrt::hresult_error &error)
    {
        result.failureReason = QStringLiteral("wgc_failed_0x%1")
            .arg(static_cast<quint32>(error.code()), 8, 16, QLatin1Char('0'));
        return result;
    }
    catch (...)
    {
        result.failureReason = QStringLiteral("wgc_failed");
        return result;
    }
}

CapturedQuestFrame captureWindowWithDxgiDuplication(const QRect &clientRect)
{
    CapturedQuestFrame result;
    result.backend = QStringLiteral("DXGI");
    result.sourceMethod = QStringLiteral("desktop_duplication_crop");
    result.trusted = false;
    if (!clientRect.isValid())
    {
        result.failureReason = QStringLiteral("capture_rect_invalid");
        return result;
    }

    QString reason;
    const D3D11CaptureContext d3d = createD3D11CaptureContext(&reason);
    if (!d3d.device || !d3d.context)
    {
        result.failureReason = reason.isEmpty() ? QStringLiteral("d3d11_device_create_failed") : reason;
        return result;
    }

    RECT rect{clientRect.left(), clientRect.top(), clientRect.right(), clientRect.bottom()};
    const HMONITOR targetMonitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);

    winrt::com_ptr<IDXGIDevice> dxgiDevice;
    try
    {
        dxgiDevice = d3d.device.as<IDXGIDevice>();
    }
    catch (...)
    {
        result.failureReason = QStringLiteral("dxgi_device_query_failed");
        return result;
    }
    winrt::com_ptr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(adapter.put())))
    {
        result.failureReason = QStringLiteral("dxgi_adapter_query_failed");
        return result;
    }

    winrt::com_ptr<IDXGIOutput> selectedOutput;
    DXGI_OUTPUT_DESC selectedOutputDesc{};
    for (UINT index = 0;; ++index)
    {
        winrt::com_ptr<IDXGIOutput> output;
        if (adapter->EnumOutputs(index, output.put()) == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        DXGI_OUTPUT_DESC outputDesc{};
        if (output && SUCCEEDED(output->GetDesc(&outputDesc)) && outputDesc.Monitor == targetMonitor)
        {
            selectedOutput = output;
            selectedOutputDesc = outputDesc;
            break;
        }
    }
    if (!selectedOutput)
    {
        result.failureReason = QStringLiteral("dxgi_output_not_found");
        return result;
    }

    winrt::com_ptr<IDXGIOutput1> output1;
    try
    {
        output1 = selectedOutput.as<IDXGIOutput1>();
    }
    catch (...)
    {
        result.failureReason = QStringLiteral("dxgi_output1_query_failed");
        return result;
    }

    winrt::com_ptr<IDXGIOutputDuplication> duplication;
    HRESULT hr = output1->DuplicateOutput(d3d.device.get(), duplication.put());
    if (FAILED(hr))
    {
        result.failureReason = QStringLiteral("dxgi_duplicate_output_failed");
        return result;
    }

    DXGI_OUTDUPL_FRAME_INFO frameInfo{};
    winrt::com_ptr<IDXGIResource> desktopResource;
    hr = duplication->AcquireNextFrame(750, &frameInfo, desktopResource.put());
    if (FAILED(hr))
    {
        result.failureReason = hr == DXGI_ERROR_WAIT_TIMEOUT
            ? QStringLiteral("dxgi_frame_timeout")
            : QStringLiteral("dxgi_frame_unavailable");
        return result;
    }

    winrt::com_ptr<ID3D11Texture2D> desktopTexture;
    try
    {
        desktopTexture = desktopResource.as<ID3D11Texture2D>();
    }
    catch (...)
    {
        duplication->ReleaseFrame();
        result.failureReason = QStringLiteral("dxgi_texture_query_failed");
        return result;
    }

    const QImage desktopImage = imageFromD3D11Texture(desktopTexture, d3d, &reason);
    duplication->ReleaseFrame();
    if (desktopImage.isNull())
    {
        result.failureReason = reason.isEmpty() ? QStringLiteral("capture_failed") : reason;
        return result;
    }

    const QRect outputRect(selectedOutputDesc.DesktopCoordinates.left,
                           selectedOutputDesc.DesktopCoordinates.top,
                           selectedOutputDesc.DesktopCoordinates.right - selectedOutputDesc.DesktopCoordinates.left,
                           selectedOutputDesc.DesktopCoordinates.bottom - selectedOutputDesc.DesktopCoordinates.top);
    QRect localCapture = clientRect.translated(-outputRect.topLeft());
    localCapture = localCapture.intersected(QRect(QPoint(0, 0), desktopImage.size()));
    if (!localCapture.isValid())
    {
        result.failureReason = QStringLiteral("capture_rect_invalid");
        return result;
    }

    result.image = desktopImage.copy(localCapture);
    result.contentRect = clientRect;
    return result;
}

QRect monitorRectForWindowOrRect(const HWND window, const QRect &targetRect)
{
    HMONITOR monitor = nullptr;
    if (window != nullptr)
    {
        monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    }
    if (monitor == nullptr && targetRect.isValid())
    {
        RECT rect{targetRect.left(), targetRect.top(), targetRect.right(), targetRect.bottom()};
        monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
    }
    if (monitor == nullptr)
    {
        monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    }
    if (monitor == nullptr)
    {
        return {};
    }

    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info))
    {
        return {};
    }
    return QRect(info.rcMonitor.left,
                 info.rcMonitor.top,
                 info.rcMonitor.right - info.rcMonitor.left,
                 info.rcMonitor.bottom - info.rcMonitor.top);
}

QuestTextFieldCandidate makeReaderCandidate(const QuestTextRegionSpec &region,
                                            const QString &rawText,
                                            const QString &reason)
{
    QuestTextFieldCandidate candidate;
    candidate.regionId = region.id;
    candidate.familyId = region.familyId;
    candidate.profileId = region.profileId;
    candidate.fieldRole = region.fieldRole;
    candidate.screenMode = region.screenMode;
    candidate.captureRect = region.captureRect;
    candidate.rawText = rawText;
    candidate.rejectionReason = reason;
    return candidate;
}

bool fieldCandidateBetter(const QuestTextFieldCandidate &left, const QuestTextFieldCandidate &right)
{
    if (!left.valid)
    {
        return false;
    }
    if (!right.valid)
    {
        return true;
    }
    if (left.score != right.score)
    {
        return left.score > right.score;
    }
    return left.normalizedText.size() > right.normalizedText.size();
}

QString clusterKey(const QString &familyId,
                   const QString &profileId,
                   const QuestScreenMode screenMode)
{
    return QStringLiteral("%1|%2|%3")
        .arg(familyId,
             profileId,
             QString::number(static_cast<int>(screenMode)));
}

QString candidateClusterKey(const QuestTextFieldCandidate &candidate)
{
    return clusterKey(candidate.familyId, candidate.profileId, candidate.screenMode);
}

bool candidateMatchesCluster(const QuestTextFieldCandidate &candidate,
                             const QString &familyId,
                             const QString &profileId,
                             const QuestScreenMode screenMode)
{
    return candidate.familyId == familyId
        && candidate.profileId == profileId
        && candidate.screenMode == screenMode;
}

QString joinedUniqueTexts(const QStringList &texts);

QList<QuestTextFieldCandidate> candidatesForCluster(const QList<QuestTextFieldCandidate> &candidates,
                                                    const QString &familyId,
                                                    const QString &profileId,
                                                    const QuestScreenMode screenMode)
{
    QList<QuestTextFieldCandidate> filtered;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (candidateMatchesCluster(candidate, familyId, profileId, screenMode))
        {
            filtered.append(candidate);
        }
    }
    return filtered;
}

QString clusterVisibleTextHint(const QList<QuestTextFieldCandidate> &candidates,
                               const QString &familyId,
                               const QString &profileId,
                               const QuestScreenMode screenMode)
{
    QStringList clusterTexts;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidateMatchesCluster(candidate, familyId, profileId, screenMode))
        {
            continue;
        }

        const QString rawText = Utility::normalizeDisplayText(candidate.rawText);
        if (!rawText.isEmpty())
        {
            clusterTexts.append(rawText);
        }
    }
    return joinedUniqueTexts(clusterTexts);
}

QuestTextFieldCandidate bestCandidateForRole(const QList<QuestTextFieldCandidate> &candidates,
                                             const QuestFieldRole role,
                                             const QStringList &blockedComparables = {})
{
    QuestTextFieldCandidate best;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidate.valid || candidate.fieldRole != role)
        {
            continue;
        }
        if (!candidate.comparableText.isEmpty() && blockedComparables.contains(candidate.comparableText))
        {
            continue;
        }
        if (fieldCandidateBetter(candidate, best))
        {
            best = candidate;
        }
    }
    return best;
}

QuestTextFieldCandidate fallbackDescriptionCandidate(const QList<QuestTextFieldCandidate> &candidates,
                                                     const QStringList &blockedComparables = {})
{
    QuestTextFieldCandidate best = bestCandidateForRole(candidates, QuestFieldRole::Description, blockedComparables);
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidate.valid)
        {
            continue;
        }
        if (candidate.normalizedText.size() < 24)
        {
            continue;
        }
        if (!candidate.comparableText.isEmpty() && blockedComparables.contains(candidate.comparableText))
        {
            continue;
        }
        const int normalizedWordCount =
            Utility::normalizeDisplayText(candidate.normalizedText).count(QLatin1Char(' ')) + 1;
        if (normalizedWordCount < 5)
        {
            continue;
        }
        if (fieldCandidateBetter(candidate, best))
        {
            best = candidate;
        }
    }
    return best;
}

struct SalvagedQuestEvidence
{
    QuestOcrEvidence evidence;
    QuestTextFieldCandidate titleSource;
    QuestTextFieldCandidate objectiveSource;
    QuestTextFieldCandidate locationSource;
    QuestTextFieldCandidate descriptionSource;
};

bool sourceFieldsCoherent(const QuestOcrEvidence &evidence)
{
    const bool hasCoreField = !evidence.questTitle.isEmpty()
        || !evidence.objective.isEmpty()
        || !evidence.description.isEmpty();
    if (!hasCoreField)
    {
        return false;
    }

    if (!evidence.questTitle.isEmpty() && !evidence.location.isEmpty()
        && QuestObjectiveExtractor::looksEquivalent(evidence.questTitle,
                                                    evidence.location))
    {
        return false;
    }

    if (!evidence.questTitle.isEmpty() && !evidence.objective.isEmpty()
        && QuestObjectiveExtractor::looksEquivalent(evidence.questTitle,
                                                    evidence.objective))
    {
        return false;
    }

    return true;
}

int salvageScore(const SalvagedQuestEvidence &salvaged)
{
    int score = salvaged.evidence.qualityScore;
    if (!salvaged.evidence.questTitle.isEmpty())
    {
        score += 14;
    }
    if (!salvaged.evidence.objective.isEmpty())
    {
        score += 24;
    }
    if (!salvaged.evidence.description.isEmpty())
    {
        score += 20;
    }
    if (!salvaged.evidence.questTitle.isEmpty() && !salvaged.evidence.objective.isEmpty())
    {
        score += 16;
    }
    return score;
}

QString joinedUniqueTexts(const QStringList &texts)
{
    QStringList uniqueTexts;
    QStringList comparables;
    for (const QString &text : texts)
    {
        const QString normalized = Utility::normalizeDisplayText(text);
        const QString comparable = Utility::normalizeComparableText(normalized);
        if (normalized.isEmpty() || comparable.isEmpty() || comparables.contains(comparable))
        {
            continue;
        }
        uniqueTexts.append(normalized);
        comparables.append(comparable);
    }
    return uniqueTexts.join(QStringLiteral("\n"));
}

QString previewText(QString text, const int limit)
{
    text = Utility::normalizeDisplayText(text);
    if (text.size() > limit)
    {
        text = text.left(limit) + QStringLiteral("...");
    }
    return text;
}

void applyExtractedField(QString *targetText,
                         QString *targetRaw,
                         QString *targetComparable,
                         QuestTextFieldCandidate *chosen,
                         const QuestTextFieldCandidate &candidate)
{
    if (candidate.normalizedText.isEmpty())
    {
        return;
    }

    *targetText = candidate.normalizedText;
    *targetRaw = candidate.rawText;
    *targetComparable = candidate.comparableText;
    if (chosen != nullptr)
    {
        *chosen = candidate;
    }
}

SalvagedQuestEvidence salvageWithinCluster(const QuestOcrEvidence &seed,
                                           const QList<QuestTextFieldCandidate> &clusterCandidates,
                                           const QRect &defaultCaptureRect)
{
    SalvagedQuestEvidence salvaged;
    QuestOcrEvidence &result = salvaged.evidence;
    result = seed;

    if (result.questTitle.isEmpty())
    {
        applyExtractedField(&result.questTitle,
                            &result.rawQuestTitle,
                            &result.comparableQuestTitle,
                            &salvaged.titleSource,
                            bestCandidateForRole(clusterCandidates, QuestFieldRole::Title));
    }

    QStringList blockedComparables;
    if (!result.comparableQuestTitle.isEmpty())
    {
        blockedComparables.append(result.comparableQuestTitle);
    }

    if (result.objective.isEmpty())
    {
        applyExtractedField(&result.objective,
                            &result.rawObjective,
                            &result.comparableObjective,
                            &salvaged.objectiveSource,
                            bestCandidateForRole(clusterCandidates, QuestFieldRole::Objective, blockedComparables));
    }
    if (!result.comparableObjective.isEmpty())
    {
        blockedComparables.append(result.comparableObjective);
    }

    if (result.location.isEmpty())
    {
        applyExtractedField(&result.location,
                            &result.rawLocation,
                            &result.comparableLocation,
                            &salvaged.locationSource,
                            bestCandidateForRole(clusterCandidates, QuestFieldRole::Location, blockedComparables));
    }
    if (!result.comparableLocation.isEmpty())
    {
        blockedComparables.append(result.comparableLocation);
    }

    if (result.description.isEmpty())
    {
        applyExtractedField(&result.description,
                            &result.rawDescription,
                            &result.comparableDescription,
                            &salvaged.descriptionSource,
                            fallbackDescriptionCandidate(clusterCandidates, blockedComparables));
    }

    result.acceptedRegionIds = seed.acceptedRegionIds;
    result.acceptedRegionIds.append(QStringList{
        salvaged.titleSource.regionId,
        salvaged.objectiveSource.regionId,
        salvaged.locationSource.regionId,
        salvaged.descriptionSource.regionId
    });
    result.acceptedRegionIds.removeAll(QString());
    result.acceptedRegionIds.removeDuplicates();

    QRect effectiveCaptureRect;
    QuestTextFieldCandidate familyAnchor;
    int candidateScore = 0;
    const QList<QuestTextFieldCandidate> chosenCandidates{
        salvaged.titleSource,
        salvaged.objectiveSource,
        salvaged.locationSource,
        salvaged.descriptionSource
    };
    for (const QuestTextFieldCandidate &candidate : chosenCandidates)
    {
        if (!candidate.valid)
        {
            continue;
        }
        effectiveCaptureRect = effectiveCaptureRect.isValid()
            ? effectiveCaptureRect.united(candidate.captureRect)
            : candidate.captureRect;
        candidateScore += candidate.score;
        if (!familyAnchor.valid || fieldCandidateBetter(candidate, familyAnchor))
        {
            familyAnchor = candidate;
        }
    }

    if (familyAnchor.valid)
    {
        result.regionFamilyId = familyAnchor.familyId;
        result.profileId = familyAnchor.profileId;
        result.screenMode = familyAnchor.screenMode;
    }

    result.captureRect = effectiveCaptureRect.isValid() ? effectiveCaptureRect : defaultCaptureRect;
    result.rawCombinedText = joinedUniqueTexts(QStringList{
        result.rawQuestTitle,
        result.rawObjective,
        result.rawLocation,
        result.rawDescription,
        result.visibleTextHint
    });
    if (candidateScore > result.qualityScore)
    {
        result.qualityScore = candidateScore;
    }

    const bool hasQuestField = !result.questTitle.isEmpty()
        || !result.objective.isEmpty()
        || !result.description.isEmpty();
    if (hasQuestField && sourceFieldsCoherent(result))
    {
        result.valid = true;
        result.rejectionReason.clear();
    }
    else if (hasQuestField)
    {
        result.valid = false;
        result.rejectionReason = QStringLiteral("cross_family_source_inconsistent");
    }

    return salvaged;
}

SalvagedQuestEvidence salvageQuestEvidence(const QuestOcrEvidence &seed,
                                           const QList<QuestTextFieldCandidate> &candidates,
                                           const QRect &defaultCaptureRect)
{
    if (seed.valid
        && !seed.regionFamilyId.isEmpty())
    {
        return salvageWithinCluster(seed,
                                    candidatesForCluster(candidates,
                                                         seed.regionFamilyId,
                                                         seed.profileId,
                                                         seed.screenMode),
                                    defaultCaptureRect);
    }

    SalvagedQuestEvidence best;
    int bestScore = -1;
    QStringList seenClusters;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidate.valid || candidate.familyId.isEmpty())
        {
            continue;
        }

        const QString key = candidateClusterKey(candidate);
        if (seenClusters.contains(key))
        {
            continue;
        }
        seenClusters.append(key);

        QuestOcrEvidence clusterSeed = seed;
        clusterSeed.valid = false;
        clusterSeed.rejectionReason.clear();
        clusterSeed.regionFamilyId = candidate.familyId;
        clusterSeed.profileId = candidate.profileId;
        clusterSeed.screenMode = candidate.screenMode;
        clusterSeed.acceptedRegionIds.clear();
        clusterSeed.questTitle.clear();
        clusterSeed.objective.clear();
        clusterSeed.location.clear();
        clusterSeed.description.clear();
        clusterSeed.rawQuestTitle.clear();
        clusterSeed.rawObjective.clear();
        clusterSeed.rawLocation.clear();
        clusterSeed.rawDescription.clear();
        clusterSeed.comparableQuestTitle.clear();
        clusterSeed.comparableObjective.clear();
        clusterSeed.comparableLocation.clear();
        clusterSeed.comparableDescription.clear();
        clusterSeed.rawCombinedText.clear();
        clusterSeed.qualityScore = 0;

        const SalvagedQuestEvidence salvaged =
            salvageWithinCluster(clusterSeed,
                                candidatesForCluster(candidates,
                                                     candidate.familyId,
                                                     candidate.profileId,
                                                     candidate.screenMode),
                                defaultCaptureRect);
        if (!salvaged.evidence.valid)
        {
            continue;
        }

        const int currentScore = salvageScore(salvaged);
        if (currentScore > bestScore)
        {
            bestScore = currentScore;
            best = salvaged;
        }
    }

    return bestScore >= 0 ? best : SalvagedQuestEvidence{seed};
}

} // namespace

QuestOcrReader::QuestOcrReader(QObject *parent)
    : QObject(parent)
{
}

QuestOcrReader::~QuestOcrReader()
{
}

void QuestOcrReader::scan(const QuestOcrRequest &request)
{
    ensureOcrApartment();

    QString liveTargetReason;
    const quintptr targetWindowHandle = resolveTargetWindow(request, &liveTargetReason);
    const bool liveTargetValid = targetWindowHandle != 0
        && isLiveTargetWindow(targetWindowHandle, &liveTargetReason);
    const bool userInitiatedQuestHelp = request.priority == QuestOcrRequestPriority::UserInitiated;
    const QDateTime capturedAt = QDateTime::currentDateTimeUtc();
    const QRect clientRect = resolveClientRect(targetWindowHandle, request.windowRect);

    QuestOcrEvidence evidence;
    evidence.requestId = request.requestId;
    evidence.questHelpRequestId = request.requestId;
    evidence.gameId = request.gameId;
    evidence.gameTitle = request.gameTitle;
    evidence.generation = request.generation;
    evidence.ocrGenerationId = request.generation;
    evidence.capturedAt = capturedAt;
    evidence.enqueuedAtMs = request.enqueuedAtMs;
    evidence.dispatchedAtMs = request.dispatchedAtMs;
    evidence.queueWaitMs = request.queueWaitMs;
    evidence.requestPriority = request.priority;
    evidence.lifecycleState = QuestOcrLifecycleState::Capturing;
    evidence.liveTargetValid = liveTargetValid;
    evidence.scanPurpose = request.purpose;
    evidence.screenMode = QuestScreenMode::QuestJournal;
    evidence.regionFamilyId = QStringLiteral("vision_full_quest_screen");
    evidence.profileId = QStringLiteral("vision_full_screen");

    logInfo(kQuestHelpCategory,
            QStringLiteral("semantic_capture_started requestId='%1' gameId='%2' purpose='%3' priority='%4' lifecycle='%5' queued_ms=%6 liveTarget=%7 requestedHwnd='0x%8' resolvedHwnd='0x%9' exe='%10'")
                .arg(request.requestId,
                     request.gameId,
                     scanPurposeName(request.purpose),
                     ocrPriorityName(request.priority),
                     ocrLifecycleStateName(evidence.lifecycleState),
                     QString::number(request.queueWaitMs),
                     liveTargetValid ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(request.windowHandle, 16),
                     QString::number(targetWindowHandle, 16),
                     request.targetExecutablePath));

    if (!liveTargetValid && !userInitiatedQuestHelp)
    {
        evidence.rejectionReason = canonicalQuestOcrFailure(liveTargetReason,
                                                            QStringLiteral("trusted_target_missing"));
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        emit evidenceReady(evidence);
        return;
    }
    if (!liveTargetValid)
    {
        logWarning(kQuestHelpCategory,
                   QStringLiteral("capture_target_unreliable requestId='%1' gameId='%2' reason='%3' action='user_fullscreen_fallback'")
                       .arg(request.requestId,
                            request.gameId,
                            liveTargetReason.trimmed().isEmpty()
                                ? QStringLiteral("trusted_target_missing")
                                : liveTargetReason.trimmed()));
    }

    const HWND targetWindow = reinterpret_cast<HWND>(targetWindowHandle);
    evidence.captureSourceProcessPath = executablePathForWindow(targetWindow);
    evidence.captureSourceWindowTitle = windowTitleForWindow(targetWindow);
    QString sourceMismatchReason;
    evidence.sourceIdentityTrusted = liveTargetValid
        && windowMatchesTarget(targetWindow,
                               request.targetExecutablePath.trimmed(),
                               request.gameTitle,
                               &sourceMismatchReason);
    bool forceFullscreenFallback = userInitiatedQuestHelp && !liveTargetValid;
    if (!evidence.sourceIdentityTrusted && liveTargetValid && userInitiatedQuestHelp)
    {
        forceFullscreenFallback = true;
        logWarning(kQuestHelpCategory,
                   QStringLiteral("capture_source_unreliable requestId='%1' gameId='%2' reason='%3' hwnd='0x%4' exe='%5' title='%6' action='user_fullscreen_fallback'")
                       .arg(request.requestId,
                            request.gameId,
                            canonicalQuestOcrFailure(sourceMismatchReason, QStringLiteral("capture_untrusted")),
                            QString::number(targetWindowHandle, 16),
                            evidence.captureSourceProcessPath,
                            evidence.captureSourceWindowTitle));
    }
    if (!evidence.sourceIdentityTrusted && !userInitiatedQuestHelp)
    {
        evidence.rejectionReason = canonicalQuestOcrFailure(sourceMismatchReason,
                                                            QStringLiteral("capture_untrusted"));
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("capture_source_rejected requestId='%1' gameId='%2' priority='%3' reason='%4' hwnd='0x%5' exe='%6' title='%7'")
                       .arg(request.requestId,
                            request.gameId,
                            ocrPriorityName(request.priority),
                            evidence.rejectionReason,
                            QString::number(targetWindowHandle, 16),
                            evidence.captureSourceProcessPath,
                            evidence.captureSourceWindowTitle));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        emit evidenceReady(evidence);
        return;
    }

    const quintptr captureWindowHandle = forceFullscreenFallback ? 0 : targetWindowHandle;
    const QRect captureClientRect = forceFullscreenFallback ? QRect() : clientRect;
    QRect captureRect = captureClientRect.isValid()
        ? captureClientRect
        : QuestObjectiveExtractor::recommendedQuestCaptureRect(request.gameId, captureClientRect);
    evidence.captureRect = captureRect;
    evidence.captureTrusted = targetWindowHandle != 0 || forceFullscreenFallback;
    if (!captureRect.isValid() && !forceFullscreenFallback)
    {
        evidence.rejectionReason = QStringLiteral("capture_failed");
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='capture_rect_invalid'")
                       .arg(request.requestId, request.gameId));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='capture_rect_invalid'")
                       .arg(request.requestId, request.gameId));
        emit evidenceReady(evidence);
        return;
    }
    if (!evidence.captureTrusted)
    {
        evidence.rejectionReason = QStringLiteral("capture_untrusted");
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='capture_not_trusted'")
                       .arg(request.requestId, request.gameId));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='capture_not_trusted'")
                       .arg(request.requestId, request.gameId));
        emit evidenceReady(evidence);
        return;
    }

    logInfo(kQuestHelpCategory,
            QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_START requestId='%1' gameId='%2' hwnd='0x%3' source='%4'")
                .arg(request.requestId,
                     request.gameId,
                     QString::number(captureWindowHandle, 16),
                     forceFullscreenFallback ? QStringLiteral("fullscreen_fallback")
                                             : QStringLiteral("tracked_window")));
    CapturedQuestFrame capturedFrame = captureGameWindowFrame(captureWindowHandle,
                                                              captureRect,
                                                              request.requestId,
                                                              request.gameId,
                                                              request.priority);
    evidence.captureBackend = capturedFrame.backend;
    evidence.captureBackendTrusted = capturedFrame.trusted;
    QString lastCaptureFailure = capturedFrame.failureReason.trimmed();
    const FrameValidationResult validation = capturedFrame.image.isNull()
        ? FrameValidationResult{false,
                                lastCaptureFailure.trimmed().isEmpty()
                                    ? QStringLiteral("capture_failed")
                                    : lastCaptureFailure.trimmed()}
        : validateCapturedQuestFrame(capturedFrame.image);
    if (!validation.valid)
    {
        lastCaptureFailure = validation.reason.trimmed().isEmpty()
            ? lastCaptureFailure
            : validation.reason.trimmed();
        evidence.rejectionReason = canonicalQuestOcrFailure(lastCaptureFailure,
                                                            QStringLiteral("capture_failed"));
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, evidence.rejectionReason));
        emit evidenceReady(evidence);
        return;
    }

    const QImage captured = capturedFrame.image;
    captureRect = capturedFrame.contentRect.isValid() ? capturedFrame.contentRect : captureRect;
    evidence.captureRect = captureRect;
    logInfo(kQuestHelpCategory,
            QStringLiteral("capture_frame_ready requestId='%1' gameId='%2' priority='%3' backend='%4' trusted=%5 sourceTrusted=%6 frame='%7x%8' capture='%9,%10 %11x%12'")
                .arg(request.requestId,
                     request.gameId,
                     ocrPriorityName(request.priority),
                     capturedFrame.backend,
                     capturedFrame.trusted ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.sourceIdentityTrusted ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(captured.width()),
                     QString::number(captured.height()),
                     QString::number(captureRect.x()),
                     QString::number(captureRect.y()),
                     QString::number(captureRect.width()),
                     QString::number(captureRect.height())));
    logInfo(kQuestHelpCategory,
            QStringLiteral("[QUEST_HELP] capture_success requestId='%1' gameId='%2' backend='%3' frame='%4x%5'")
                .arg(request.requestId,
                     request.gameId,
                     capturedFrame.backend,
                     QString::number(captured.width()),
                     QString::number(captured.height())));
    logInfo(kQuestHelpCategory,
            QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_OK requestId='%1' gameId='%2' source='tracked_window' method='%3' fallback=%4 size='%5x%6'")
                .arg(request.requestId,
                     request.gameId,
                     capturedFrame.backend,
                     capturedFrame.fallback ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(captured.width()),
                     QString::number(captured.height())));

    const QImage visionImage = normalizedVisionImage(captured);
    evidence.questScreenImagePng = encodedPngBytes(visionImage);
    evidence.questScreenImageHash = visualHashForImage(visionImage);
    evidence.visualFingerprint = visualHashForImage(
        visionImage.scaled(640, 360, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    evidence.valid = !evidence.questScreenImagePng.isEmpty() && !evidence.questScreenImageHash.isEmpty();
    if (!evidence.valid)
    {
        evidence.rejectionReason = QStringLiteral("capture_failed");
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] capture_failed requestId='%1' gameId='%2' reason='vision_capture_missing'")
                       .arg(request.requestId, request.gameId));
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='vision_capture_missing'")
                       .arg(request.requestId, request.gameId));
        emit evidenceReady(evidence);
        return;
    }
    if (request.priority == QuestOcrRequestPriority::UserInitiated)
    {
        const QString artifactPath = saveQuestHelpFullCaptureArtifact(request.requestId,
                                                                      capturedFrame.backend,
                                                                      visionImage);
        if (!artifactPath.isEmpty())
        {
            evidence.debugArtifactPaths.append(artifactPath);
            logInfo(kQuestHelpCategory,
                    QStringLiteral("[QUEST_HELP] debug_capture_saved requestId='%1' gameId='%2' path='%3' size='%4x%5'")
                        .arg(request.requestId,
                             request.gameId,
                             artifactPath,
                             QString::number(visionImage.width()),
                             QString::number(visionImage.height())));
        }
    }
    if (request.purpose == QuestOcrScanPurpose::MonitorProbe
        && !request.previousVisualFingerprint.trimmed().isEmpty()
        && request.previousVisualFingerprint.trimmed() == evidence.visualFingerprint)
    {
        evidence.visualFingerprintUnchanged = true;
        evidence.semanticScreenVisible = true;
        evidence.qualityScore = 88;
        evidence.lifecycleState = QuestOcrLifecycleState::Completed;
        evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
        logInfo(kQuestHelpCategory,
                QStringLiteral("ocr_skipped requestId='%1' gameId='%2' purpose='%3' fingerprint='%4' unchanged=true reason='visual_fingerprint_unchanged'")
                    .arg(request.requestId,
                         request.gameId,
                         scanPurposeName(request.purpose),
                         evidence.visualFingerprint));
        emit evidenceReady(evidence);
        return;
    }

    evidence.lifecycleState = QuestOcrLifecycleState::OcrProcessing;
    logInfo(kQuestHelpCategory,
            QStringLiteral("[QUEST_HELP] ocr_started requestId='%1' gameId='%2' backend='%3'")
                .arg(request.requestId, request.gameId, evidence.captureBackend));
    logInfo(kQuestHelpCategory,
            QStringLiteral("ocr_processing_started requestId='%1' gameId='%2' priority='%3' backend='%4' trusted=%5 queued_ms=%6")
                .arg(request.requestId,
                     request.gameId,
                     ocrPriorityName(request.priority),
                     evidence.captureBackend,
                     evidence.captureBackendTrusted ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(request.queueWaitMs)));

    const QList<QuestTextRegionSpec> regions =
        QuestObjectiveExtractor::candidateRegions(request.gameId, clientRect);
    QList<QuestTextFieldCandidate> candidates;
    QStringList visibleTextParts;
    const QPoint captureTopLeft = captureRect.topLeft();
    const QRect imageBounds(QPoint(0, 0), visionImage.size());
    const qreal scaleX = captured.width() > 0
        ? static_cast<qreal>(visionImage.width()) / static_cast<qreal>(captured.width())
        : 1.0;
    const qreal scaleY = captured.height() > 0
        ? static_cast<qreal>(visionImage.height()) / static_cast<qreal>(captured.height())
        : 1.0;

    for (const QuestTextRegionSpec &region : regions)
    {
        const QRect unscaledLocalRect = region.captureRect.translated(-captureTopLeft);
        QRect localRect(qRound(unscaledLocalRect.x() * scaleX),
                        qRound(unscaledLocalRect.y() * scaleY),
                        qMax(1, qRound(unscaledLocalRect.width() * scaleX)),
                        qMax(1, qRound(unscaledLocalRect.height() * scaleY)));
        localRect = localRect.intersected(imageBounds);
        if (!localRect.isValid())
        {
            candidates.append(makeReaderCandidate(region, QString(), QStringLiteral("region_outside_capture")));
            continue;
        }

        const QImage cropped = visionImage.copy(localRect);
        if (cropped.isNull())
        {
            candidates.append(makeReaderCandidate(region, QString(), QStringLiteral("region_crop_failed")));
            continue;
        }

        const QList<QPair<QString, QImage>> variants =
            prepareForOcrVariants(cropped, region.preprocessProfile);
        QuestTextFieldCandidate bestCandidate = makeReaderCandidate(region,
                                                                    QString(),
                                                                    QStringLiteral("empty_ocr_text"));
        QString bestRecognized;
        for (const auto &variant : variants)
        {
            if (debugArtifactsEnabled())
            {
                const QString artifactPath =
                    saveDebugArtifact(request.requestId, region.id, variant.first, variant.second);
                if (!artifactPath.isEmpty())
                {
                    evidence.debugArtifactPaths.append(artifactPath);
                }
            }

            const QString recognized = recognizeText(variant.second).trimmed();
            if (recognized.size() > bestRecognized.size())
            {
                bestRecognized = recognized;
            }

            QuestTextFieldCandidate evaluated =
                QuestObjectiveExtractor::evaluateRegionText(region, recognized);
            evaluated.variantId = variant.first;
            if (evaluated.valid)
            {
                evaluated.variantMatchCount = 1;
                evaluated.scoreBreakdown.append(QStringLiteral("variant=%1").arg(variant.first));
            }

            if (fieldCandidateBetter(evaluated, bestCandidate))
            {
                bestCandidate = evaluated;
            }
            else if (!bestCandidate.valid && bestCandidate.rejectionReason.isEmpty()
                     && !evaluated.rejectionReason.isEmpty())
            {
                bestCandidate.rejectionReason = evaluated.rejectionReason;
            }
        }

        if (!bestRecognized.isEmpty())
        {
            visibleTextParts.append(bestRecognized);
            if (!bestCandidate.valid)
            {
                bestCandidate.rawText = bestRecognized;
            }
        }
        candidates.append(bestCandidate);
    }

    evidence.visibleTextHint = joinedUniqueTexts(visibleTextParts);
    evidence.attemptedRegionIds.clear();
    evidence.cropIdsTried.clear();
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidate.regionId.isEmpty())
        {
            evidence.attemptedRegionIds.append(candidate.regionId);
            evidence.cropIdsTried.append(candidate.regionId);
        }
    }
    evidence.attemptedRegionIds.removeDuplicates();
    evidence.cropIdsTried.removeDuplicates();

    QuestOcrEvidence extracted = QuestObjectiveExtractor::buildEvidence(request.requestId,
                                                                        request.gameId,
                                                                        request.gameTitle,
                                                                        request.generation,
                                                                        capturedAt,
                                                                        liveTargetValid,
                                                                        evidence.captureTrusted,
                                                                        candidates,
                                                                        evidence.debugArtifactPaths);
    extracted.visibleTextHint = evidence.visibleTextHint;
    extracted.questScreenImagePng = evidence.questScreenImagePng;
    extracted.questScreenImageHash = evidence.questScreenImageHash;
    extracted.visualFingerprint = evidence.visualFingerprint;
    extracted.liveTargetValid = evidence.liveTargetValid;
    extracted.captureTrusted = evidence.captureTrusted;
    extracted.scanPurpose = request.purpose;
    extracted.requestPriority = request.priority;
    extracted.lifecycleState = QuestOcrLifecycleState::OcrProcessing;
    extracted.enqueuedAtMs = request.enqueuedAtMs;
    extracted.dispatchedAtMs = request.dispatchedAtMs;
    extracted.queueWaitMs = request.queueWaitMs;
    extracted.captureBackend = evidence.captureBackend;
    extracted.captureBackendTrusted = evidence.captureBackendTrusted;
    extracted.captureSourceProcessPath = evidence.captureSourceProcessPath;
    extracted.captureSourceWindowTitle = evidence.captureSourceWindowTitle;
    extracted.sourceIdentityTrusted = evidence.sourceIdentityTrusted;
    extracted.attemptedRegionIds = evidence.attemptedRegionIds;
    extracted.cropIdsTried = evidence.cropIdsTried;
    extracted.debugArtifactPaths = evidence.debugArtifactPaths;
    extracted.captureRect = extracted.captureRect.isValid() ? extracted.captureRect : captureRect;

    const QString acceptedFamily = extracted.regionFamilyId;
    const QString acceptedProfile = extracted.profileId;
    const QuestScreenMode acceptedMode = extracted.screenMode;
    const SalvagedQuestEvidence salvaged = salvageQuestEvidence(extracted, candidates, captureRect);
    extracted = salvaged.evidence;
    if (!extracted.regionFamilyId.isEmpty())
    {
        const QString acceptedClusterHint = clusterVisibleTextHint(candidates,
                                                                   extracted.regionFamilyId,
                                                                   extracted.profileId,
                                                                   extracted.screenMode);
        if (!acceptedClusterHint.isEmpty())
        {
            extracted.visibleTextHint = acceptedClusterHint;
        }
        else if (extracted.visibleTextHint.trimmed().isEmpty())
        {
            extracted.visibleTextHint = joinedUniqueTexts(QStringList{
                extracted.questTitle,
                extracted.objective,
                extracted.location,
                extracted.description
            });
        }
    }
    if (extracted.rawCombinedText.isEmpty())
    {
        extracted.rawCombinedText = joinedUniqueTexts(QStringList{
            extracted.rawQuestTitle,
            extracted.rawObjective,
            extracted.rawLocation,
            extracted.rawDescription,
            extracted.visibleTextHint
        });
    }
    extracted.semanticScreenVisible = extracted.valid
        || !extracted.visibleTextHint.trimmed().isEmpty()
        || !extracted.regionFamilyId.trimmed().isEmpty();
    const bool hasImageEvidence =
        !extracted.questScreenImagePng.isEmpty() && !extracted.questScreenImageHash.isEmpty();
    const bool imageSourceTrusted =
        extracted.captureTrusted
        && extracted.captureBackendTrusted
        && (extracted.sourceIdentityTrusted || forceFullscreenFallback);
    if (!imageSourceTrusted && extracted.rejectionReason.trimmed().isEmpty())
    {
        extracted.rejectionReason = extracted.captureBackendTrusted
            ? QStringLiteral("capture_untrusted")
            : QStringLiteral("capture_untrusted");
    }
    const bool userRequestRequiresQuestScreen =
        request.priority == QuestOcrRequestPriority::UserInitiated;
    const bool imageOnlyUserEvidence =
        userRequestRequiresQuestScreen && hasImageEvidence && imageSourceTrusted && !extracted.semanticScreenVisible;
    if (imageOnlyUserEvidence)
    {
        extracted.rejectionReason.clear();
        extracted.screenMode = QuestScreenMode::GenericTextPanel;
        extracted.regionFamilyId = QStringLiteral("vision_full_game_window");
        extracted.profileId = QStringLiteral("vision_full_screen");
        extracted.qualityScore = qMax(extracted.qualityScore, 78);
    }
    extracted.provisionalQuestSignature = questSemanticSignature(extracted);
    extracted.provisionalQuestStableSignature = questStableSignature(extracted);
    extracted.provisionalSignatureMeaningful = !extracted.provisionalQuestSignature.trimmed().isEmpty();
    const bool semanticTrustSatisfied =
        imageOnlyUserEvidence || extracted.semanticScreenVisible;
    if (!semanticTrustSatisfied && extracted.rejectionReason.trimmed().isEmpty())
    {
        extracted.rejectionReason = QStringLiteral("quest_screen_not_visible");
    }
    else if (!extracted.valid && extracted.semanticScreenVisible && extracted.rejectionReason.trimmed().isEmpty())
    {
        extracted.rejectionReason = QStringLiteral("quest_evidence_too_weak");
    }
    extracted.valid = hasImageEvidence && imageSourceTrusted && semanticTrustSatisfied;
    if (!extracted.semanticScreenVisible && extracted.rejectionReason.trimmed().isEmpty())
    {
        extracted.rejectionReason = QStringLiteral("quest_screen_not_visible");
    }
    if (!extracted.valid)
    {
        extracted.rejectionReason = canonicalQuestOcrFailure(
            extracted.rejectionReason,
            extracted.semanticScreenVisible
                ? QStringLiteral("quest_evidence_too_weak")
                : QStringLiteral("quest_screen_not_visible"));
    }
    if (extracted.valid)
    {
        extracted.rejectionReason.clear();
        if (forceFullscreenFallback)
        {
            extracted.sourceIdentityTrusted = true;
            extracted.regionFamilyId = extracted.regionFamilyId.trimmed().isEmpty()
                ? QStringLiteral("vision_fullscreen_fallback")
                : extracted.regionFamilyId;
            extracted.profileId = QStringLiteral("vision_full_screen");
        }
    }
    evidence = extracted;
    evidence.lifecycleState = QuestOcrLifecycleState::Completed;
    evidence.completedAtMs = QDateTime::currentMSecsSinceEpoch();
    evidence.captureRect = captureRect;
    evidence.qualityScore = evidence.questScreenImagePng.isEmpty()
        ? 0
        : qMax(evidence.qualityScore, evidence.visibleTextHint.isEmpty() ? 78 : 90);
    if (evidence.semanticScreenVisible)
    {
        logInfo(kQuestHelpCategory,
                QStringLiteral("[QUEST_HELP] ocr_success requestId='%1' gameId='%2' layout='%3' visible_hint_len=%4")
                    .arg(request.requestId,
                         request.gameId,
                         QuestObjectiveExtractor::screenModeName(evidence.screenMode),
                         QString::number(evidence.visibleTextHint.size())));
    }
    else
    {
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] ocr_failed requestId='%1' gameId='%2' reason='%3' image_forwarded=%4")
                       .arg(request.requestId,
                            request.gameId,
                            evidence.rejectionReason.trimmed().isEmpty()
                                ? QStringLiteral("local_ocr_empty")
                                : evidence.rejectionReason,
                            evidence.valid ? QStringLiteral("true") : QStringLiteral("false")));
    }

    const auto sourceFamily = [&](const QuestTextFieldCandidate &source,
                                  const QString &fieldText) {
        if (fieldText.trimmed().isEmpty())
        {
            return QString();
        }
        return source.valid ? source.familyId : evidence.regionFamilyId;
    };
    const auto sourceProfile = [&](const QuestTextFieldCandidate &source,
                                   const QString &fieldText) {
        if (fieldText.trimmed().isEmpty())
        {
            return QString();
        }
        return source.valid ? source.profileId : evidence.profileId;
    };
    const auto sourceMode = [&](const QuestTextFieldCandidate &source,
                                const QString &fieldText) {
        if (fieldText.trimmed().isEmpty())
        {
            return QStringLiteral("unknown");
        }
        return QuestObjectiveExtractor::screenModeName(source.valid ? source.screenMode
                                                                    : evidence.screenMode);
    };
    const auto sourceMatchesAccepted = [&](const QuestTextFieldCandidate &source,
                                           const QString &fieldText) {
        if (fieldText.trimmed().isEmpty())
        {
            return false;
        }
        const QString family = source.valid ? source.familyId : evidence.regionFamilyId;
        const QString profile = source.valid ? source.profileId : evidence.profileId;
        const QuestScreenMode mode = source.valid ? source.screenMode : evidence.screenMode;
        return !acceptedFamily.isEmpty()
            && family == acceptedFamily
            && profile == acceptedProfile
            && mode == acceptedMode;
    };

    logDebug(kQuestHelpCategory,
             QStringLiteral("vision_capture requestId='%1' generation=%2 gameId='%3' purpose='%4' priority='%5' lifecycle='%6' queued_ms=%7 backend='%8' backendTrusted=%9 sourceTrusted=%10 liveTarget=%11 trusted=%12 mode='%13' family='%14' valid=%15 quality=%16 reason='%17' hash='%18' fingerprint='%19' visible_hint_len=%20 capture='%21,%22 %23x%24'")
                 .arg(request.requestId,
                      QString::number(request.generation),
                      request.gameId,
                      scanPurposeName(request.purpose),
                      ocrPriorityName(request.priority),
                      ocrLifecycleStateName(evidence.lifecycleState),
                      QString::number(request.queueWaitMs),
                      evidence.captureBackend,
                      evidence.captureBackendTrusted ? QStringLiteral("true") : QStringLiteral("false"),
                      evidence.sourceIdentityTrusted ? QStringLiteral("true") : QStringLiteral("false"),
                      liveTargetValid ? QStringLiteral("true") : QStringLiteral("false"),
                      evidence.captureTrusted ? QStringLiteral("true") : QStringLiteral("false"),
                      QuestObjectiveExtractor::screenModeName(evidence.screenMode),
                      evidence.regionFamilyId,
                      evidence.valid ? QStringLiteral("true") : QStringLiteral("false"),
                      QString::number(evidence.qualityScore),
                      evidence.rejectionReason,
                      evidence.questScreenImageHash,
                      evidence.visualFingerprint,
                      QString::number(evidence.visibleTextHint.size()),
                      QString::number(captureRect.x()),
                      QString::number(captureRect.y()),
                      QString::number(captureRect.width()),
                      QString::number(captureRect.height())));
    logInfo(kQuestHelpCategory,
            QStringLiteral("semantic_capture_ready requestId='%1' gameId='%2' purpose='%3' fingerprint='%4' unchanged=%5 quest_visible=%6 provisional_signature='%7'")
                .arg(request.requestId,
                     request.gameId,
                     scanPurposeName(request.purpose),
                     evidence.visualFingerprint,
                     evidence.visualFingerprintUnchanged ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.semanticScreenVisible ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.provisionalQuestSignature));
    logInfo(kQuestHelpCategory,
            QStringLiteral("extraction_fields_final requestId='%1' gameId='%2' accepted_family='%3' accepted_profile='%4' accepted_mode='%5' title='%6' title_source_family='%7' title_source_profile='%8' title_source_mode='%9' title_from_accepted_family=%10 objective='%11' objective_source_family='%12' objective_source_profile='%13' objective_source_mode='%14' objective_from_accepted_family=%15 description='%16' description_source_family='%17' description_source_profile='%18' description_source_mode='%19' description_from_accepted_family=%20")
                .arg(request.requestId,
                     request.gameId,
                     evidence.regionFamilyId,
                     evidence.profileId,
                     QuestObjectiveExtractor::screenModeName(evidence.screenMode),
                     previewText(evidence.questTitle, 180),
                     sourceFamily(salvaged.titleSource, evidence.questTitle),
                     sourceProfile(salvaged.titleSource, evidence.questTitle),
                     sourceMode(salvaged.titleSource, evidence.questTitle),
                     sourceMatchesAccepted(salvaged.titleSource, evidence.questTitle)
                         ? QStringLiteral("true")
                         : QStringLiteral("false"),
                     previewText(evidence.objective, 180),
                     sourceFamily(salvaged.objectiveSource, evidence.objective),
                     sourceProfile(salvaged.objectiveSource, evidence.objective),
                     sourceMode(salvaged.objectiveSource, evidence.objective),
                     sourceMatchesAccepted(salvaged.objectiveSource, evidence.objective)
                         ? QStringLiteral("true")
                         : QStringLiteral("false"),
                     previewText(evidence.description, 220),
                     sourceFamily(salvaged.descriptionSource, evidence.description),
                     sourceProfile(salvaged.descriptionSource, evidence.description),
                     sourceMode(salvaged.descriptionSource, evidence.description),
                     sourceMatchesAccepted(salvaged.descriptionSource, evidence.description)
                         ? QStringLiteral("true")
                         : QStringLiteral("false")));

emit evidenceReady(evidence);
}

quintptr QuestOcrReader::resolveTargetWindow(const QuestOcrRequest &request, QString *reason) const
{
    if (reason != nullptr)
    {
        reason->clear();
    }

    const QString targetExecutablePath = request.targetExecutablePath.trimmed();
    QString rejectedRequestedWindowReason;
    const HWND requestedWindow = reinterpret_cast<HWND>(request.windowHandle);
    if (requestedWindow != nullptr && IsWindow(requestedWindow) != FALSE)
    {
        QString rejectionReason;
        if (!isRejectedCaptureWindow(request.windowHandle, targetExecutablePath, request.gameTitle, &rejectionReason))
        {
            logInfo(kQuestHelpCategory,
                    QStringLiteral("[QUEST_HELP] resolve_game_window requestId='%1' gameId='%2' source='requested' status='success' hwnd='0x%3'")
                        .arg(request.requestId,
                             request.gameId,
                             QString::number(request.windowHandle, 16)));
            logInfo(kQuestHelpCategory,
                    QStringLiteral("target_window_resolved requestId='%1' gameId='%2' hwnd='0x%3' source='requested' exe='%4' title='%5'")
                        .arg(request.requestId,
                             request.gameId,
                             QString::number(request.windowHandle, 16),
                             executablePathForWindow(requestedWindow),
                             windowTitleForWindow(requestedWindow)));
            return request.windowHandle;
        }
        logWarning(kQuestHelpCategory,
                   QStringLiteral("target_window_rejected requestId='%1' gameId='%2' reason='%3'")
                       .arg(request.requestId, request.gameId, rejectionReason));
        if (rejectionReason == QStringLiteral("livegame_window_rejected")
            || rejectionReason == QStringLiteral("non_game_window_rejected"))
        {
            rejectedRequestedWindowReason = rejectionReason;
        }
    }

    if (targetExecutablePath.isEmpty() && request.gameTitle.trimmed().isEmpty())
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("target_executable_missing");
        }
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] resolve_game_window requestId='%1' gameId='%2' status='failed' reason='target_executable_missing'")
                       .arg(request.requestId, request.gameId));
        return 0;
    }

    WindowSearchContext context;
    context.targetExecutablePath = targetExecutablePath;
    context.gameTitle = request.gameTitle.trimmed();
    EnumWindows(findTargetWindowProc, reinterpret_cast<LPARAM>(&context));
    if (context.bestWindow == nullptr)
    {
        if (reason != nullptr)
        {
            *reason = rejectedRequestedWindowReason.isEmpty()
                ? QStringLiteral("game_window_not_found")
                : rejectedRequestedWindowReason;
        }
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] resolve_game_window requestId='%1' gameId='%2' status='failed' reason='%3'")
                       .arg(request.requestId,
                            request.gameId,
                            rejectedRequestedWindowReason.isEmpty()
                                ? QStringLiteral("game_window_not_found")
                                : rejectedRequestedWindowReason));
        return 0;
    }

    logInfo(kQuestHelpCategory,
            QStringLiteral("[QUEST_HELP] resolve_game_window requestId='%1' gameId='%2' source='enumerated' status='success' hwnd='0x%3'")
                .arg(request.requestId,
                     request.gameId,
                     QString::number(reinterpret_cast<quintptr>(context.bestWindow), 16)));
    logInfo(kQuestHelpCategory,
            QStringLiteral("target_window_resolved requestId='%1' gameId='%2' hwnd='0x%3' source='enumerated' exe='%4' title='%5'")
                .arg(request.requestId,
                     request.gameId,
                     QString::number(reinterpret_cast<quintptr>(context.bestWindow), 16),
                     executablePathForWindow(context.bestWindow),
                     windowTitleForWindow(context.bestWindow)));
    return reinterpret_cast<quintptr>(context.bestWindow);
}

QRect QuestOcrReader::resolveClientRect(const quintptr windowHandle, const QRect &fallbackWindowRect) const
{
    const HWND window = reinterpret_cast<HWND>(windowHandle);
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

    return fallbackWindowRect;
}

bool QuestOcrReader::isLiveTargetWindow(const quintptr windowHandle, QString *reason) const
{
    const HWND window = reinterpret_cast<HWND>(windowHandle);
    if (reason != nullptr)
    {
        reason->clear();
    }

    if (window == nullptr || IsWindow(window) == FALSE)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("invalid_window_handle");
        }
        return false;
    }

    if (IsWindowVisible(window) == FALSE)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("window_not_visible");
        }
        return false;
    }

    if (IsIconic(window) != FALSE)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("window_minimized");
        }
        return false;
    }

    return true;
}

bool QuestOcrReader::isRejectedCaptureWindow(const quintptr windowHandle,
                                              const QString &targetExecutablePath,
                                              const QString &gameTitle,
                                              QString *reason) const
{
    const HWND window = reinterpret_cast<HWND>(windowHandle);
    if (reason != nullptr)
    {
        reason->clear();
    }
    if (window == nullptr || IsWindow(window) == FALSE)
    {
        if (reason != nullptr)
        {
            *reason = QStringLiteral("invalid_window_handle");
        }
        return true;
    }

    QString mismatchReason;
    const bool matches = windowMatchesTarget(window, targetExecutablePath, gameTitle, &mismatchReason);
    if (!matches && !targetExecutablePath.trimmed().isEmpty())
    {
        if (reason != nullptr)
        {
            *reason = mismatchReason;
        }
        return true;
    }
    if (!matches && targetExecutablePath.trimmed().isEmpty())
    {
        const QString windowExecutablePath = executablePathForWindow(window);
        const QString processName = QFileInfo(windowExecutablePath).fileName().toCaseFolded();
        const bool rejected = windowExecutablePath.trimmed().isEmpty()
            || isSelfExecutablePath(windowExecutablePath)
            || isKnownNonGameProcessName(processName);
        if (rejected && reason != nullptr)
        {
            *reason = mismatchReason;
        }
        return rejected;
    }
    return false;
}

CapturedQuestFrame QuestOcrReader::captureGameWindowFrame(const quintptr windowHandle,
                                                          const QRect &clientRect,
                                                          const QString &requestId,
                                                          const QString &gameId,
                                                          const QuestOcrRequestPriority priority) const
{
    const HWND window = reinterpret_cast<HWND>(windowHandle);
    const bool forceWgcFailureForDebug =
        debugArtifactsEnabled() && qEnvironmentVariableIsSet("LIVEGAME_QUEST_HELP_FORCE_WGC_FAIL");

    CapturedQuestFrame captured;
    if (forceWgcFailureForDebug)
    {
        captured.backend = QStringLiteral("WGC");
        captured.sourceMethod = QStringLiteral("tracked_window");
        captured.trusted = true;
        captured.failureReason = QStringLiteral("wgc_forced_failure_debug");
    }
    else
    {
        captured = captureWindowWithWgc(window, clientRect);
        captured.sourceMethod = QStringLiteral("tracked_window");
    }

    const auto captureInvalidReason = [](const CapturedQuestFrame &frame) {
        if (frame.image.isNull())
        {
            return frame.failureReason.trimmed().isEmpty()
                ? QStringLiteral("capture_failed")
                : frame.failureReason.trimmed();
        }
        const FrameValidationResult validation = validateCapturedQuestFrame(frame.image);
        return validation.valid ? QString() : validation.reason.trimmed();
    };

    QString wgcFailureReason = captureInvalidReason(captured);
    if (wgcFailureReason.isEmpty())
    {
        captured.trusted = true;
        logInfo(kQuestHelpCategory,
                QStringLiteral("capture_backend_used requestId='%1' gameId='%2' backend='WGC' trusted=true frame='%3x%4'")
                    .arg(requestId,
                         gameId,
                         QString::number(captured.image.width()),
                         QString::number(captured.image.height())));
        return captured;
    }

    logWarning(kQuestHelpCategory,
               QStringLiteral("capture_backend_failed requestId='%1' gameId='%2' backend='WGC' trusted=true reason='%3'")
                   .arg(requestId, gameId, wgcFailureReason));
    if (wgcFailureReason == QStringLiteral("capture_failed_black_frame")
        || wgcFailureReason == QStringLiteral("capture_failed_low_contrast"))
    {
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_BLACK_OR_EMPTY requestId='%1' gameId='%2' method='WGC' reason='%3' size='%4x%5'")
                       .arg(requestId,
                            gameId,
                            wgcFailureReason,
                            QString::number(captured.image.width()),
                            QString::number(captured.image.height())));
    }

    CapturedQuestFrame dxgi = captureWindowWithDxgiDuplication(clientRect);
    dxgi.fallback = true;
    dxgi.backend = QStringLiteral("DXGI");
    dxgi.sourceMethod = QStringLiteral("desktop_duplication_crop");
    QString dxgiFailureReason = captureInvalidReason(dxgi);
    if (dxgiFailureReason.isEmpty())
    {
        dxgi.trusted = true;
        logInfo(kQuestHelpCategory,
                QStringLiteral("capture_backend_used requestId='%1' gameId='%2' backend='DXGI' trusted=true fallback=true source='desktop_duplication_crop' frame='%3x%4' prior='%5'")
                    .arg(requestId,
                         gameId,
                         QString::number(dxgi.image.width()),
                         QString::number(dxgi.image.height()),
                         wgcFailureReason));
        return dxgi;
    }

    logWarning(kQuestHelpCategory,
               QStringLiteral("capture_backend_failed requestId='%1' gameId='%2' backend='DXGI' trusted=false reason='%3' prior='%4'")
                   .arg(requestId, gameId, dxgiFailureReason, wgcFailureReason));
    if (dxgiFailureReason == QStringLiteral("capture_failed_black_frame")
        || dxgiFailureReason == QStringLiteral("capture_failed_low_contrast"))
    {
        logWarning(kQuestHelpCategory,
                   QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_BLACK_OR_EMPTY requestId='%1' gameId='%2' method='DXGI' reason='%3' size='%4x%5'")
                       .arg(requestId,
                            gameId,
                            dxgiFailureReason,
                            QString::number(dxgi.image.width()),
                            QString::number(dxgi.image.height())));
    }

    if (priority == QuestOcrRequestPriority::UserInitiated)
    {
        const QRect monitorRect = monitorRectForWindowOrRect(window, clientRect);
        CapturedQuestFrame fullScreen = captureWindowWithDxgiDuplication(monitorRect);
        fullScreen.fallback = true;
        fullScreen.backend = QStringLiteral("FULLSCREEN");
        fullScreen.sourceMethod = QStringLiteral("desktop_duplication_monitor");
        const QString fullScreenFailureReason = captureInvalidReason(fullScreen);
        if (fullScreenFailureReason.isEmpty())
        {
            fullScreen.trusted = true;
            logInfo(kQuestHelpCategory,
                    QStringLiteral("capture_backend_used requestId='%1' gameId='%2' backend='FULLSCREEN' trusted=true fallback=true source='desktop_duplication_monitor' frame='%3x%4' prior='%5|%6'")
                        .arg(requestId,
                             gameId,
                             QString::number(fullScreen.image.width()),
                             QString::number(fullScreen.image.height()),
                             wgcFailureReason,
                             dxgiFailureReason));
            return fullScreen;
        }
        logWarning(kQuestHelpCategory,
                   QStringLiteral("capture_backend_failed requestId='%1' gameId='%2' backend='FULLSCREEN' trusted=false reason='%3' prior='%4|%5'")
                       .arg(requestId,
                            gameId,
                            fullScreenFailureReason,
                            wgcFailureReason,
                            dxgiFailureReason));
    }

    CapturedQuestFrame failed;
    failed.backend = dxgi.backend.trimmed().isEmpty() ? QStringLiteral("WGC") : dxgi.backend;
    failed.sourceMethod = QStringLiteral("capture_ladder");
    failed.trusted = false;
    failed.fallback = true;
    failed.failureReason = QStringLiteral("trusted_capture_unavailable:%1")
                               .arg(dxgiFailureReason.trimmed().isEmpty()
                                        ? wgcFailureReason
                                        : dxgiFailureReason);
    logWarning(kQuestHelpCategory,
               QStringLiteral("[QUEST_HELP] QUEST_CAPTURE_FAIL requestId='%1' gameId='%2' reason='%3'")
                   .arg(requestId, gameId, failed.failureReason));
    return failed;
}

QList<QPair<QString, QImage>> QuestOcrReader::prepareForOcrVariants(const QImage &image,
                                                                    const QuestPreprocessProfile profile) const
{
    QList<QPair<QString, QImage>> variants;
    if (image.isNull())
    {
        return variants;
    }

    QImage base = image.convertToFormat(QImage::Format_ARGB32);
    const int minTargetWidth = profile == QuestPreprocessProfile::BodyText ? 1200 : 900;
    if (base.width() < minTargetWidth)
    {
        base = base.scaledToWidth(minTargetWidth, Qt::SmoothTransformation);
    }

    const double contrastScale = profile == QuestPreprocessProfile::BodyText ? 2.0 : 2.25;
    const int threshold = profile == QuestPreprocessProfile::BodyText ? 150 : 165;
    const int softThreshold = profile == QuestPreprocessProfile::BodyText ? 138 : 152;

    const QImage contrast = contrastBoostedImage(base, contrastScale);
    const QImage sharpened = sharpenedImage(contrast);
    variants.append(qMakePair(QStringLiteral("contrast"), contrast));
    variants.append(qMakePair(QStringLiteral("threshold"), thresholdImage(contrast, threshold)));
    variants.append(qMakePair(QStringLiteral("soft_threshold"), thresholdImage(contrast, softThreshold)));
    variants.append(qMakePair(QStringLiteral("sharpen"), sharpened));
    return variants;
}

QString QuestOcrReader::recognizeText(const QImage &image) const
{
    if (image.isNull())
    {
        return {};
    }

    try
    {
        static const auto engine = createOcrEngine();
        if (engine == nullptr)
        {
            return {};
        }

        const auto bitmap = softwareBitmapFromImage(image);
        const auto result = engine.RecognizeAsync(bitmap).get();
        QStringList lines;
        const auto ocrLines = result.Lines();
        const uint32_t lineCount = ocrLines.Size();
        for (uint32_t index = 0; index < lineCount; ++index)
        {
            const auto line = ocrLines.GetAt(index);
            const QString text = QString::fromWCharArray(line.Text().c_str()).trimmed();
            if (!text.isEmpty())
            {
                lines.append(text);
            }
        }

        return lines.join(QStringLiteral("\n"));
    }
    catch (...)
    {
        return {};
    }
}

QString QuestOcrReader::saveDebugArtifact(const QString &requestId,
                                          const QString &regionId,
                                          const QString &variantId,
                                          const QImage &image) const
{
    if (!debugArtifactsEnabled() || image.isNull())
    {
        return {};
    }

    const QString basePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (basePath.isEmpty())
    {
        return {};
    }

    QDir directory(basePath);
    if (!directory.mkpath(QStringLiteral("quest_help_debug")))
    {
        return {};
    }

    const QString fileName = QStringLiteral("quest_%1_%2_%3.png")
        .arg(requestId.isEmpty() ? QStringLiteral("unknown") : requestId,
             regionId,
             variantId);
    const QString path = directory.filePath(QStringLiteral("quest_help_debug/%1").arg(fileName));
    if (!image.save(path))
    {
        return {};
    }

    return path;
}





