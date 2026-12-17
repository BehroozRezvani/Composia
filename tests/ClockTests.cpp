#include "support/TestSupport.hpp"
#include "../examples/clock/Clock.hpp"

using namespace composia;
using namespace std::chrono_literals;
using testing::require;

namespace {
void buttons(Application& app) {
    clockwork::Clock clock{app};
    clock.show(SW_SHOWNOACTIVATE);
    const auto press = [&](const wchar_t* name) {
        const auto child = FindWindowExW(clock.hwnd(), nullptr, nullptr, name);
        require(child && IsWindowVisible(child) && IsWindowEnabled(child), "Clock button unavailable");
        SendMessageW(child, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
        SendMessageW(child, WM_LBUTTONUP, 0, MAKELPARAM(10, 10));
        UpdateWindow(clock.hwnd());
        clock.rethrow_callback_error();
    };
    RECT bounds{}, before{}, after{};
    GetWindowRect(clock.hwnd(), &bounds);
    const auto point = MAKELPARAM(bounds.left + 10, bounds.top + 10);
    require(SendMessageW(clock.hwnd(), WM_NCHITTEST, 0, point) == HTCAPTION, "Face is not draggable");
    const auto button = FindWindowExW(clock.hwnd(), nullptr, nullptr, L"Timer");
    GetWindowRect(button, &before);
    MoveWindow(button, 1, 1, 10, 10, FALSE);
    SendMessageW(clock.hwnd(), WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&bounds));
    GetWindowRect(button, &after);
    require(EqualRect(&before, &after), "DPI change did not lay out the buttons");
    press(L"Timer");
    press(L"+1 min");
    for (int i = 0; i < 5; ++i) { press(L"−1 min"); }
    require(!IsWindowEnabled(FindWindowExW(clock.hwnd(), nullptr, nullptr, L"−1 min")), "Timer went below a minute");
    press(L"Start");
    press(L"Pause");
    press(L"Reset");
    press(L"Stopwatch");
    press(L"Start");
    press(L"Lap");
    press(L"Lap");
    press(L"Previous");
    press(L"Next");
    press(L"Float");
    require(clock.client_bounds().height < 140 && (GetWindowLongPtrW(clock.hwnd(), GWL_EXSTYLE) & WS_EX_TOPMOST),
        "The compact clock did not float");
    app.graphics().recreate();
    press(L"Expand");
    press(L"Pause");
    press(L"Reset");
    press(L"Clock");
    press(L"12-hour");
    press(L"24-hour");
    THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(clock.hwnd()));
    clock.rethrow_callback_error();
}

int timing(const testing::Options& options) {
    clockwork::Watch watch;
    const auto now = clockwork::Watch::Time{};
    watch.toggle(now);
    watch.toggle(now + 850ms);
    require(watch.elapsed(now + 10s) == 850ms, "Pause kept counting");
    watch.toggle(now + 10s);
    require(watch.elapsed(now + 12s) == 2850ms, "Resume lost a fraction of a second");

    Application app{options.warp};
    buttons(app);
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"timing", timing}});
}
