#include "Navigator.hpp"
#include "Files.hpp"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <cmath>
#include <format>

namespace atlas {
namespace {
namespace json = winrt::Windows::Data::Json;
// Valhalla 3.9.3 for Windows as its makers publish it, under the MIT license. It is a Python package,
// which is a ZIP file, and only two of its folders matter here.
constexpr auto engineAddress = L"https://files.pythonhosted.org/packages/a6/cb/7d0e2cceabbe81b4f5184a773e922205b84006ca3727952646610dfc4702/pyvalhalla-3.9.3-cp312-abi3-win_amd64.whl";
constexpr auto engineHash = "2cf0d92f878783add8d2354e5e525d80dbb85052203f6a8752951ac19c8382c7";
constexpr std::uint64_t largest = 1'500'000'000;   // Regions grow, but not beyond this.

// What the preparation says on its way, and how much of the time has passed by then.
constexpr std::pair<std::string_view, int> steps[]{{"Parsing ways", 2}, {"Parsing relations", 41}, {"Parsing nodes", 44}, {"Creating graph edges", 51},
    {"Enhancing local graph", 58}, {"Creating shortcuts on level 1", 74}, {"Creating shortcuts on level 0", 82}, {"Validating", 93}};

std::string hash_file(const std::filesystem::path& path) {
    const auto bytes = read_file(path, 100 << 20);
    return hash({reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()});
}
std::filesystem::path system_program(const wchar_t* name) {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, ARRAYSIZE(folder));
    return std::filesystem::path{folder} / name;
}
std::uint64_t size_of(const std::filesystem::path& folder) {
    std::uint64_t size{};
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator at{folder, error}, end; !error && at != end; at.increment(error)) {
        if (const auto bytes = at->file_size(error); !error) { size += bytes; }
        error.clear();
    }
    return size;
}
}

Navigator::Tools Navigator::usual() {
    return {read_regions(resource(4)), {engineAddress, 22'320'250, engineHash},
        [](const std::wstring& url, const std::filesystem::path& to, std::uint64_t limit, const Http::Progress& progress) { return Http{}.save(url, to, limit, progress); },
        [](const Program& program, const std::stop_token& stop, const std::function<void(std::string_view)>& piece) { return program.run(stop, piece); }};
}

Navigator::Navigator(std::filesystem::path folder, Tools tools) : folder_(std::move(folder)), tools_(std::move(tools)) {}

Navigator::~Navigator() {
    stop();
    forget();
}

const Region* Navigator::region(std::span<const Stop> stops) const {
    if (folder_.empty() || stops.empty()) { return nullptr; }
    std::vector<Point> points;
    for (const auto& stop : stops) { points.push_back(stop.at); }
    const Region* best{};
    for (const auto& region : tools_.regions) {
        if ((!best || region.megabytes < best->megabytes) && ready(region) && std::ranges::all_of(points, [&](Point p) { return region.holds(p); })) { best = &region; }
    }
    return best ? best : smallest_region(tools_.regions, points);
}

bool Navigator::ready(const Region& r) const {
    std::error_code error;
    return !folder_.empty() && std::filesystem::exists(place(r) / L"tiles", error) && std::filesystem::exists(programs() / L"valhalla_service.exe", error);
}

std::vector<Navigator::Here> Navigator::here() const {
    std::vector<Here> result;
    if (folder_.empty()) { return result; }
    for (const auto& region : tools_.regions) { if (ready(region)) { result.push_back({&region, size_of(place(region))}); } }
    return result;
}

bool Navigator::has_engine() const {
    std::error_code error;
    return std::filesystem::exists(programs(), error);
}

std::uint32_t Navigator::megabytes(const Region& r) const { return r.megabytes + (has_engine() ? 0 : tools_.engine.bytes / 1'000'000); }

