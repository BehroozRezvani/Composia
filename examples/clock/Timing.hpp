#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The clock's timekeeping, free of windows and timers. Every function takes the time it should
// use, so notifications only refresh the display and the results never depend on how many ran.
namespace clockwork {
using namespace std::chrono_literals;
using Steady = std::chrono::steady_clock::time_point;
using Duration = std::chrono::steady_clock::duration;

// Elapsed time that can pause.
struct Watch {
    Duration held{};
    Steady start{};
    bool running{};

    [[nodiscard]] Duration elapsed(Steady now) const { return running ? held + (now - start) : held; }
    void toggle(Steady now) {
        held = elapsed(now);
        start = now;
        running = !running;
    }
};

struct Countdown {
    static constexpr std::chrono::minutes shortest{1}, longest{24 * 60};
    std::chrono::minutes duration{5};
    Watch watch;

    [[nodiscard]] Duration left(Steady now) const { return std::max(Duration::zero(), Duration{duration} - watch.elapsed(now)); }
    [[nodiscard]] bool finished(Steady now) const { return left(now) == Duration::zero(); }
    // Starts, pauses or, once finished, runs the same time again.
    void toggle(Steady now);
    void reset() { watch = {}; }
    // Only while it is not running. The time starts over.
    void adjust(int minutes);
};

struct Stopwatch {
    Watch watch;
    std::vector<Duration> splits;   // Elapsed time at each lap, oldest first.

    void lap(Steady now) { if (watch.running) { splits.push_back(watch.elapsed(now)); } }
    void reset() { watch = {}; splits.clear(); }
    [[nodiscard]] Duration lap_time(std::size_t index) const { return splits[index] - (index ? splits[index - 1] : Duration::zero()); }
    // The shortest and longest laps, once there are enough to compare.
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> extremes() const;
};

// A daily alarm in minutes after local midnight.
struct Alarm {
    int minute{7 * 60};
    bool on{};
    void adjust(int minutes) { minute = ((minute + minutes) % 1440 + 1440) % 1440; }
    // Milliseconds until it rings next, for a local time of day.
    [[nodiscard]] std::chrono::milliseconds until(std::chrono::milliseconds sinceMidnight) const;
};

// What the clock keeps between runs. Running times are stored as wall-clock moments, so they
// carry on while the program is closed.
struct State {
    int mode{};
    bool twelveHour{};
    bool compact{};
    std::optional<std::pair<int, int>> position;   // The window's corner, in screen pixels.
    Countdown countdown;
    Stopwatch stopwatch;
    Alarm alarm;
};
[[nodiscard]] State load(const std::filesystem::path&, Steady now, std::chrono::system_clock::time_point wall);
void save(const std::filesystem::path&, const State&, Steady now, std::chrono::system_clock::time_point wall);

// 05:09, or 1:05:09 from an hour up.
[[nodiscard]] std::wstring reading(Duration);
// 05:09.42 for laps.
[[nodiscard]] std::wstring precise(Duration);
}
