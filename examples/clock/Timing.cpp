#include "Timing.hpp"
#include <algorithm>
#include <format>
#include <fstream>
#include <sstream>

using namespace std::chrono;

namespace clockwork {
void Countdown::toggle(Steady now) {
    if (!watch.running && finished(now)) { watch = {}; }
    watch.toggle(now);
    watch.held = std::min(watch.held, Duration{duration});
}

void Countdown::adjust(int by) {
    if (watch.running) { return; }
    duration = std::clamp(duration + minutes{by}, shortest, longest);
    watch = {};
}

std::optional<std::pair<std::size_t, std::size_t>> Stopwatch::extremes() const {
    if (splits.size() < 3) { return {}; }
    std::size_t best{}, worst{};
    for (std::size_t i = 1; i < splits.size(); ++i) {
        if (lap_time(i) < lap_time(best)) { best = i; }
        if (lap_time(i) > lap_time(worst)) { worst = i; }
    }
    if (lap_time(best) == lap_time(worst)) { return {}; }
    return std::pair{best, worst};
}

milliseconds Alarm::until(milliseconds sinceMidnight) const {
    const auto wait = duration_cast<milliseconds>(minutes{minute}) - sinceMidnight;
    return wait > 0ms ? wait : wait + 24h;
}

namespace {
// One "name value" a line. Unknown names are left for a newer version.
constexpr std::size_t lapLimit = 1000;

void put(std::ostream& out, const char* name, const Watch& watch, Steady now, system_clock::time_point wall) {
    out << name << ' ' << duration_cast<milliseconds>(watch.elapsed(now)).count() << ' ' << watch.running << ' '
        << duration_cast<milliseconds>(wall.time_since_epoch()).count() << '\n';
}

Watch take(std::istream& in, Steady now, system_clock::time_point wall) {
    long long elapsed{}, saved{};
    bool running{};
    if (!(in >> elapsed >> running >> saved) || elapsed < 0) { return {}; }
    // The clock may have been set back since.
    const auto away = running ? std::max(0ms, duration_cast<milliseconds>(wall.time_since_epoch()) - milliseconds{saved}) : 0ms;
    return {milliseconds{elapsed} + away, now, running};
}
}

State load(const std::filesystem::path& path, Steady now, system_clock::time_point wall) {
    State state;
    std::ifstream file{path};
    for (std::string line; std::getline(file, line);) {
        std::istringstream in{line};
        std::string name;
        int value{};
        in >> name;
        if (name == "mode" && in >> value) { state.mode = std::clamp(value, 0, 3); }
        else if (name == "twelve-hour") { in >> state.twelveHour; }
        else if (name == "compact") { in >> state.compact; }
        else if (name == "position") { if (int x{}, y{}; in >> x >> y) { state.position = {x, y}; } }
        else if (name == "duration" && in >> value) { state.countdown.duration = std::clamp(minutes{value}, Countdown::shortest, Countdown::longest); }
        else if (name == "timer") { state.countdown.watch = take(in, now, wall); }
        else if (name == "stopwatch") { state.stopwatch.watch = take(in, now, wall); }
        else if (name == "lap") {
            long long split{};
            const auto last = state.stopwatch.splits.empty() ? Duration::zero() : state.stopwatch.splits.back();
            if (in >> split && milliseconds{split} >= last && state.stopwatch.splits.size() < lapLimit) { state.stopwatch.splits.push_back(milliseconds{split}); }
        }
        else if (name == "alarm" && in >> value) { state.alarm.minute = std::clamp(value, 0, 1439); in >> state.alarm.on; }
    }
    return state;
}

void save(const std::filesystem::path& path, const State& state, Steady now, system_clock::time_point wall) {
    std::ostringstream out;
    out << "mode " << state.mode << "\ntwelve-hour " << state.twelveHour << "\ncompact " << state.compact << '\n';
    if (state.position) { out << "position " << state.position->first << ' ' << state.position->second << '\n'; }
    out << "duration " << state.countdown.duration.count() << '\n';
    put(out, "timer", state.countdown.watch, now, wall);
    put(out, "stopwatch", state.stopwatch.watch, now, wall);
    const auto& splits = state.stopwatch.splits;
    for (std::size_t i = 0; i < std::min(lapLimit, splits.size()); ++i) { out << "lap " << duration_cast<milliseconds>(splits[i]).count() << '\n'; }
    out << "alarm " << state.alarm.minute << ' ' << state.alarm.on << '\n';
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    // Replace the file in one step, so an interrupted write leaves the last one readable.
    auto next = path;
    next += L".new";
    { std::ofstream file{next, std::ios::trunc}; file << out.str(); if (!file.flush()) { return; } }
    std::filesystem::rename(next, path, error);
}

std::wstring reading(Duration elapsed) {
    const auto t = duration_cast<seconds>(elapsed).count();
    return t < 3600 ? std::format(L"{:02}:{:02}", t / 60, t % 60) : std::format(L"{}:{:02}:{:02}", t / 3600, t / 60 % 60, t % 60);
}

std::wstring precise(Duration elapsed) {
    return std::format(L"{}.{:02}", reading(elapsed), duration_cast<milliseconds>(elapsed).count() / 10 % 100);
}
}
