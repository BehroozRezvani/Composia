#pragma once
#include "Scene.hpp"
#include <wil/resource.h>
#include <wil/result.h>
#include <string>

namespace bench {
constexpr UINT redraw = WM_APP + 1;
constexpr RECT marker{8, 8, 16, 16};
constexpr int ink(int frame) { return frame == 0 ? 1 : (frame & 1) * 2; }
inline std::wstring title(DWORD pid) { return L"Composia presentation " + std::to_wstring(pid); }

template<class Target, class Brush>
void window_rectangles(Target* target, int frame, Brush brush) {
    auto fill = [&](RECT r, int index) {
        target->FillRectangle({float(r.left), float(r.top), float(r.right), float(r.bottom)}, brush(index));
    };
    scene(0, fill);
    fill(marker, ink(frame));
}

// Each backend owns the same 640 x 360 physical-pixel client area. Redraw
// the entire scene, changing only a small marker to avoid flashing the window.
template<class Renderer>
int display(DWORD flags = 0) try {
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"ComposiaPresentation";
    type.lpfnWndProc = DefWindowProcW;
    THROW_LAST_ERROR_IF(!RegisterClassW(&type));
    RECT work{};
    THROW_IF_WIN32_BOOL_FALSE(SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0));
    wil::unique_hwnd window{CreateWindowExW(flags | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, type.lpszClassName,
        title(GetCurrentProcessId()).c_str(), WS_POPUP, work.left + 16, work.top + 16, width, height,
        nullptr, nullptr, type.hInstance, nullptr)};
    THROW_LAST_ERROR_IF(!window);
    const auto hwnd = window.get();
    Renderer renderer{hwnd};
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
        SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW));
    UpdateWindow(hwnd);
    renderer.present(0);
    // Exit even if the observer goes away.
    auto last = GetTickCount64();
    THROW_LAST_ERROR_IF(!SetTimer(hwnd, 1, 1000, nullptr));
    MSG msg{};
    while (IsWindow(hwnd)) {
        const auto result = GetMessageW(&msg, nullptr, 0, 0);
        THROW_LAST_ERROR_IF(result == -1);
        if (!result || (msg.hwnd == hwnd && msg.message == WM_CLOSE)) { break; }
        if (msg.hwnd == hwnd && msg.message == redraw) {
            renderer.present(static_cast<int>(msg.wParam));
            last = GetTickCount64();
        } else {
            DispatchMessageW(&msg);
            if (GetTickCount64() - last >= 5000) { return 1; }
        }
    }
    return 0;
} catch (const std::exception& ex) {
    std::fprintf(stderr, "%s\n", ex.what());
    return 1;
}
}
