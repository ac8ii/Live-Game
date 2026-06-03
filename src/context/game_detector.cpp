#include "context/game_detector.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRect>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <string>

#include <qt_windows.h>

namespace
{

QString normalizedComponent(QString text)
{
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return text.simplified();
}

QString queryWindowTitle(const HWND window)
{
    if (window == nullptr)
    {
        return {};
    }

    const int titleLength = GetWindowTextLengthW(window);
    if (titleLength <= 0)
    {
        return {};
    }

    std::wstring buffer(static_cast<size_t>(titleLength) + 1, L'\0');
    const int written = GetWindowTextW(window, buffer.data(), titleLength + 1);
    if (written <= 0)
    {
        return {};
    }

    return QString::fromWCharArray(buffer.data(), written).trimmed();
}

QString queryExecutablePath(const DWORD processId)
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

qint64 queryProcessCreationTimeMs(const DWORD processId)
{
    if (processId == 0)
    {
        return 0;
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr)
    {
        return 0;
    }

    FILETIME creationTime{};
    FILETIME exitTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    const BOOL ok = GetProcessTimes(processHandle, &creationTime, &exitTime, &kernelTime, &userTime);
    CloseHandle(processHandle);
    if (ok == FALSE)
    {
        return 0;
    }

    ULARGE_INTEGER ticks{};
    ticks.LowPart = creationTime.dwLowDateTime;
    ticks.HighPart = creationTime.dwHighDateTime;
    constexpr quint64 kFileTimeTicksPerMs = 10000ULL;
    constexpr quint64 kUnixEpochFileTimeMs = 11644473600000ULL;
    const quint64 fileTimeMs = ticks.QuadPart / kFileTimeTicksPerMs;
    return fileTimeMs > kUnixEpochFileTimeMs
        ? static_cast<qint64>(fileTimeMs - kUnixEpochFileTimeMs)
        : 0;
}

QRect queryWindowRect(const HWND window)
{
    if (window == nullptr)
    {
        return {};
    }

    RECT rect{};
    if (GetWindowRect(window, &rect) == FALSE)
    {
        return {};
    }

    return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
}

QString processNameFromPath(const QString &path)
{
    if (path.trimmed().isEmpty())
    {
        return {};
    }

    return QFileInfo(path).fileName().trimmed();
}

bool sameExecutablePath(const QString &left, const QString &right)
{
    const QString leftPath = QDir::toNativeSeparators(QFileInfo(left.trimmed()).absoluteFilePath()).toCaseFolded();
    const QString rightPath = QDir::toNativeSeparators(QFileInfo(right.trimmed()).absoluteFilePath()).toCaseFolded();
    return !leftPath.isEmpty() && !rightPath.isEmpty() && leftPath == rightPath;
}

bool isSelfExecutablePath(const QString &path)
{
    const QString applicationPath = QCoreApplication::applicationFilePath().trimmed();
    return !path.trimmed().isEmpty()
        && !applicationPath.isEmpty()
        && sameExecutablePath(path, applicationPath);
}

bool isExcludedProcessName(const QString &processName)
{
    static const QSet<QString> excludedProcesses{
        QStringLiteral("explorer.exe"),
        QStringLiteral("applicationframehost.exe"),
        QStringLiteral("searchhost.exe"),
        QStringLiteral("textinputhost.exe"),
        QStringLiteral("shellexperiencehost.exe"),
        QStringLiteral("chrome.exe"),
        QStringLiteral("msedge.exe"),
        QStringLiteral("firefox.exe"),
        QStringLiteral("brave.exe"),
        QStringLiteral("opera.exe"),
        QStringLiteral("opera_gx.exe"),
        QStringLiteral("vivaldi.exe"),
        QStringLiteral("iexplore.exe"),
        QStringLiteral("livegame.exe")
    };
    return excludedProcesses.contains(processName.trimmed().toCaseFolded());
}

bool isFullscreenLikeWindow(const HWND window, const QRect &windowRect)
{
    if (window == nullptr || !windowRect.isValid())
    {
        return false;
    }

    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (monitor == nullptr)
    {
        return false;
    }

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (GetMonitorInfoW(monitor, &monitorInfo) == FALSE)
    {
        return false;
    }

    const QRect monitorRect(monitorInfo.rcMonitor.left,
                            monitorInfo.rcMonitor.top,
                            monitorInfo.rcMonitor.right - monitorInfo.rcMonitor.left,
                            monitorInfo.rcMonitor.bottom - monitorInfo.rcMonitor.top);
    return monitorRect.isValid()
        && qAbs(windowRect.left() - monitorRect.left()) <= 4
        && qAbs(windowRect.top() - monitorRect.top()) <= 4
        && qAbs(windowRect.width() - monitorRect.width()) <= 8
        && qAbs(windowRect.height() - monitorRect.height()) <= 8;
}

}

