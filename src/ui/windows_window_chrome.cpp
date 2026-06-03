#include "ui/windows_window_chrome.h"

#include <QWidget>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace livegame::ui
{

void applyModernWindowsChrome(QWidget *window)
{
#if defined(Q_OS_WIN)
    if (window == nullptr)
    {
        return;
    }

    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (hwnd == nullptr)
    {
        return;
    }

    constexpr DWORD kUseImmersiveDarkMode = 20;
    constexpr DWORD kUseImmersiveDarkModeFallback = 19;
    constexpr DWORD kWindowCornerPreference = 33;
    constexpr DWORD kSystemBackdropType = 38;
    constexpr int kDarkEnabled = 1;
    constexpr int kCornerRound = 2;
    constexpr int kBackdropMainWindow = 2;

    HRESULT result = DwmSetWindowAttribute(hwnd,
                                           kUseImmersiveDarkMode,
                                           &kDarkEnabled,
                                           sizeof(kDarkEnabled));
    if (FAILED(result))
    {
        DwmSetWindowAttribute(hwnd,
                              kUseImmersiveDarkModeFallback,
                              &kDarkEnabled,
                              sizeof(kDarkEnabled));
    }

    DwmSetWindowAttribute(hwnd,
                          kWindowCornerPreference,
                          &kCornerRound,
                          sizeof(kCornerRound));

    DwmSetWindowAttribute(hwnd,
                          kSystemBackdropType,
                          &kBackdropMainWindow,
                          sizeof(kBackdropMainWindow));
#else
    Q_UNUSED(window);
#endif
}

} // namespace livegame::ui
