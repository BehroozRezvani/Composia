#include "support/TestSupport.hpp"
#include "../examples/clock/Clock.hpp"
#include <fstream>

using namespace composia;
using namespace clockwork;
using namespace std::chrono;
using testing::require;

namespace {
// Every rule about time, with the time handed in. No window, no waiting.
int timing(const testing::Options&) {
    const Steady start{};
    Watch watch;
    watch.toggle(start);
    watch.toggle(start + 850ms);
    require(watch.elapsed(start + 10s) == 850ms, "Pause kept counting");
    watch.toggle(start + 10s);
    require(watch.elapsed(start + 12s) == 2850ms, "Resume lost a fraction of a second");

    Countdown timer;
    timer.adjust(-10);
    require(timer.duration == 1min, "The timer went below a minute");
    timer.adjust(1);
    timer.toggle(start);
    timer.adjust(5);
    require(timer.duration == 2min && timer.left(start + 30s) == 90s, "A running timer changed its duration");
    require(!timer.finished(start + 119s) && timer.finished(start + 120s) && timer.left(start + 1h) == 0s, "The timer did not finish on time");
    timer.toggle(start + 60s);
    require(timer.left(start + 1h) == 60s, "A paused timer kept running");
    timer.toggle(start + 1h);
    timer.toggle(start + 2h);
    require(timer.watch.held == 2min, "A late pause ran past the end");
    timer.toggle(start + 2h);
    require(timer.watch.running && timer.left(start + 2h) == 2min, "A finished timer did not start over");

    Stopwatch laps;
    laps.lap(start);
    require(laps.splits.empty(), "A stopped watch recorded a lap");
    laps.watch.toggle(start);
    for (const auto at : {10s, 18s, 30s}) { laps.lap(start + at); }
    require(laps.lap_time(1) == 8s && laps.extremes() == std::pair<std::size_t, std::size_t>{1, 2}, "The quickest or slowest lap is wrong");
    laps.splits = {10s, 20s, 30s};
    require(!laps.extremes(), "Equal laps have no quickest");

    Alarm alarm{.minute = 10};
    require(alarm.until(9min) == 1min && alarm.until(10min) == 24h && alarm.until(23h) == 70min, "The alarm did not wrap at midnight");
    alarm.adjust(-30);
    require(alarm.minute == 1420, "The alarm did not step back over midnight");

    require(reading(59s) == L"00:59" && reading(3661s) == L"1:01:01" && precise(61'230ms) == L"01:01.23", "A reading is formatted wrongly");

    // A timer that ran while the program was closed has moved on.
    const auto file = std::filesystem::temp_directory_path() / (L"composia-clock-" + std::to_wstring(GetCurrentProcessId())) / L"state.txt";
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(file.parent_path(), error); });
    const system_clock::time_point wall{1000h};
    State state;
    state.mode = 2;
    state.twelveHour = true;
    state.position = {-1200, 40};
    state.countdown.duration = 10min;
    state.countdown.watch.toggle(start);
    state.stopwatch.watch = {5s};
    state.stopwatch.splits = {2s, 5s};
    state.alarm = {.minute = 450, .on = true};
    save(file, state, start + 60s, wall);
    auto back = load(file, start + 500h, wall + 3min);
    require(back.mode == 2 && back.twelveHour && back.position == state.position && back.alarm.minute == 450 && back.alarm.on, "Settings were lost");
    require(back.countdown.watch.running && back.countdown.left(start + 500h) == 6min, "A running timer stopped with the program");
    require(!back.stopwatch.watch.running && back.stopwatch.watch.held == 5s && back.stopwatch.splits.size() == 2, "A paused stopwatch changed");
    back = load(file, start, wall - 1h);
    require(back.countdown.left(start) == 9min, "A clock set back gave the timer time");
    std::ofstream(file) << "mode 77\nduration x\ntimer -5 1 0\nlap 9\nlap 3\nalarm 9999 1\nposition 1\nunknown";
    back = load(file, start, wall);
    require(back.mode == 3 && back.countdown.duration == 5min && !back.countdown.watch.running && back.stopwatch.splits.size() == 1 &&
        back.alarm.minute == 1439 && !back.position, "A damaged file was not read as far as it goes");
    require(load(file.parent_path() / L"none.txt", start, wall).countdown.duration == 5min, "A missing file did not give the defaults");
    return 0;
}

int window(const testing::Options& options) {
    testing::reset_keyboard();
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-clock-window-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    Application app{options.warp};
    {
        Clock clock{app, folder / L"state.txt"};
        clock.show(SW_SHOWNOACTIVATE);
        const auto child = [&](const wchar_t* name) {
            const auto found = FindWindowExW(clock.hwnd(), nullptr, nullptr, name);
            require(found && IsWindowVisible(found), "A clock button is missing");
            return found;
        };
        const auto press = [&](const wchar_t* name) {
            const auto button = child(name);
            require(IsWindowEnabled(button), "A clock button is unavailable");
            SendMessageW(button, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 10));
            SendMessageW(button, WM_LBUTTONUP, 0, MAKELPARAM(10, 10));
            UpdateWindow(clock.hwnd());
            clock.rethrow_callback_error();
        };
        const auto hidden = [&](const wchar_t* name) { const auto w = FindWindowExW(clock.hwnd(), nullptr, nullptr, name); return !w || !IsWindowVisible(w); };
        RECT bounds{}, before{}, after{};
        GetWindowRect(clock.hwnd(), &bounds);
        require(SendMessageW(clock.hwnd(), WM_NCHITTEST, 0, MAKELPARAM(bounds.left + 10, bounds.top + 10)) == HTCAPTION, "The face is not draggable");
        GetWindowRect(child(L"Timer"), &before);
        MoveWindow(child(L"Timer"), 1, 1, 10, 10, FALSE);
        SendMessageW(clock.hwnd(), WM_DPICHANGED, MAKEWPARAM(clock.dpi(), clock.dpi()), reinterpret_cast<LPARAM>(&bounds));
        GetWindowRect(child(L"Timer"), &after);
        require(EqualRect(&before, &after), "A DPI change did not lay out the buttons");

        press(L"12-hour");
        require(clock.state().twelveHour && (clock.text().starts_with(L"AM") || clock.text().starts_with(L"PM")), "The clock did not change to 12 hours");
        press(L"Timer");
        require(clock.mode() == Clock::Mode::timer && clock.text() == L"TIMER 05:00 5 minutes", "The timer does not show its duration");
        press(L"+10 min");
        press(L"−1 min");
        require(clock.text() == L"TIMER 14:00 14 minutes", "The duration buttons are wrong");
        for (int i = 0; i < 2; ++i) { press(L"−10 min"); }
        require(!IsWindowEnabled(child(L"−1 min")) && clock.state().countdown.duration == 1min, "The timer went below a minute");
        press(L"Start");
        require(hidden(L"+1 min") && clock.text().starts_with(L"REMAINING"), "A running timer can still be adjusted");
        press(L"Pause");
        press(L"Resume");
        press(L"Stopwatch");
        press(L"Start");
        for (int i = 0; i < 5; ++i) { press(L"Lap"); }
        require(clock.state().stopwatch.splits.size() == 5, "Laps were lost");
        SendMessageW(clock.hwnd(), WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
        press(L"Pause");
        press(L"Mini view");
        require(clock.client_bounds().height < 140 && (GetWindowLongPtrW(clock.hwnd(), GWL_EXSTYLE) & WS_EX_TOPMOST), "The mini view does not stay above other windows");
        app.graphics().recreate();
        press(L"Full view");
        press(L"Reset");
        require(clock.state().stopwatch.splits.empty() && clock.text().starts_with(L"STOPWATCH"), "Reset kept the laps");
        press(L"Alarm");
        press(L"+1 h");
        press(L"−5 min");
        require(clock.state().alarm.minute == 475 && clock.text().starts_with(L"ALARM OFF 07:55 AM"), "The alarm buttons are wrong");
        press(L"Turn on");
        require(clock.text().starts_with(L"ALARM ON 07:55 AM   in "), "The alarm does not say when it rings");
        clock.ring(L"Alarm");
        clock.show_mode(Clock::Mode::alarm);
        require(clock.ringing() && clock.text().starts_with(L"RINGING"), "The alarm is silent");
        press(L"Dismiss");
        require(!clock.ringing(), "Dismiss did not silence the alarm");

        // The keyboard, as Application::run routes it.
        for (const WPARAM key : {'3', 'S', 'L', '1'}) { PostMessageW(child(L"Clock"), WM_KEYDOWN, key, 1); }
        app.post([] { PostQuitMessage(0); });
        app.run();
        require(clock.mode() == Clock::Mode::clock && clock.state().stopwatch.watch.running && clock.state().stopwatch.splits.size() == 1,
            "The shortcuts did not run the stopwatch");
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(clock.hwnd()));
        clock.rethrow_callback_error();
    }
    {
        Clock clock{app, folder / L"state.txt"};
        require(clock.state().alarm.on && clock.state().twelveHour && clock.state().countdown.watch.running && clock.state().stopwatch.watch.running,
            "The clock forgot what was running");
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"timing", timing}, {"window", window}});
}