bool GameDetectionResult::isValid() const
{
    return !rejected && (processId != 0 || !processName.trimmed().isEmpty() || !windowTitle.trimmed().isEmpty());
}

GameDetectionResult GameDetector::detectForegroundGame()
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const HWND foregroundWindow = GetForegroundWindow();
    const quintptr windowHandle = reinterpret_cast<quintptr>(foregroundWindow);

    if (windowHandle != 0
        && windowHandle == m_cachedWindowHandle
        && (nowMs - m_lastQueryMs) < MinimumQueryIntervalMs)
    {
        return m_cachedResult;
    }

    GameDetectionResult result;
    result.detectedAt = QDateTime::currentDateTimeUtc();
    result.windowHandle = windowHandle;

    if (foregroundWindow == nullptr)
    {
        m_cachedWindowHandle = 0;
        m_lastQueryMs = nowMs;
        m_cachedResult = result;
        return result;
    }

    DWORD processId = 0;
    GetWindowThreadProcessId(foregroundWindow, &processId);

    result.processId = processId;
    result.windowTitle = queryWindowTitle(foregroundWindow);
    result.executablePath = queryExecutablePath(processId);
    result.processName = processNameFromPath(result.executablePath);
    result.processCreationTimeMs = queryProcessCreationTimeMs(processId);
    result.windowRect = queryWindowRect(foregroundWindow);
    result.visible = IsWindowVisible(foregroundWindow) != FALSE;
    result.fullscreenLike = isFullscreenLikeWindow(foregroundWindow, result.windowRect);

    const QString normalizedProcess = normalizedComponent(QFileInfo(result.processName).completeBaseName());
    const QString normalizedTitle = normalizedComponent(result.windowTitle);
    result.normalizedSignature = QStringList{normalizedProcess, normalizedTitle}.join(QLatin1Char(' ')).simplified();

    if (result.executablePath.trimmed().isEmpty())
    {
        result.rejected = true;
        result.rejectionReason = QStringLiteral("missing_executable_path");
    }
    else if (isSelfExecutablePath(result.executablePath))
    {
        result.rejected = true;
        result.rejectionReason = QStringLiteral("self_process");
    }
    else if (isExcludedProcessName(result.processName))
    {
        result.rejected = true;
        result.rejectionReason = QStringLiteral("excluded_process");
    }
    else if (!result.visible)
    {
        result.rejected = true;
        result.rejectionReason = QStringLiteral("not_visible");
    }

    if (!normalizedProcess.isEmpty())
    {
        result.confidence += 0.45;
    }
    if (!normalizedTitle.isEmpty())
    {
        result.confidence += 0.30;
    }
    if (result.visible)
    {
        result.confidence += 0.10;
    }
    if (!result.executablePath.isEmpty())
    {
        result.confidence += 0.10;
    }
    if (result.windowRect.isValid())
    {
        result.confidence += 0.05;
    }
    if (result.fullscreenLike)
    {
        result.confidence += 0.05;
    }
    if (result.rejected)
    {
        result.confidence = qMin(result.confidence, 0.10);
    }

    result.confidence = qBound(0.0, result.confidence, 0.95);

    m_cachedWindowHandle = windowHandle;
    m_lastQueryMs = nowMs;
    m_cachedResult = result;
    return result;
}

void GameDetector::reset()
{
    m_cachedResult = GameDetectionResult{};
    m_cachedWindowHandle = 0;
    m_lastQueryMs = 0;
}