void Navigator::prepare(const Region& region, std::function<void(Progress)> report) {
    maker_ = std::jthread{[this, &region, report = std::move(report)](const std::stop_token& stop) {
        auto end = State::broken;
        try { end = make(region, stop, report); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        std::error_code error;
        std::filesystem::remove_all(folder_ / L"new", error);
        report({stop.stop_requested() && end != State::done ? State::stopped : end});
    }};
}

Navigator::State Navigator::make(const Region& region, const std::stop_token& stop, const std::function<void(Progress)>& report) {
    const auto fresh = folder_ / L"new";
    std::error_code error;
    std::filesystem::remove_all(fresh, error);
    std::filesystem::create_directories(fresh / L"tiles", error);
    const auto disk = std::filesystem::space(folder_, error);
    if (error || disk.available < std::uint64_t{region.megabytes} * 4'000'000 + 200'000'000) { return State::unsaved; }

    const bool bring = !has_engine();
    const std::uint64_t total = std::uint64_t{region.megabytes} * 1'000'000 + (bring ? tools_.engine.bytes : 0);
    std::uint64_t before{}, told{};
    const Http::Progress progress = [&](std::size_t bytes) {
        const auto now = before + bytes;
        if (now >= told + 300'000) { report({State::downloading, told = now, std::max(total, now)}); }
        return !stop.stop_requested();
    };
    if (bring) {
        const auto package = fresh / L"engine.zip", unpacked = fresh / L"engine";
        if (!tools_.save(tools_.engine.address, package, tools_.engine.bytes, progress) || hash_file(package) != tools_.engine.hash) { return State::missing; }
        std::filesystem::create_directories(unpacked, error);
        // Windows brings a tar that reads ZIP files. Short names spare it letters it may not know.
        for (const auto& wanted : {std::vector<std::wstring>{L"1", L"pyvalhalla.libs/*"}, {L"2", L"valhalla/bin/valhalla_build_admins.exe", L"valhalla/bin/valhalla_build_tiles.exe", L"valhalla/bin/valhalla_service.exe"}}) {
            Program tar{system_program(L"tar.exe"), {L"-xf", L"engine.zip", L"-C", L"engine", L"--strip-components"}, fresh};
            tar.arguments.insert(tar.arguments.end(), wanted.begin(), wanted.end());
            if (const auto result = tools_.run(tar, stop, {}); !result.started || result.code) { return State::broken; }
        }
        std::filesystem::remove(package, error);
        std::filesystem::rename(unpacked, programs(), error);
        if (error) { return State::unsaved; }
        before = tools_.engine.bytes;
    }

    const auto address = widen("https://download.geofabrik.de/" + region.path + "/" + region.id() + "-latest.osm.pbf");
    if (!tools_.save(address, fresh / L"roads.osm.pbf", largest, progress)) { return State::missing; }
    const auto settings = resource(5);
    std::string text{reinterpret_cast<const char*>(settings.data()), settings.size()};
    // One processor stays free for the user.
    if (const auto at = text.find("\"concurrency\" : 1"); at != text.npos) { text.replace(at + 16, 1, std::to_string(std::max(1u, std::thread::hardware_concurrency() - 1))); }
    if (!write_file(fresh / L"valhalla.json", text) || !write_file(fresh / L"country.osm.pbf", country_file(region))) { return State::unsaved; }

    report({State::preparing, 0, 100});
    const auto work = [&](const wchar_t* program, const wchar_t* map, const std::function<void(std::string_view)>& piece) {
        const auto result = tools_.run({programs() / program, {L"-c", L"valhalla.json", map}, fresh, true}, stop, piece);
        return result.started && !result.code;
    };
    std::string tail;
    std::size_t step{};
    if (!work(L"valhalla_build_admins.exe", L"country.osm.pbf", {}) || !work(L"valhalla_build_tiles.exe", L"roads.osm.pbf", [&](std::string_view piece) {
            tail += piece;
            for (auto next = step; next < std::size(steps); ++next) {
                if (!tail.contains(steps[next].first)) { continue; }
                report({State::preparing, static_cast<std::uint64_t>(steps[next].second), 100});
                step = next + 1;
            }
            if (tail.size() > 100) { tail.erase(0, tail.size() - 100); }
        })) { return State::broken; }
    for (const auto* used : {L"roads.osm.pbf", L"country.osm.pbf"}) { std::filesystem::remove(fresh / used, error); }
    if (std::filesystem::is_empty(fresh / L"tiles", error)) { return State::broken; }
    std::filesystem::remove_all(place(region), error);
    std::filesystem::rename(fresh, place(region), error);
    return error ? State::unsaved : State::done;
}

void Navigator::remove(const Region& region) {
    forget();
    std::error_code error;
    // The program that was just told to stop may hold a file for another moment.
    for (int i = 0; i < 25; ++i) {
        std::filesystem::remove_all(place(region), error);
        if (!error) { break; }
        Sleep(20);
    }
    if (here().empty()) { std::filesystem::remove_all(programs(), error); }
}

// ---- Questions

void Navigator::find(const Region& region, std::vector<Stop> stops, Travel travel, std::function<void(Answer)> done) {
    wchar_t language[LOCALE_NAME_MAX_LENGTH]{};
    GetUserDefaultLocaleName(language, ARRAYSIZE(language));
    {
        const std::scoped_lock lock{mutex_};
        current_.request_stop();
        question_ = {place(region), route_question(stops, travel, narrow(language)), std::move(stops), std::move(done)};
    }
    asked_.notify_one();
    if (!finder_.joinable()) { finder_ = std::jthread{[this](const std::stop_token& stop) { answer(stop); }}; }
}

void Navigator::forget() {
    const std::scoped_lock lock{mutex_};
    question_.reset();
    current_.request_stop();
}

void Navigator::answer(const std::stop_token& stop) {
    for (;;) {
        Question question;
        std::stop_token token;
        {
            std::unique_lock lock{mutex_};
            if (!asked_.wait(lock, stop, [&] { return question_.has_value(); })) { return; }
            question = std::move(*question_);
            question_.reset();
            current_ = {};
            token = current_.get_token();
        }
        const std::stop_callback end{stop, [&] { const std::scoped_lock lock{mutex_}; current_.request_stop(); }};
        Answer result{Outcome::failed, {}};
        try {
            std::error_code error;
            if (std::filesystem::exists(question.folder, error) && write_file(question.folder / L"question.json", question.text)) {
                const auto output = tools_.run({programs() / L"valhalla_service.exe", {L"valhalla.json", L"route", L"question.json"}, question.folder}, token, {});
                if (output.started) { result = read_route(output.output, question.stops); }
            }
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        if (!token.stop_requested()) { question.done(std::move(result)); }
    }
}

std::string route_question(std::span<const Stop> stops, Travel travel, std::string_view language) {
    std::string text = "{\"locations\":[";
    for (const auto& stop : stops) { text += std::format("{}{{\"lat\":{:.6f},\"lon\":{:.6f}}}", text.back() == '[' ? "" : ",", latitude(stop.at.y), stop.at.x - 180); }
    return text + std::format("],\"costing\":\"{}\",\"directions_options\":{{\"units\":\"kilometers\",\"language\":\"{}\"}}}}", travel == Travel::cycle ? "bicycle" : "pedestrian", language);
}

namespace {
// Google's encoding with six digits: each number is the step from the one before, five bits to a letter.
std::vector<Point> read_line(std::string_view shape) {
    std::vector<Point> line;
    std::int64_t place[2]{};
    for (std::size_t at = 0; at < shape.size();) {
        for (auto& number : place) {
            std::uint64_t value{};
            for (int shift = 0;; shift += 5) {
                if (at == shape.size() || shift > 40) { return line; }
                const auto part = static_cast<unsigned char>(shape[at++]) - 63u;
                value |= static_cast<std::uint64_t>(part & 31) << shift;
                if (part < 32) { break; }
            }
            number += static_cast<std::int64_t>(value >> 1) ^ -static_cast<std::int64_t>(value & 1);
        }
        line.push_back({static_cast<double>(place[1]) / 1e6 + 180, northing(static_cast<double>(place[0]) / 1e6)});
    }
    return line;
}

// Valhalla's kinds of turns, as far as an arrow can tell them apart.
Side side(int kind) {
    switch (kind) {
    case 2: case 9: case 10: case 11: case 18: case 20: case 23: case 37: return Side::right;
    case 3: case 14: case 15: case 16: case 19: case 21: case 24: case 38: return Side::left;
    case 12: case 13: return Side::back;
    default: return Side::ahead;
    }
}
}

Navigator::Answer read_route(std::string_view output, std::span<const Stop> stops) {
    // The answer is one line. Others tell what the program did.
    auto at = output.find("{\"");
    while (at != output.npos && at && output[at - 1] != '\n') { at = output.find("{\"", at + 1); }
    json::JsonObject all{nullptr};
    if (at == output.npos || !json::JsonObject::TryParse(winrt::to_hstring(output.substr(at, output.find('\n', at) - at)), all)) { return {Navigator::Outcome::failed, {}}; }
    // 171 is a stop without a road near it. 442 is two stops without a way between them.
    if (all.HasKey(L"error_code")) {
        const auto code = static_cast<int>(all.GetNamedNumber(L"error_code"));
        return {code == 171 ? Navigator::Outcome::no_road : code == 442 ? Navigator::Outcome::no_way : Navigator::Outcome::failed, {}};
    }
    Navigator::Answer answer{Navigator::Outcome::found, {}};
    try {
        for (const auto& part : all.GetNamedObject(L"trip").GetNamedArray(L"legs")) {
            const auto from = part.GetObject(), summary = from.GetNamedObject(L"summary");
            Leg leg{read_line(winrt::to_string(from.GetNamedString(L"shape"))), summary.GetNamedNumber(L"length"), summary.GetNamedNumber(L"time"), {}};
            for (const auto& step : from.GetNamedArray(L"maneuvers")) {
                const auto turn = step.GetObject();
                const auto kind = static_cast<int>(turn.GetNamedNumber(L"type"));
                if (kind >= 4 && kind <= 6) { continue; }   // The stop itself.
                const auto point = static_cast<std::uint32_t>(std::max(0., turn.GetNamedNumber(L"begin_shape_index")));
                if (point < leg.line.size()) { leg.turns.push_back({turn.GetNamedString(L"instruction").c_str(), side(kind), point, turn.GetNamedNumber(L"length")}); }
            }
            if (leg.line.empty()) { return {Navigator::Outcome::failed, {}}; }
            answer.route.legs.push_back(std::move(leg));
        }
    } catch (const winrt::hresult_error&) { return {Navigator::Outcome::failed, {}}; }
    if (!answer.route.whole(stops.size())) { return {Navigator::Outcome::failed, {}}; }
    // Valhalla takes the nearest road, even one on the other side of a bay.
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const auto& road = i ? answer.route.legs[i - 1].line.back() : answer.route.legs[0].line.front();
        if (distance(road, stops[i].at) > 2) { return {Navigator::Outcome::no_road, {}}; }
    }
    return answer;
}
}
