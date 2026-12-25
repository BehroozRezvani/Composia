#include "support/TestSupport.hpp"
#include "../examples/atlas/Atlas.hpp"
#include "../examples/atlas/Files.hpp"
#include <atomic>
#include <cmath>
#include <future>
#include <mutex>
#include <numbers>
#include <random>
#include <ranges>
#include <set>

using namespace composia;
using testing::require;

namespace {
template<class T>
T* find(Element& parent, std::wstring_view name = {}) {
    if (auto* item = dynamic_cast<T*>(&parent)) {
        if constexpr (std::derived_from<T, controls::Control>) {
            if (name.empty() || item->name() == name) { return item; }
        } else { return item; }
    }
    for (auto& child : parent.children()) {
        if (child->collapsed()) { continue; }
        if (auto* item = find<T>(*child, name)) { return item; }
    }
    return nullptr;
}

// Whether a label on the screen has these words.
bool says(Element& parent, std::wstring_view words) {
    if (const auto* label = dynamic_cast<Text*>(&parent); label && label->text().contains(words)) { return true; }
    return std::ranges::any_of(parent.children(), [&](const auto& child) { return !child->collapsed() && says(*child, words); });
}

// A solid #2299ff indexed PNG. The tests never contact a tile server.
atlas::Tiles::Bytes blue() {
    return {
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 1, 0,
        0, 0, 1, 0, 1, 3, 0, 0, 0, 102, 188, 58, 37, 0, 0, 0, 3, 80, 76, 84,
        69, 34, 153, 255, 17, 50, 113, 138, 0, 0, 0, 31, 73, 68, 65, 84, 120, 218, 237, 193,
        1, 13, 0, 0, 0, 194, 160, 247, 79, 109, 14, 55, 160, 0, 0, 0, 0, 0, 0, 0,
        0, 190, 13, 33, 0, 0, 1, 96, 228, 157, 151, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130
    };
}

int tiles(const testing::Options& options) {
    Application app{options.warp};
    atlas::Atlas window{app, false};
    auto& map = dynamic_cast<atlas::Map&>(*window.elements().root().children().front());
    struct Gate {
        wil::unique_event start, release;
        std::atomic<unsigned> calls{};
        Gate() { start.create(); release.create(wil::EventOptions::ManualReset); }
    };
    auto gate = std::make_shared<Gate>();
    const auto release = wil::scope_exit([&] { gate->release.SetEvent(); });
    map.source = std::make_unique<atlas::Tiles>(window.hwnd(), [gate](atlas::Tile key) {
        if (++gate->calls == 2) { gate->start.SetEvent(); }
        if (key.z == 2) { gate->release.wait(5000); }
        return blue();
    });
    map.source->request({{2, 0, 0}, {2, 1, 0}, {2, 2, 0}});
    require(gate->start.wait(5000), "Tile workers did not start");
    const atlas::Tile next{1, 0, 0};
    map.source->request({next, next});
    gate->release.SetEvent();
    const auto until = GetTickCount64() + 5000;
    MSG message{};
    while (!PeekMessageW(&message, window.hwnd(), atlas::Tiles::ready, atlas::Tiles::ready, PM_REMOVE)) {
        require(GetTickCount64() < until, "Tile notification timed out");
        Sleep(1);
    }
    const auto data = map.source->pixels(next);
    require(data && data->size() == 256 * 256 * 4 && (*data)[0] == 255 && (*data)[1] == 153 &&
            (*data)[2] == 34 && (*data)[3] == 255, "Expected a decoded BGRA tile");
    map.source->request({next});
    require(gate->calls == 3 && map.source->pixels(next) == data && !map.source->pixels({2, 0, 0}),
            "A request was repeated, stale or lost");
    DispatchMessageW(&message);
    map.streets = true;
    window.show(SW_SHOWNOACTIVATE);
    map.refresh();
    window.invalidate();
    UpdateWindow(window.hwnd());
    app.commit();
    // Exercise the actual notification and repaint at the zoom chosen by layout.
    const auto deadline = GetTickCount64() + 5000;
    while (!PeekMessageW(&message, window.hwnd(), atlas::Tiles::ready, atlas::Tiles::ready, PM_REMOVE)) {
        require(GetTickCount64() < deadline, "Map never received its tile notification");
        Sleep(1);
    }
    DispatchMessageW(&message);
    window.rethrow_callback_error();
    require(app.graphics().virtual_update_pending(), "Decoded tiles did not repaint the virtual surface");
    app.commit();

    // Down to the houses, at both ends of the world. The surface is a window on it there.
    const auto paint = [&] { window.invalidate(); UpdateWindow(window.hwnd()); window.rethrow_callback_error(); app.commit(); };
    const auto wanted = std::make_shared<std::mutex>();
    const auto asked = std::make_shared<std::vector<atlas::Tile>>();
    map.source = std::make_unique<atlas::Tiles>(window.hwnd(), [wanted, asked](atlas::Tile key) {
        const std::scoped_lock lock{*wanted};
        asked->push_back(key);
        return blue();
    });
    for (const atlas::Point place : {atlas::Point{179.8722, 122.5}, {359.99, 1}, {0.01, 359}, {179.8722, 122.5}, {179.9, 122.55}}) {
        map.center(place);
        map.zoom(40);
        map.center(place);
        map.add_stop({180, 180});   // Far away, so its line crosses here.
        paint();
        require(std::abs(map.view.level() - 19) < 1e-6, "The map did not reach the deepest level");
        const double count = 1 << 19;
        const atlas::Tile middle{19, static_cast<int>(map.view.center.x / 360 * count), static_cast<int>(map.view.center.y / 360 * count)};
        const auto due = GetTickCount64() + 5000;
        while (!map.source->pixels(middle)) { require(GetTickCount64() < due, "The street under the center was never loaded"); Sleep(1); }
        while (PeekMessageW(&message, window.hwnd(), atlas::Tiles::ready, atlas::Tiles::ready, PM_REMOVE)) { DispatchMessageW(&message); }
        window.rethrow_callback_error();
    }
    {
        const std::scoped_lock lock{*wanted};
        require(std::ranges::all_of(*asked, [](atlas::Tile key) { return key.x >= 0 && key.y >= 0 && key.x < 1 << key.z && key.y < 1 << key.z; }),
            "A tile outside the world was requested");
    }
    map.clear();

    // Every step is a whole level, whatever the size of the window, so names are never resampled.
    for (const int width : {900, 1117, 1300}) {
        SetWindowPos(window.hwnd(), nullptr, 0, 0, width, 700, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        paint();
        map.zoom(-3);
        require(std::abs(map.view.level() - std::round(map.view.level())) < 1e-6, "The map stopped between two levels");
    }
    // Going back to a view asks the server for nothing, and the tiles kept for that are bounded.
    map.source.reset();
    gate->calls = 0;
    map.source = std::make_unique<atlas::Tiles>(window.hwnd(), [gate](atlas::Tile) { ++gate->calls; return blue(); });
    const auto load = [&](int row) {
        std::vector<atlas::Tile> view;
        for (int x = 0; x < 50; ++x) { view.push_back({10, x, row}); }
        map.source->request(view);
        const auto due = GetTickCount64() + 10000;
        while (!std::ranges::all_of(view, [&](atlas::Tile key) { return map.source->pixels(key) != nullptr; })) {
            require(GetTickCount64() < due, "Tiles never loaded");
            Sleep(1);
        }
    };
    for (const int row : {0, 1, 0}) { load(row); }
    require(gate->calls == 100, "Going back loaded the same tiles again");
    for (const int row : {2, 3, 4}) { load(row); }
    const auto held = [&](int row) { int n{}; for (int x = 0; x < 50; ++x) { n += map.source->pixels({10, x, row}) != nullptr; } return n; };
    require(held(4) == 50 && held(3) == 50 && held(2) == 50 && held(0) == 28 && held(1) == 0, "The tiles kept out of view are not the last ones, or not bounded");

    // Another map starts over, and a picture of the last one that comes late is dropped.
    gate->calls = 0;
    gate->release.ResetEvent();
    const atlas::Tile same{3, 1, 1};
    map.source->use([gate](atlas::Tile) { gate->start.SetEvent(); gate->release.wait(5000); ++gate->calls; return blue(); });
    map.source->request({same});
    require(gate->start.wait(5000), "The first map did not start");
    map.source->use([](atlas::Tile) { return atlas::Tiles::Bytes(256 * 256 * 4, 7); });
    require(!map.source->pixels({10, 0, 4}), "The last map still shows");
    map.source->request({same});
    const auto soon = GetTickCount64() + 5000;
    while (!map.source->pixels(same)) { require(GetTickCount64() < soon, "The next map never came"); Sleep(1); }
    gate->release.SetEvent();
    while (!gate->calls) { require(GetTickCount64() < soon, "The first map did not end"); Sleep(1); }
    Sleep(20);
    require((*map.source->pixels(same))[0] == 7, "A late picture of the last map took the place of the new one");

    // Close with both workers blocked. The third request must never start.
    map.source.reset();
    gate->calls = 0;
    gate->release.ResetEvent();
    map.source = std::make_unique<atlas::Tiles>(window.hwnd(), [gate](atlas::Tile) {
        if (++gate->calls == 2) { gate->start.SetEvent(); }
        gate->release.wait(5000);
        return atlas::Tiles::Bytes{};
    });
    map.source->request({{2, 0, 0}, {2, 1, 0}, {2, 2, 0}});
    require(gate->start.wait(5000), "Tile workers were unavailable at close");
    THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
    gate->release.SetEvent();
    map.source.reset();
    require(gate->calls == 2, "The closed map kept downloading tiles");
    return 0;
}

// ---- Names

int names(const testing::Options&) {
    using atlas::Names, atlas::Point;
    const auto at = [](double lat, double lon) { return Point{lon + 180, atlas::northing(lat)}; };
    require(atlas::fold(L"Caf\u00E9 Stra\u00DFe\nO'Hare \u0130") == "cafe strasse\nohare i" && atlas::fold(L"Stra\u00DFe") == "strasse" && atlas::fold(L"") == "" && atlas::fold(L"\u6771\u4EAC") == "\xE6\x9D\xB1\xE4\xBA\xAC", "Names are not folded alike");
    require(atlas::match("high street", "high street") == 0 && atlas::match("high street", "hi") == 1 && atlas::match("high street", "str") == 2 && !atlas::match("high street", "igh") &&
        !atlas::match("high street", "") && atlas::match("\xE6\x9D\xB1\xE4\xBA\xAC", "\xE4\xBA\xAC") == 2, "A query matches the wrong part of a name");
    require(atlas::searchable("st") && !atlas::searchable("s") && atlas::searchable("\xE4\xBA\xAC") && !atlas::searchable("\xD0\xB0"), "The shortest query is wrong");

    std::vector<Names::Entry> entries{{L"Cambridge", 52.2, .1167, 145000, "GB England"}, {L"Cambridge", 42.3751, -71.1056, 118000, "US Massachusetts"}, {L"Camden", 51.55, -.1667, 270000, "GB England"},
        {L"Tr\u00E9guier", 48.785, -3.2333, 2500, "FR Bretagne"}, {L"Upper Cam", -40, 179.9, 0, "NZ"}, {L"Wrong\nName", 1, 2, 3, ""}, {L"", 1, 2, 3, ""}};
    for (int i = 0; i < 2000; ++i) { entries.push_back({L"Village " + std::to_wstring(i % 700), -80. + i * .08, i * .17 - 170, i % 50 * 100., "XK"}); }
    const auto bytes = Names::write(entries, 1000);
    const auto read = Names::read(bytes);
    require(read && read->size() == 2005 && bytes.size() < 25000, "The names did not come back, or are not small");
    const auto find = [&](std::wstring_view query, Point from, std::size_t most = 10) {
        std::vector<Names::Entry> found;
        for (const auto& hit : read->search(atlas::fold(query), from, most)) { found.push_back((*read)[hit.entry]); }
        return found;
    };
    const auto near_london = find(L"cam", at(51.5, 0)), near_boston = find(L"cambridge", at(42, -71));
    require(near_london.size() == 4 && near_london[0].region == "GB England" && near_london[3].name == L"Upper Cam" && std::abs(near_london[3].longitude - 179.9) < .001 && std::abs(near_london[3].latitude + 40) < .001 &&
        near_boston.size() == 2 && near_boston[0].region == "US Massachusetts" && std::abs(near_boston[0].people / 118000 - 1) < .1, "The nearest and largest places are not first, or changed");
    require(find(L"treg", at(0, 0)).at(0).name == L"Tr\u00E9guier" && find(L"village 69", at(0, 0), 7).size() == 7 && find(L"zzz", at(0, 0)).empty() && find(L"", at(0, 0)).empty(), "A search found too much or too little");
    require((*read)[*read->around(at(52.21, .12))].name == L"Cambridge" && (*read)[*read->around(at(51.53, -.15))].name == L"Camden" && !read->around(at(20, -30)), "A point belongs to the wrong town");
    require(Names::read(Names::write({}, 1000))->size() == 0 && !Names::read(Names::write({{L"Beak Street", 51.5126, -.1368, 0, {}}}, 5000))->around(at(51.5126, -.1368)), "An empty list, or one without towns, does not work");

    // The index finds what looking at every name finds, for rare and for common words, everywhere.
    std::mt19937 random{7};
    const auto any = [&](double low, double high) { return std::uniform_real_distribution{low, high}(random); };
    for (const bool towns : {false, true}) {
        std::vector<Names::Entry> many;
        for (int i = 0; i < 24000; ++i) {
            const auto number = std::to_wstring(i % 9000);
            const auto name = i % 3 == 0 ? L"Lane " + number : i % 3 == 1 ? L"Old " + number + L" Lane" : i % 7 ? L"Weg " + number : std::wstring{L"Lane"};
            many.push_back({name, any(-50, 70), i % 5 ? any(-10, 10) : any(-180, 180), towns ? any(1, 1e6) : 0, {}});
        }
        const auto index = Names::read(Names::write(many, 5000));
        require(index != nullptr, "A large list did not come back");
        for (const auto* query : {L"lane", L"la", L"lane 12", L"old", L"weg 5", L"4", L"no"}) {
            for (int turn = 0; turn < 6; ++turn) {
                const auto wanted = atlas::fold(query);
                const auto from = turn ? at(any(-50, 70), turn % 2 ? any(-10, 10) : any(-180, 180)) : at(0, 180);
                std::vector<float> expected;
                for (std::uint32_t i = 0; i < index->size(); ++i) {
                    const auto e = (*index)[i];
                    const double lat = atlas::latitude(from.y);
                    double across = std::abs(e.longitude + 180 - from.x);
                    across = std::min(across, 360 - across) * std::cos(lat * std::numbers::pi / 180);
                    if (const auto fits = atlas::match(atlas::fold(e.name), wanted)) { expected.push_back(atlas::rate(*fits, towns ? e.people : atlas::streetPeople, std::hypot(across, e.latitude - lat) * 111.32)); }
                }
                std::ranges::sort(expected, std::ranges::greater{});
                const auto hits = index->search(wanted, from, 40);
                require(hits.size() == std::min<std::size_t>(40, expected.size()), "The index lost or doubled a name");
                for (std::size_t i = 0; i < hits.size(); ++i) { require(std::abs(hits[i].score - expected[i]) < 1e-3f, "The index missed a better name"); }
            }
        }
    }

    // Damage gives nothing, or at least nothing outside the data.
    for (std::size_t size = 0; size < bytes.size(); size += size < 300 ? 1 : 97) { require(!Names::read(std::span{bytes}.first(size)), "Half a file was read"); }
    for (std::size_t i = 0; i < bytes.size(); i += i < 300 ? 1 : 97) {
        for (const unsigned char value : {0, 255}) {
            auto damaged = bytes;
            damaged[i] = value;
            if (const auto kept = Names::read(damaged)) {
                for (const auto& hit : kept->search("village", at(0, 0), 20)) { (void)(*kept)[hit.entry]; }
                (void)kept->around(at(50, 0));
            }
        }
    }

    // The world that Atlas ships.
    atlas::Gazetteer world{{}};
    require(world.search(L"cambridge", at(51.5, 0)).empty(), "A closed gazetteer answered");
    wil::unique_event ready;
    ready.create();
    world.open([&] { ready.SetEvent(); });
    require(ready.wait(20000), "The world's towns never opened");
    const auto cambridge = world.search(L"cambridge", at(51.5, 0)), tiny = world.search(L"llanfairpwll", at(51.5, 0));
    require(cambridge.size() > 5 && cambridge[0].name == L"Cambridge" && cambridge[0].town && cambridge[0].where.starts_with(L"England, ") && atlas::distance(cambridge[0].at, at(52.2, .1167)) < 2 &&
        tiny.size() == 1, "A town of the world is missing");
    require(std::ranges::is_sorted(cambridge, std::ranges::greater{}, &atlas::Found::score), "The best match is not first");
    return 0;
}

// The streets of a country, as they would come from the server.
struct Country {
    atlas::Gazetteer::Pack pack;
    std::vector<unsigned char> bytes;
    explicit Country(std::string code) {
        std::vector<atlas::Names::Entry> streets{{L"Trinity Street", 52.2069, .1180, 0, {}}, {L"Mill Road", 52.2005, .1390, 0, {}}, {L"Mill Road", 51.5, -.12, 0, {}}};
        bytes = atlas::Names::write(streets, 5000);
        pack = {std::move(code), 3, static_cast<std::uint32_t>(bytes.size()), atlas::hash(bytes)};
    }
};

int countries(const testing::Options&) {
    using atlas::Gazetteer;
    using State = Gazetteer::State;
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-countries-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    const atlas::Point cambridge{180.12, atlas::northing(52.205)};
    const Country gb{"GB"}, fr{"FR"};
    std::vector<unsigned char> sent;
    int calls{};
    const Gazetteer::Get server = [&](const std::string&, const atlas::Http::Progress& progress) {
        ++calls;
        for (const std::size_t part : {sent.size() / 2, sent.size()}) { if (!progress(part)) { return atlas::Http::Answer{}; } }
        return atlas::Http::Answer{sent, 200};
    };
    const auto open = [](Gazetteer& names, int parts) {
        auto count = std::make_shared<std::atomic<int>>();
        names.open([count] { ++*count; });
        for (const auto due = GetTickCount64() + 20000; *count < parts;) { require(GetTickCount64() < due, "The gazetteer never opened"); Sleep(2); }
    };
    const auto fetch = [](Gazetteer& names, const Gazetteer::Pack& pack) {
        auto end = std::make_shared<std::promise<State>>();
        auto done = end->get_future();
        names.download(pack, [end](State state, std::size_t) { if (state != State::running) { end->set_value(state); } });
        require(done.wait_for(std::chrono::seconds{20}) == std::future_status::ready, "A download never ended");
        return done.get();
    };
    {
        Gazetteer names{folder, {gb.pack, fr.pack}, server};
        require(names.here().empty() && names.offer("GB") && !names.offer("XX") && names.country(cambridge).empty() && !std::filesystem::exists(folder), "A new gazetteer is not empty");
        open(names, 1);
        require(names.country(cambridge) == "GB" && names.country({180, 330}).empty() && names.search(L"trinity street", cambridge).empty(), "A point is in the wrong country");
        // Only the very file that was promised.
        sent = fr.bytes;
        sent.back() ^= 1;
        require(fetch(names, gb.pack) == State::failed, "A file with another hash was taken");
        sent.pop_back();
        require(fetch(names, gb.pack) == State::failed, "Half a file was taken");
        sent.clear();
        require(fetch(names, gb.pack) == State::failed && names.here().empty() && !std::filesystem::exists(folder / L"GB.names"), "A failed download left something");
        sent = gb.bytes;
        require(fetch(names, gb.pack) == State::done && names.here() == std::vector<std::string>{"GB"}, "The streets of a country did not arrive");
        const auto found = names.search(L"trinity st", cambridge), mill = names.search(L"mill road", cambridge);
        require(found.size() == 1 && found[0].name == L"Trinity Street" && found[0].where == L"Cambridge" && !found[0].town && atlas::distance(found[0].at, cambridge) < 1, "A street was not found, or in the wrong town");
        require(mill.size() == 2 && mill[0].where == L"Cambridge" && mill[1].where == L"London", "The nearest of two streets is not first");
    }
    {
        // The next run, and one that stops in the middle.
        Gazetteer names{folder, {gb.pack, fr.pack}, server};
        open(names, 2);
        require(names.search(L"trinity st", cambridge).size() == 1, "The streets did not outlive the gazetteer");
        calls = 0;
        std::promise<State> end;
        names.download(fr.pack, [&](State state, std::size_t) { if (state == State::running) { names.stop(); } else { end.set_value(state); } });
        require(end.get_future().get() == State::stopped && calls == 1 && names.here().size() == 1, "A stopped download went on");
        names.remove("GB");
        require(names.here().empty() && names.search(L"trinity st", cambridge).empty() && !std::filesystem::exists(folder / L"GB.names"), "The streets of a country could not be removed");
    }
    // A damaged file counts as one without names, and can be removed or replaced.
    require(atlas::write_file(folder / L"GB.names", "ANM1 and nothing else"), "Could not write a damaged file");
    Gazetteer names{folder, {gb.pack}, server};
    open(names, 2);
    require(names.here().size() == 1 && names.search(L"trinity st", cambridge).empty() && fetch(names, gb.pack) == State::done && names.search(L"trinity st", cambridge).size() == 1, "A damaged file cannot be replaced");
    // The table that Atlas brings along.
    const auto known = Gazetteer::known();
    require(!known.empty() && std::ranges::all_of(known, [](const auto& p) { return p.country.size() == 2 && p.streets && p.bytes && p.hash.size() == 64; }) && std::ranges::contains(known, "GB", &Gazetteer::Pack::country), "The table of countries is damaged");
    return 0;
}

// ---- The way along the streets

// Google's encoding with six digits, as Valhalla sends a line.
std::string encoded(const std::vector<std::pair<double, double>>& line) {
    std::string text;
    long long before[2]{};
    for (const auto& [lat, lon] : line) {
        int i{};
        for (const double degrees : {lat, lon}) {
            const auto now = std::llround(degrees * 1e6), by = now - std::exchange(before[i++], now);
            for (auto value = static_cast<unsigned long long>(by < 0 ? ~(by << 1) : by << 1);; value >>= 5) {
                const auto part = static_cast<char>((value & 31) + (value > 31 ? 32 : 0) + 63);
                if (part == '\\') { text += '\\'; }   // For JSON.
                text += part;
                if (value <= 31) { break; }
            }
        }
    }
    return text;
}
// What Valhalla writes for these stops: a corner between every two, and a turn there.
std::string valhalla_says(const std::vector<std::pair<double, double>>& stops) {
    std::string legs;
    for (std::size_t i = 1; i < stops.size(); ++i) {
        const auto [a, b] = stops[i - 1];
        const auto [c, d] = stops[i];
        legs += (i > 1 ? "," : "") + std::string{"{\"maneuvers\":[{\"type\":1,\"instruction\":\"Walk north on Long Lane.\",\"length\":0.4,\"begin_shape_index\":0},"
            "{\"type\":15,\"instruction\":\"Turn left onto Mill Road.\",\"length\":0.6,\"begin_shape_index\":1},{\"type\":4,\"instruction\":\"You have arrived.\",\"length\":0,\"begin_shape_index\":2}],"
            "\"summary\":{\"length\":1.0,\"time\":750},\"shape\":\""} + encoded({{a, b}, {c, b}, {c, d}}) + "\"}";
    }
    return "2026-12-24 [INFO] algorithm::bidirectional_a*\n{\"trip\":{\"legs\":[" + legs + "],\"units\":\"kilometers\"}}\n";
}
std::vector<std::pair<double, double>> asked_stops(const std::string& question) {
    std::vector<std::pair<double, double>> stops;
    for (auto at = question.find("\"lat\":"); at != question.npos; at = question.find("\"lat\":", at + 1)) { stops.emplace_back(std::stod(question.substr(at + 6)), std::stod(question.substr(question.find("\"lon\":", at) + 6))); }
    return stops;
}
atlas::Region square(std::string path, std::wstring name, std::uint32_t megabytes, double west, double south, double east, double north) {
    const auto at = [](double lat, double lon) { return atlas::Point{lon + 180, atlas::northing(lat)}; };
    return {std::move(path), std::move(name), "GB", "United Kingdom", "United Kingdom", megabytes, {{at(south, west), at(south, east), at(north, east), at(north, west)}}};
}
// Stands in for the downloads and for the programs.
struct Fakes {
    std::atomic<bool> connected{true}, works{true}, slow{};
    std::atomic<int> saves{}, questions{};
    std::mutex mutex;
    std::string last;
    atlas::Navigator::Tools tools(std::vector<atlas::Region> regions) {
        const std::string package = "the package";
        return {std::move(regions), {L"https://example.invalid/engine", 11, atlas::hash({reinterpret_cast<const unsigned char*>(package.data()), package.size()})},
            [this, package](const std::wstring& url, const std::filesystem::path& to, std::uint64_t, const atlas::Http::Progress& progress) {
                ++saves;
                return connected && atlas::write_file(to, url.ends_with(L"engine") ? package : "roads") && progress(1'000'000);
            },
            [this](const atlas::Program& program, const std::stop_token& stop, const std::function<void(std::string_view)>& piece) {
                atlas::Program::Result result{true, works ? 0u : 1u, {}};
                const auto name = program.file.filename();
                if (name == L"tar.exe") { if (!atlas::write_file(program.folder / L"engine" / L"valhalla_service.exe", "program")) { result.code = 1; } }
                if (name == L"valhalla_build_tiles.exe" && works) {
                    for (const auto* line : {"Parsing ways...\n", "Vali", "dating, finishing\n"}) { piece(line); }
                    while (slow && !stop.stop_requested()) { Sleep(1); }
                    if (stop.stop_requested() || !atlas::write_file(program.folder / L"tiles" / L"0.gph", "tile")) { result.code = 1; }
                }
                if (name == L"valhalla_service.exe") {
                    ++questions;
                    while (slow && !stop.stop_requested()) { Sleep(1); }
                    const auto question = atlas::read_file(program.folder / L"question.json");
                    const std::scoped_lock lock{mutex};
                    last = question;
                    result.output = valhalla_says(asked_stops(question));
                }
                return result;
            }};
    }
};

int routing(const testing::Options&) {
    using atlas::Navigator, atlas::Region, atlas::Stop, atlas::Travel;
    using Outcome = Navigator::Outcome;
    using State = Navigator::State;
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    const auto at = [](double lat, double lon) { return atlas::Point{lon + 180, atlas::northing(lat)}; };
    const auto stops = [&](std::initializer_list<std::pair<double, double>> places) { std::vector<Stop> result; for (const auto& [lat, lon] : places) { result.push_back({at(lat, lon), {}}); } return result; };

    // Regions: the smallest one around every stop, with holes and over the date line.
    auto county = square("a/b/county", L"County", 40, 0, 52, 1, 53), country = square("a/b", L"Country", 400, -5, 50, 2, 56), islands = square("c/islands", L"Islands", 10, 177, -20, 183, -10);
    country.rings.push_back(square("", L"", 0, -4, 54, -3, 55).rings[0]);
    const auto regions = atlas::read_regions(atlas::write_regions(std::vector{country, county, islands}));
    require(regions.size() == 3 && regions[1].id() == "county" && regions[1].name == L"County" && regions[1].megabytes == 40 && regions[1].country == "GB" && atlas::read_regions({}).empty(), "The table of regions did not come back");
    const auto around = [&](std::vector<atlas::Point> points) { const auto* r = atlas::smallest_region(regions, points); return r ? r->id() : ""; };
    require(around({at(52.5, .5)}) == "county" && around({at(52.5, .5), at(55.5, -4.5)}) == "b" && around({at(54.5, -3.5)}).empty() && around({at(-15, 179)}) == "islands" && around({at(-15, -178)}) == "islands" &&
        around({at(52.5, .5), at(-15, 179)}).empty(), "Stops are in the wrong region");
    const auto known = Navigator::usual().regions;
    const auto finds = [&](std::vector<atlas::Point> points) { const auto* r = atlas::smallest_region(known, points); return r ? r->id() + " " + r->country : ""; };
    require(finds({at(52.2, .12), at(52.4, .26)}) == "cambridgeshire GB" && finds({at(48.8566, 2.3522)}) == "ile-de-france FR" && finds({at(40.7128, -74.006)}) == "new-york US" && finds({at(-17.8, 178)}) == "fiji FJ" && finds({at(30, -40)}).empty(),
        "The regions that Atlas knows are wrong");

    // The file that says which country it is: blocks that end where they say.
    const auto file = atlas::country_file(regions[1]);
    std::size_t place{}, blocks{};
    while (place + 4 < file.size()) {
        const auto header = static_cast<std::size_t>(static_cast<unsigned char>(file[place + 3]));
        const auto size_at = file.rfind('\x18', place + 4 + header - 1);
        std::size_t size{}, shift{};
        for (auto i = size_at + 1; i < place + 4 + header; ++i, shift += 7) { size |= static_cast<std::size_t>(file[i] & 127) << shift; }
        place += 4 + header + size;
        ++blocks;
    }
    require(place == file.size() && blocks == 4 && file.contains("United Kingdom") && file.contains("ISO3166-1:alpha2") && !file.contains("Metropolitan"), "The file with the country is not well formed");
    auto french = regions[1];
    french.country = "FR";
    require(atlas::country_file(french).contains("Metropolitan France"), "France is not named as Valhalla knows it");

    // The question and the answer.
    const auto three = stops({{52.2, .1}, {52.21, .12}, {52.22, .11}});
    require(atlas::route_question(three, Travel::cycle, "en-GB") == "{\"locations\":[{\"lat\":52.200000,\"lon\":0.100000},{\"lat\":52.210000,\"lon\":0.120000},{\"lat\":52.220000,\"lon\":0.110000}],"
        "\"costing\":\"bicycle\",\"directions_options\":{\"units\":\"kilometers\",\"language\":\"en-GB\"}}", "The question is wrong");
    const std::vector<std::pair<double, double>> places{{52.2, .1}, {52.21, .12}, {52.22, .11}};
    const auto answer = atlas::read_route(valhalla_says(places), three);
    require(answer.outcome == Outcome::found && answer.route.whole(3) && !answer.route.whole(2) && answer.route.kilometers() == 2 && answer.route.seconds() == 1500, "An answer was not understood");
    const auto& leg = answer.route.legs[0];
    require(leg.line.size() == 3 && atlas::distance(leg.line[1], at(52.21, .1)) < .001 && atlas::distance(leg.line[2], at(52.21, .12)) < .001 && leg.turns.size() == 2 && leg.turns[1].text == L"Turn left onto Mill Road." &&
        leg.turns[1].side == atlas::Side::left && leg.turns[1].at == 1 && leg.turns[1].kilometers == .6, "The line or its turns are wrong");
    require(atlas::read_route("{\"error_code\":171,\"error\":\"No suitable edges\"}", three).outcome == Outcome::no_road && atlas::read_route("log\n{\"error_code\":442}\n", three).outcome == Outcome::no_way &&
        atlas::read_route("{\"error_code\":1}", three).outcome == Outcome::failed && atlas::read_route("", three).outcome == Outcome::failed && atlas::read_route("{\"trip\":{\"legs\":[{}]}}", three).outcome == Outcome::failed &&
        atlas::read_route(valhalla_says(places), std::span{three}.first(2)).outcome == Outcome::failed, "A failure was not understood");
    require(atlas::read_route(valhalla_says({{52.2, .1}, {52.21, .12}, {52.22, .2}}), three).outcome == Outcome::no_road, "A road far from the stop was taken");
    const auto whole = valhalla_says(places);
    for (std::size_t size = 0; size < whole.size(); size += 7) { (void)atlas::read_route(std::string_view{whole}.substr(0, size), three); }
    require(atlas::time_text(20) == L"1 min" && atlas::time_text(1500) == L"25 min" && atlas::time_text(3600) == L"1 h" && atlas::time_text(3900) == L"1 h 5 min", "A time reads wrong");

    // Another program: its output, its code, and that it can be stopped.
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const std::filesystem::path shell = std::filesystem::path{system} / L"cmd.exe";
    std::string pieces;
    const auto said = atlas::Program{shell, {L"/c", L"echo hello& exit 7"}, system}.run({}, [&](std::string_view piece) { pieces += piece; });
    require(said.started && said.code == 7 && said.output.starts_with("hello") && pieces == said.output && !atlas::Program{L"C:\\no\\such.exe", {}, system}.run({}).started, "A program did not run, or its output is lost");
    std::stop_source end;
    std::jthread later{[&] { Sleep(200); end.request_stop(); }};
    const auto start = GetTickCount64();
    const auto stopped = atlas::Program{std::filesystem::path{system} / L"ping.exe", {L"-n", L"60", L"127.0.0.1"}, system, true}.run(end.get_token());
    require(stopped.started && GetTickCount64() - start < 10000, "A program could not be stopped");

    // Downloading, preparing and asking, with stand-ins for the programs.
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-routing-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    Fakes fakes;
    Navigator navigator{folder, fakes.tools(regions)};
    const auto close = stops({{52.2, .1}, {52.21, .12}});
    const auto* region = navigator.region(close);
    require(region && region->id() == "county" && !navigator.ready(*region) && navigator.here().empty() && navigator.megabytes(*region) == 40 && !Navigator{{}, fakes.tools(regions)}.region(close), "A new navigator is not empty");
    std::vector<Navigator::Progress> seen;
    const auto prepare = [&] {
        std::promise<State> done;
        seen.clear();
        navigator.prepare(*region, [&](Navigator::Progress p) { seen.push_back(p); if (p.state > State::preparing) { done.set_value(p.state); } });
        auto result = done.get_future();
        require(result.wait_for(std::chrono::seconds{20}) == std::future_status::ready, "The preparation never ended");
        return result.get();
    };
    fakes.connected = false;
    require(prepare() == State::missing && !navigator.ready(*region) && !navigator.has_engine(), "A download without a connection claims to have worked");
    fakes.connected = true;
    fakes.works = false;
    require(prepare() == State::broken && !navigator.ready(*region) && !std::filesystem::exists(folder / L"new"), "A preparation that failed left something");
    fakes.works = true;
    require(prepare() == State::done && navigator.ready(*region) && navigator.here().size() == 1 && navigator.here()[0].region == region && navigator.here()[0].bytes > 0 && navigator.region(close) == region, "The roads were not prepared");
    require(std::ranges::any_of(seen, [](const auto& p) { return p.state == State::downloading && p.done; }) && std::ranges::any_of(seen, [](const auto& p) { return p.state == State::preparing && p.done == 93; }) &&
        !std::filesystem::exists(folder / L"county" / L"roads.osm.pbf") && atlas::read_file(folder / L"county" / L"valhalla.json").contains("\"./tiles\""), "The preparation does not report, or left its download");
    // Region b holds the county too, but the one that is here comes first.
    const auto ask = [&](const std::vector<Stop>& where) {
        std::promise<Navigator::Answer> got;
        navigator.find(*region, where, Travel::walk, [&](Navigator::Answer a) { got.set_value(std::move(a)); });
        return got.get_future().get();
    };
    require(ask(close).outcome == Outcome::found && fakes.last.contains("pedestrian"), "The question had no answer");
    fakes.slow = true;
    std::atomic<int> answers{};
    std::promise<int> last;
    for (int i = 0; i < 5; ++i) { navigator.find(*region, close, Travel::walk, [&, i](Navigator::Answer) { ++answers; if (i == 4) { last.set_value(i); } }); Sleep(5); }
    fakes.slow = false;
    require(last.get_future().get() == 4 && answers == 1, "An old question was answered");
    fakes.slow = true;
    navigator.find(*region, close, Travel::walk, [&](Navigator::Answer) { ++answers; });
    navigator.forget();
    fakes.slow = false;
    require(ask(close).outcome == Outcome::found && answers == 1, "A forgotten question was answered");
    // Stopping in the middle, then deleting.
    fakes.slow = true;
    std::promise<State> halted;
    const auto* larger = navigator.region(stops({{55.5, -4.5}}));
    navigator.prepare(*larger, [&](Navigator::Progress p) { if (p.state == State::preparing && p.done == 93) { navigator.stop(); } if (p.state > State::preparing) { halted.set_value(p.state); } });
    require(halted.get_future().get() == State::stopped && !navigator.ready(*larger) && navigator.ready(*region), "Stopping did not stop, or took the roads that were here");
    navigator.remove(*region);
    require(navigator.here().empty() && !navigator.has_engine(), "The roads or the programs were not deleted");
    return 0;
}

// ---- The drawn map

// Writes vector tiles as a map server would, so that no test needs one.
using Bytes = std::vector<unsigned char>;
void varint(Bytes& out, std::uint64_t value) {
    for (; value > 127; value >>= 7) { out.push_back(static_cast<unsigned char>(value | 128)); }
    out.push_back(static_cast<unsigned char>(value));
}
void field(Bytes& out, unsigned id, std::uint64_t value) { varint(out, id << 3); varint(out, value); }
template<class Range> void block(Bytes& out, unsigned id, const Range& bytes) {
    varint(out, id << 3 | 2);
    varint(out, bytes.size());
    out.insert(out.end(), bytes.begin(), bytes.end());
}
enum class Form { point = 1, line, area };
struct Feature {
    Form form{};
    std::vector<std::pair<std::string, std::string>> tags;   // Digits become a number.
    std::vector<D2D1_POINT_2F> points;                       // Across the tile from 0 to 1.
};
void layer(Bytes& tile, std::string_view name, const std::vector<Feature>& features) {
    Bytes out, keys, values;
    std::uint64_t tags{};
    field(out, 15, 2);
    block(out, 1, name);
    for (const auto& feature : features) {
        Bytes shape, pairs, steps;
        for (const auto& [key, value] : feature.tags) {
            varint(pairs, tags);
            varint(pairs, tags++);
            block(keys, 3, key);
            Bytes stored;
            if (!value.empty() && std::ranges::all_of(value, [](char c) { return c >= '0' && c <= '9'; }) && key != "housenumber") { field(stored, 5, std::stoull(value)); }
            else { block(stored, 1, value); }
            block(values, 4, stored);
        }
        int x{}, y{};
        for (std::size_t i = 0; i < feature.points.size(); ++i) {
            if (i < 2) { varint(steps, i ? (feature.points.size() - 1) << 3 | 2 : 1 << 3 | 1); }
            for (const auto& [to, from] : {std::pair{std::lround(feature.points[i].x * 4096), &x}, {std::lround(feature.points[i].y * 4096), &y}}) {
                const int by = static_cast<int>(to) - *from;
                varint(steps, static_cast<std::uint32_t>(by << 1 ^ by >> 31));
                *from = static_cast<int>(to);
            }
        }
        if (feature.form == Form::area) { varint(steps, 1 << 3 | 7); }
        block(shape, 2, pairs);
        field(shape, 3, static_cast<std::uint64_t>(feature.form));
        block(shape, 4, steps);
        block(out, 2, shape);
    }
    out.insert(out.end(), keys.begin(), keys.end());
    out.insert(out.end(), values.begin(), values.end());
    block(tile, 3, out);
}

// A town with one long street through its row of tiles, and a lane and a lake of its own in every tile.
constexpr atlas::Tile town{14, 8186, 5447};
Bytes countryside(atlas::Tile key) {
    Bytes tile;
    const float across = std::exp2(static_cast<float>(key.z - town.z));
    const auto here = [&](double x, double y) { return D2D1_POINT_2F{static_cast<float>(x * across - key.x), static_cast<float>(y * across - key.y)}; };
    std::vector<Feature> places;
    for (const auto& [name, kind, at] : {std::tuple{"Testford", "town", here(town.x + .98, town.y + .3)}, {"Old Mill", "quarter", here(town.x - .5, town.y + .5)}}) {
        if (at.x > -.5f && at.x < 1.5f && at.y > -.5f && at.y < 1.5f) { places.push_back({Form::point, {{"class", kind}, {"name", name}, {"rank", "3"}}, {at}}); }
    }
    layer(tile, "place", places);
    layer(tile, "water", {{Form::area, {{"class", "lake"}}, {{.6f, .6f}, {.9f, .6f}, {.9f, .9f}, {.6f, .9f}}}});
    const std::vector<D2D1_POINT_2F> road{{-.02f, .5f}, {.5f, .5f}, {1.02f, .5f}}, lane{{.1f, .8f}, {.5f, .8f}};
    layer(tile, "transportation", {{Form::line, {{"class", "primary"}}, road}, {Form::line, {{"class", "minor"}}, lane}});
    if (key.z == town.z) {
        const std::string street = key.y == town.y ? "Long Stra\xC3\x9F""e" : "";
        layer(tile, "transportation_name", {{Form::line, {{"class", "primary"}, {"name", street}}, road},
            {Form::line, {{"class", "minor"}, {"name", "Lane " + std::to_string(key.x) + " " + std::to_string(key.y)}}, lane}});
        layer(tile, "housenumber", {{Form::point, {{"housenumber", "12"}}, {{.3f, .3f}}}});
    }
    return tile;
}

int shapes(const testing::Options&) {
    using atlas::Caption, atlas::Ink;
    const D2D1_POINT_2F middle{.5f, .25f};
    const std::vector<D2D1_POINT_2F> line{{0, 0}, {1, 1}}, square{{0, 0}, {.5f, 0}, {.5f, .5f}, {0, .5f}};
    Bytes tile;
    layer(tile, "place", {{Form::point, {{"class", "city"}, {"name", "\xE6\x9D\xB1\xE4\xBA\xAC"}, {"name:latin", "Tokio"}, {"name:nonlatin", "\xE6\x9D\xB1\xE4\xBA\xAC"}, {"name:en", "Tokyo"}, {"rank", "1"}}, {middle}},
        {Form::point, {{"class", "town"}, {"name", "K\xC3\xB6ln"}, {"name:latin", "K\xC3\xB6ln"}}, {middle}},
        {Form::point, {{"class", "unheard-of"}, {"name", "Nowhere"}}, {middle}}, {Form::point, {{"class", "city"}}, {middle}}});
    layer(tile, "poi", {{Form::point, {{"class", "railway"}, {"subclass", "station"}, {"name", "Bank"}, {"name:en", "Bank station"}, {"rank", "9"}}, {middle}},
        {Form::point, {{"class", "shop"}, {"name", "A shop"}}, {middle}}});
    layer(tile, "transportation", {{Form::line, {{"class", "motorway"}, {"ramp", "1"}}, line}, {Form::line, {{"class", "primary"}, {"brunnel", "tunnel"}}, line},
        {Form::line, {{"class", "transit"}, {"brunnel", "tunnel"}}, line}, {Form::line, {{"class", "path"}, {"subclass", "corridor"}}, line}});
    layer(tile, "transportation_name", {{Form::line, {{"class", "minor"}, {"name", "Beak Street"}}, line}, {Form::line, {{"class", "path"}, {"name", "Station;Platform 1"}}, line}});
    layer(tile, "building", {{Form::area, {{"height", "12"}}, square}});
    layer(tile, "housenumber", {{Form::point, {{"housenumber", "221b"}}, {middle}}});
    const auto read = atlas::read_shapes(tile, "en");
    const auto count = [&](Ink ink) { return read.paths[static_cast<std::size_t>(ink)].size(); };
    const auto text = [&](Caption kind) {
        const auto found = std::ranges::find(read.texts, kind, &atlas::Shapes::Text::kind);
        require(found != read.texts.end(), "A name is missing");
        return *found;
    };
    require(text(Caption::city).name == L"Tokyo" && text(Caption::city).local == L"\u6771\u4EAC" && text(Caption::town).name == L"K\u00F6ln" && text(Caption::town).local.empty(),
        "A place does not have its name in the reader's language");
    require(atlas::read_shapes(tile, "fr").texts.front().name == L"Tokio", "A language without a name of its own did not fall back to Latin letters");
    require(text(Caption::station).name == L"Bank" && text(Caption::street).name == L"Beak Street" && text(Caption::number).name == L"221b" && read.texts.size() == 5,
        "A name that belongs on the map is wrong, or one that does not was kept");
    const auto at = read.points[text(Caption::station).first];
    require(at.x == middle.x && at.y == middle.y, "A place moved");
    require(count(Ink::building) == 1 && count(Ink::motorway) == 1 && count(Ink::primary) == 1 && !count(Ink::rail) && !count(Ink::path) &&
        read.paths[static_cast<std::size_t>(Ink::motorway)][0].ramp && read.paths[static_cast<std::size_t>(Ink::primary)][0].tunnel, "The lines of the map are wrong");

    // Damage must not lead out of the data. The sanitizer build watches this closely.
    const auto whole = countryside(town);
    for (std::size_t size = 0; size < whole.size(); ++size) { (void)atlas::read_shapes(std::span{whole}.first(size), "en"); }
    for (std::size_t i = 0; i < whole.size(); ++i) {
        for (const unsigned char value : {0, 127, 128, 255}) {
            auto damaged = whole;
            damaged[i] = value;
            const auto kept = atlas::read_shapes(damaged, "en");
            require(std::ranges::all_of(kept.texts, [&](const auto& t) { return t.count && t.first + t.count <= kept.points.size(); }), "A damaged name points past the end");
        }
    }
    return 0;
}

int drawing(const testing::Options&) {
    using atlas::Caption, atlas::Cartography, atlas::Tile;
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    require(Cartography::source({19, 32 * town.x + 31, 32 * town.y}) == town && Cartography::source({15, 2 * town.x, 2 * town.y + 1}) == town &&
        Cartography::source({14, 2 * 4093 + 1, 5}) == Tile{13, 4093, 2} && Cartography::source({0, 0, 0}) == Tile{0, 0, 0}, "A picture comes from the wrong shapes");
    const Tile east{town.z, town.x + 1, town.y};
    const auto left = atlas::read_shapes(countryside(town), "en"), right = atlas::read_shapes(countryside(east), "en");
    const Cartography maps;
    for (const int level : {15, 16, 17}) {
        const float side = 256.f * static_cast<float>(1 << (level - town.z));
        const auto here = maps.place(left, town, level), there = maps.place(right, east, level);
        const auto named = [](const std::vector<Cartography::Name>& names, std::wstring_view text) { return std::ranges::find(names, text, &Cartography::Name::text); };
        // The town's name lies across the edge, whole, at the same place for both.
        if (level == 15) {
            const auto a = named(here, L"Testford"), b = named(there, L"Testford");
            require(a != here.end() && b != there.end() && std::abs(a->x - b->x - side) < .1f && std::abs(a->y - b->y) < .1f && a->x + a->width / 2 > side,
                "Two neighbors disagree about a name on their edge");
        }
        // The street goes on in both, and only one of them names it near the edge.
        const auto streets = [&](const std::vector<Cartography::Name>& names, float edge) {
            return std::ranges::count_if(names, [&](const auto& n) { return n.kind == Caption::street && n.text.starts_with(L"Long") && std::abs(n.x - edge) < 170; });
        };
        require(streets(here, side) + streets(there, 0) <= 1, "A street is named twice at the edge of two tiles");
        for (const auto* names : {&here, &there}) {
            for (const auto& name : *names) {
                if (name.kind != Caption::street) { continue; }
                require(name.x - name.width / 2 >= 0 && name.x + name.width / 2 <= side && name.angle == 0, "A street's name is cut at the edge of its tile, or not on the street");
            }
        }
        require(named(here, L"Long Stra\u00DFe") != here.end() || named(there, L"Long Stra\u00DFe") != there.end(), "The main street has no name");
    }
    const auto numbers = [&](int level) { const auto names = maps.place(left, town, level); return std::ranges::count(names, Caption::number, &Cartography::Name::kind); };
    require(numbers(19) == 1 && !numbers(16), "House numbers show too far out, or not at all");

    // The middle of the lake, and of the road, in both themes.
    const Tile lake{16, 4 * town.x + 3, 4 * town.y + 3}, road{16, 4 * town.x + 1, 4 * town.y + 2};
    const auto color = [&](Tile picture, int x, int y, bool dark) {
        const auto pixels = maps.draw(left, {}, town, picture, dark);
        require(pixels.size() == 256 * 256 * 4, "A picture has the wrong size");
        const auto* p = &pixels[static_cast<std::size_t>(y * 256 + x) * 4];
        return static_cast<unsigned>(p[2] << 16 | p[1] << 8 | p[0]);
    };
    require(color(lake, 80, 80, false) == 0xA9D3E5 && color(lake, 80, 80, true) == 0x14303F && color(road, 40, 0, false) == 0xFFE6A1 && color(road, 40, 0, true) == 0x6A6147,
        "A shape is missing or has the wrong color");
    // The same lake from the coarsest shapes that hold it, for places without their own.
    require(color({19, 32 * town.x + 24, 32 * town.y + 24}, 9, 9, false) == 0xA9D3E5, "The closest level lost the shapes");

    // What is stored comes first, and a coarser tile stands in for a gap, but not for a whole country.
    std::atomic<int> asked{};
    atlas::Drawn drawn{[](Tile key) { return key.z <= 12 ? countryside(key) : Bytes{}; }, [&](Tile key) { ++asked; return atlas::Http::Answer{{}, key.x > town.x + 1 ? 429u : 404u}; }};
    require(!drawn.picture(lake, false, false).empty() && drawn.picture({19, 8 * lake.x, 8 * lake.y}, false, false).empty() && !asked, "The stored shapes did not do, or the map went online");
    require(!drawn.picture(lake, false).empty() && !drawn.picture(lake, true).empty() && asked == 1, "A missing tile was not asked for, or twice in a row");
    require(!drawn.picture({16, lake.x + 8, lake.y}, false).empty() && !drawn.picture({16, lake.x - 8, lake.y}, false).empty() && asked == 2, "A server that asked for quiet did not get it");
    return 0;
}

// The whole of the download, or what stopped it.
atlas::Offline::Progress fetch(atlas::Offline& store, const atlas::Offline::Bounds& bounds, atlas::Offline::Get get) {
    auto end = std::make_shared<std::promise<atlas::Offline::Progress>>();
    auto done = end->get_future();
    store.download(bounds, std::move(get), "en", [end](atlas::Offline::Progress p) { if (p.state != atlas::Offline::State::running) { end->set_value(p); } });
    require(done.wait_for(std::chrono::seconds{60}) == std::future_status::ready, "A download never ended");
    return done.get();
}
// Bounds from fractions of the town's level of tiles.
atlas::Offline::Bounds area(double left, double top, double right, double bottom) {
    const auto lon = [](double x) { return x / (1 << town.z) * 360 - 180; };
    const auto lat = [](double y) { return atlas::latitude(y / (1 << town.z) * 360); };
    return {lon(town.x + left), lat(town.y + bottom), lon(town.x + right), lat(town.y + top)};
}

int offline(const testing::Options&) {
    using atlas::Offline, atlas::Tile;
    using State = Offline::State;
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-offline-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    const auto middle = area(-.9, -.9, 1.9, 1.9);   // Nine tiles, the town in the middle one.
    const auto wanted = Offline::tiles(middle);
    require(wanted.size() == Offline::count(middle) && std::set<Tile>(wanted.begin(), wanted.end()).size() == wanted.size() && wanted.front() == Tile{0, 0, 0} &&
        std::ranges::count(wanted, town.z, &Tile::z) == 9 && wanted[wanted.size() - 9] == town && Offline::count({-180, -85, 180, 85}) > Offline::mostTiles, "The tiles of an area are wrong");

    std::atomic<int> calls{}, busy{}, most{};
    const Offline::Get server = [&](Tile key) {
        ++calls;
        most = std::max(most.load(), ++busy);
        Sleep(2);
        --busy;
        return atlas::Http::Answer{countryside(key), 200};
    };
    const auto file = folder / L"offline.db";
    {
        Offline store{file};
        require(store.areas().empty() && store.shapes(town).empty() && store.search(L"lane", {}).empty() && !std::filesystem::exists(file), "A new store is not empty, or made its file too soon");
        const auto first = fetch(store, middle, server);
        const auto areas = store.areas();
        require(first.state == State::whole && first.done == wanted.size() && first.total == wanted.size() && first.bytes && calls == static_cast<int>(wanted.size()) &&
            most <= static_cast<int>(Offline::parallel), "The download is not whole, or asked too much of the server");
        require(areas.size() == 1 && areas[0].whole && areas[0].name == L"Testford" && areas[0].bytes == first.bytes && store.shapes(town) == countryside(town), "The area was not kept as it came");

        // Again, and around it. Fresh tiles are not asked for twice, and a larger area replaces what it holds.
        calls = 0;
        require(fetch(store, middle, server).state == State::whole && !calls && store.areas().size() == 1, "A download of the same area asked again or doubled it");
        const auto beside = area(1.1, -.9, 3.9, 1.9);
        require(fetch(store, beside, server).state == State::whole && calls < static_cast<int>(Offline::count(beside)) && store.areas().size() == 2, "Two areas do not share their tiles");
    }
    {
        // The next run, and names as people type them.
        Offline store{file};
        const atlas::Point here{(town.x + .5) / (1 << town.z) * 360, (town.y + .5) / (1 << town.z) * 360};
        const auto find = [&](std::wstring_view query) { return store.search(query, here); };
        const auto lanes = find(L"LANE");
        require(lanes.size() == 15 && lanes[0].name == L"Lane 8186 5447" && !lanes[0].town && lanes[0].where == L"Testford", "The nearest lane is not first");
        require(find(L"strasse").size() == 2 && find(L"strasse")[0].name == L"Long Stra\u00DFe", "One long street is listed once for every tile");
        require(find(L"testford").size() == 1 && find(L"testford")[0].where.empty() && find(L"testford")[0].town && std::abs(find(L"testford")[0].at.x - here.x) < .02, "The town was not found where it is");
        require(find(L"8186 5447").size() == 1 && find(L"186").empty() && find(L"l").empty() && find(L"12").empty() && store.search(L"lane", here, 4).size() == 4,
            "The middle of a word, one letter or a house number was found, or too much");

        // Deleting one keeps what the other needs.
        const auto areas = store.areas();
        std::promise<void> gone;
        store.remove(areas[1].id, [&] { gone.set_value(); });
        require(gone.get_future().wait_for(std::chrono::seconds{20}) == std::future_status::ready, "An area was never deleted");
        require(store.areas().size() == 1 && store.shapes(town).empty() && !store.shapes({town.z, town.x + 1, town.y}).empty() && !store.shapes({0, 0, 0}).empty() &&
            find(L"8186 5447").empty() && find(L"8187 5447").size() == 1, "Deleting an area took too much or too little");
    }
    std::filesystem::remove(file);
    Offline store{file};
    // Stopped halfway: what came is kept. The rest comes with the next download.
    calls = 0;
    const auto part = fetch(store, middle, [&](Tile key) { if (calls == 10) { store.stop(); } return server(key); });
    require(part.state == State::stopped && part.done >= 10 && part.done < wanted.size() && store.areas().size() == 1 && !store.areas()[0].whole && !store.shapes({0, 0, 0}).empty(),
        "Stopping lost what had come, or did not stop");
    calls = 0;
    require(fetch(store, middle, server).state == State::whole && calls == static_cast<int>(wanted.size() - part.done) && store.areas().size() == 1 && store.areas()[0].whole, "The rest of a stopped area did not come");
    // A server that is not there, asks for quiet, or lacks one tile.
    const auto far_away = area(96.1, .1, 98.9, .9);
    calls = 0;
    require(fetch(store, far_away, [&](Tile) -> atlas::Http::Answer { if (++calls % 2) { return {}; } throw std::runtime_error("offline"); }).state == State::failed && calls <= 16 && store.areas().size() == 1, "A missing server was asked too often, or gave an area");
    calls = 0;
    require(fetch(store, far_away, [&](Tile) { ++calls; return atlas::Http::Answer{{}, 429}; }).state == State::failed && calls <= 4, "A server that asked for quiet did not get it");
    const auto holed = fetch(store, far_away, [&](Tile key) { return key.z == 9 ? atlas::Http::Answer{{}, 404} : server(key); });
    require(holed.state == State::failed && holed.done + 1 == holed.total && !store.areas()[0].whole, "One missing tile was not noticed, or stopped the rest");
    // Never more than the service allows, however large the tiles are.
    require(fetch(store, {-180, -85, 180, 85}, server).state == State::full, "An area larger than allowed was started");
    std::mt19937 random{1};
    Bytes noise(6'000'000);
    std::ranges::generate(noise, [&] { return static_cast<unsigned char>(random()); });
    const auto heavy = fetch(store, area(5000.1, 0, 5000.9, .9), [&](Tile) { return atlas::Http::Answer{noise, 200}; });
    require(heavy.state == State::full && heavy.bytes < Offline::mostBytes + Offline::parallel * 6'100'000, "The size of a download has no limit");

    // Names that were only seen are kept without their tiles, the last ones of them.
    {
        Offline glance{folder / L"seen.db"};
        const auto shapes = atlas::read_shapes(countryside(town), "en");
        glance.remember({13, 4093, 2723}, shapes);
        require(!std::filesystem::exists(folder / L"seen.db"), "Names were kept from a level without streets");
        glance.remember(town, shapes);
        glance.remember(town, shapes);
        require(glance.search(L"lane", {}).size() == 1 && glance.search(L"testford", {}).size() == 1 && glance.areas().empty() && glance.shapes(town).empty(), "The names of a tile that was seen were not kept, or more than them");
    }
    Offline glance{folder / L"seen.db"};
    require(glance.search(L"lane", {}).size() == 1, "The names that were seen did not outlive the store");
    for (int i = 0; i < Offline::mostSeen + 100; ++i) { glance.remember({town.z, i, 1}, {}); }
    require(glance.search(L"lane", {}).empty(), "The names of tiles seen long ago are never forgotten");

    // A place it cannot write to.
    std::filesystem::create_directories(folder / L"taken.db");
    Offline blocked{folder / L"taken.db"};
    require(fetch(blocked, middle, server).state == State::unsaved && blocked.areas().empty(), "A download without a file claims to have worked");
    require(atlas::write_file(folder / L"damaged.db", std::string(5000, 'x')), "Could not write a damaged file");
    Offline damaged{folder / L"damaged.db"};
    require(damaged.areas().empty() && damaged.search(L"lane", {}).empty() && fetch(damaged, middle, server).state == State::unsaved, "A damaged file was taken for an area");
    return 0;
}

int trips(const testing::Options&) {
    using atlas::Point, atlas::Stop, atlas::Trip;
    const auto at = [](double lat, double lon) { return Point{lon + 180, atlas::northing(lat)}; };
    Trip trip;
    require(trip.length() == 0 && trip.leg(0) == 0, "An empty trip has a length");
    trip.add({at(51.5074, -0.1278), L"London"});
    trip.add({at(48.8566, 2.3522), L"Paris & <Orly>"});
    trip.add({at(52.52, 13.405), {}});
    require(trip.leg(0) == 0 && std::abs(trip.leg(1) - 343.6) < 1 && std::abs(trip.length() - trip.leg(1) - trip.leg(2)) < 1e-9, "The legs do not add up");
    const auto near_text = atlas::distance_text(.2904);
    require(near_text == L"290 m" || near_text == L"0.2 mi", "A short walk is not measured in meters");
    trip.move(2, 0);
    require(trip.stops()[0].name.empty() && trip.stops()[1].name == L"London" && trip.stops()[2].name.starts_with(L"Paris"), "Moving a stop forward lost the order");
    trip.move(0, 2);
    require(trip.stops()[0].name == L"London" && trip.stops()[2].name.empty(), "Moving a stop back lost the order");
    trip.move(5, 0);
    trip.remove(9);
    require(trip.stops().size() == 3 && trip.stops()[2].label() == L"52.52000, 13.40500", "A stop without a name does not show its position");

    // GPX, out and back.
    const auto gpx = atlas::write_gpx(trip);
    require(gpx.find("<name>Paris &amp; &lt;Orly&gt;</name>") != gpx.npos && gpx.find("lat=\"51.507400\" lon=\"-0.127800\"") != gpx.npos, "The GPX file is not well formed");
    const auto back = atlas::read_gpx(gpx);
    require(back.stops().size() == 3 && back.stops()[1].name == L"Paris & <Orly>" && back.stops()[2].name.empty() &&
            std::abs(back.length() - trip.length()) < 0.01, "The trip changed on its way through GPX");
    const auto track = atlas::read_gpx("<gpx><wpt lat=\"1\" lon=\"2\"/><trk><trkseg><trkpt lon = '20.5' lat='-10'><ele>4</ele></trkpt>"
                                       "<trkpt lat=\"91\" lon=\"0\"/><trkpt lat=\"x\" lon=\"0\"/><trkpt lat=\"5\" lon=\"6\"/></trkseg></trk></gpx>");
    require(track.stops().size() == 2 && std::abs(atlas::latitude(track.stops()[0].at.y) + 10) < 1e-9 && track.stops()[0].at.x == 200.5, "A track was read wrongly");
    const auto names = atlas::read_gpx("<?xml version=\"1.0\"?><x:gpx xmlns:x=\"g\"><x:rte><x:name>Coast</x:name><x:rtept lat=\"1\" lon=\"2\">"
                                       "<x:name>O&#39;Hare<![CDATA[ & co]]></x:name></x:rtept><x:rtept lat=\"3\" lon=\"4\"><x:name>Bad &nope;</x:name></x:rtept></x:rte></x:gpx>");
    require(names.stops().size() == 1 && names.stops()[0].name == L"O'Hare & co", "XML names were read wrongly");
    require(atlas::read_gpx("<!DOCTYPE gpx [<!ENTITY a \"b\">]><gpx><wpt lat=\"1\" lon=\"2\"/></gpx>").empty(), "A document type was accepted");
    require(atlas::read_gpx("<html>lat=\"1\" lon=\"2\"</html>").empty() && atlas::read_gpx("<gpx><rtept lat=\"1\"").empty() && atlas::read_gpx("").empty(),
            "A file that is not GPX gave a trip");

    // What is kept between runs.
    atlas::Kept kept{trip, {{at(35.6897, 139.6922), L"T\u014Dky\u014D"}}, {trip.stops()[0]}, atlas::View{{}, at(10, 20), 12.5}, atlas::Layer::simple};
    const auto again = atlas::read_kept(atlas::write_kept(kept));
    require(again.trip.stops().size() == 3 && again.saved.size() == 1 && again.saved[0].name == L"T\u014Dky\u014D" && again.recent.size() == 1 &&
            again.view && again.view->zoom == 12.5 && std::abs(again.view->center.x - 200) < 1e-5 && again.layer == atlas::Layer::simple, "The saved state changed");
    const auto damaged = atlas::read_kept("view 1\nstop 200 0 x\nstop 1 2\nnew-thing 4\n\nsaved a b c\nview 5 5 0\nrecent 3 4 Named place\r\n");
    require(damaged.trip.stops().size() == 1 && damaged.saved.empty() && !damaged.view && damaged.recent.size() == 1 &&
            damaged.recent[0].name == L"Named place" && damaged.layer == atlas::Layer::streets, "A damaged file was not read as far as it goes");
    require(atlas::read_kept(atlas::write_kept({{}, {}, {}, {}, atlas::Layer::drawn})).layer == atlas::Layer::drawn, "The drawn map was not kept");
    require(atlas::read_kept("streets 0\n").layer == atlas::Layer::streets, "A layer turned off by a button that did not say so stayed off");
    return 0;
}

int planning(const testing::Options& options) {
    testing::reset_keyboard();
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    const auto file = folder / L"atlas.txt", route = folder / L"trip.gpx";
    Application app{options.warp};
    {
        atlas::Atlas window{app, false, file};
        window.show(SW_SHOWNOACTIVATE);
        auto& root = window.elements().root();
        auto& map = dynamic_cast<atlas::Map&>(*root.children().front());
        const auto paint = [&] { window.invalidate(); UpdateWindow(window.hwnd()); window.rethrow_callback_error(); app.commit(); };
        const auto settle = [&] { for (int i = 0; i < 3; ++i) { app.post([] { PostQuitMessage(0); }); app.run(); } window.rethrow_callback_error(); };
        const auto press = [&](std::wstring_view name) {
            auto* control = find<controls::Button>(root, name);
            require(control && window.focus_element(*control) && window.elements().key({VK_RETURN, true}), "A trip command is missing or disabled");
            paint();
        };
        // A route from the command line opens before the first layout.
        require(atlas::write_file(route, "<gpx><wpt lat=\"51.5\" lon=\"-0.1\"/><wpt lat=\"48.2\" lon=\"16.4\"/></gpx>"), "Could not write a route");
        window.import_trip(route);
        paint();
        const auto& places = map.world.places;
        const auto place = [&](std::wstring_view name) { return *std::ranges::find(places, name, &atlas::Place::name); };
        const auto beside_list = [&] {
            return std::ranges::all_of(map.trip().stops(), [&](const atlas::Stop& stop) {
                const auto at = map.view.screen(stop.at);
                return at.x > 390 && at.x < map.view.size.width && at.y > 0 && at.y < map.view.size.height;
            });
        };
        require(find<controls::List>(root)->items().count == 2 && beside_list() && map.view.zoom > 8, "Opening a trip did not show all of it beside its list");
        map.clear();
        press(L"Close results");
        press(L"Trip");
        auto* list = find<controls::List>(root);
        require(list && list->items().count == 0 && !find<controls::Button>(root, L"Bookmark") && !find<controls::Button>(root, L"Save\u2026")->enabled(),
                "The trip panel did not open empty");
        require(says(root, L"Click the map to add stops.") && !says(root, L"Offline maps"), "The empty trip does not say what to do");
        for (const auto* name : {L"London", L"Paris", L"Vienna"}) { map.locate(place(name)); paint(); map.add_stop(place(name).at); }
        require(list->items().count == 3 && list->items().label(1) == L"Paris" && !says(root, L"Click the map"), "Stops did not take the names of their cities");
        require(list->select(2), "A stop cannot be selected");
        const auto length = map.trip().length();
        press(L"Move stop up");
        require(map.trip().stops()[1].name == L"Vienna" && list->selected() == 1 && map.trip().length() > length, "Moving a stop did not change the trip");
        require(std::abs(map.view.center.x - place(L"Vienna").at.x) < 1, "Selecting a stop did not show it");
        window.export_trip(route);
        press(L"Remove stop");
        require(map.trip().stops().size() == 2 && list->items().count == 2, "Removing a stop did not shorten the trip");
        window.import_trip(route);
        require(map.trip().stops().size() == 3 && map.trip().stops()[1].name == L"Vienna", "The exported trip did not come back");

        // Drag the first stop out to sea. Only the tiles it touches repaint, and capture ends with the button.
        map.view.zoom = 8;
        map.center(place(L"Paris").at);
        paint();
        const auto origin = map.viewport_bounds();
        const auto pixel = [&](atlas::Point p) { return MAKELPARAM(std::lround((origin.x + p.x) * window.scale()), std::lround((origin.y + p.y) * window.scale())); };
        auto from = map.view.screen(map.trip().stops()[0].at);
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pixel(from));
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, pixel({from.x + 60, from.y - 40}));
        paint();
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, pixel({from.x + 60, from.y - 40}));
        const auto moved = map.view.screen(map.trip().stops()[0].at);
        require(map.trip().stops().size() == 3 && std::abs(moved.x - from.x - 60) < 2 && std::abs(moved.y - from.y + 40) < 2 &&
                map.trip().stops()[0].name.empty() && !window.pointer_captured(), "Dragging a stop did not move just that stop");

        // The start is a disc in its own color, the end a pin that can also be held by its head.
        const auto drawn = [&](std::size_t stop, LONG right, LONG up) {
            const auto image = map.layer.Children().First().Current().as<composition::SpriteVisual>();
            const auto surface = image.Brush().as<composition::CompositionSurfaceBrush>().Surface();
            const double scale = surface.as<composition::CompositionVirtualDrawingSurface>().SizeInt32().Width / 360.;
            const auto at = map.trip().stops()[stop].at;
            const auto color = testing::surface_pixel(app, surface, std::lround(at.x * scale) + right, std::lround(at.y * scale) - up);
            return std::array{color.r, color.g, color.b};
        };
        const auto head = static_cast<LONG>(atlas::Map::pinHeight);
        require(drawn(2, 6, head) == drawn(1, 5, 0) && drawn(0, 5, 0) != drawn(1, 5, 0) && drawn(0, 0, head) != drawn(1, 5, 0),
                "The start, the end and the stop between them look the same");
        const auto over = [&](std::size_t stop) {
            const auto at = map.view.screen(map.trip().stops()[stop].at);
            return atlas::Point{at.x + 2, at.y - atlas::Map::pinHeight};
        };
        const auto touched = [&](atlas::Point p) { return map.stop_at({static_cast<float>(p.x), static_cast<float>(p.y)}); };
        from = over(2);
        require(touched(from) == 2 && !touched(over(0)) && !touched(over(1)), "The pin cannot be held by its head, or another stop has one");
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pixel(from));
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, pixel({from.x - 30, from.y + 50}));
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, pixel({from.x - 30, from.y + 50}));
        paint();
        require(map.trip().stops().size() == 3 && std::abs(over(2).x - from.x + 30) < 2 && std::abs(over(2).y - from.y - 50) < 2, "The pin jumped when it was held by its head");

        // The menu under the pointer, by keyboard and by a click on a stop.
        press(L"Close results");
        window.focus_element(map);
        SendMessageW(window.hwnd(), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(window.hwnd()), -1);
        settle();
        const auto popup = FindWindowExW(nullptr, nullptr, nullptr, L"Map");
        require(popup && IsWindowVisible(popup), "The keyboard did not open the map's menu");
        PostMessageW(popup, WM_KEYDOWN, VK_DOWN, 1);
        PostMessageW(popup, WM_KEYDOWN, VK_RETURN, 1);
        settle();
        require(!IsWindowVisible(popup), "Choosing did not close the menu");
        find<controls::List>(root);
        press(L"Browse places");
        require(find<controls::List>(root)->select(42), "A place cannot be selected");
        press(L"Bookmark");

        // A small town, by the start of its name. Atlas opens the world's towns when someone searches.
        auto& field = *find<TextBox>(root);
        window.focus_element(field);
        field.set_text(L"saffron wal");
        auto* found = find<controls::List>(root);
        const auto due = GetTickCount64() + 20000;
        while (!found->items().count || !found->items().label(0).starts_with(L"Saffron Walden, England")) { require(GetTickCount64() < due, "A town of the world was not found"); settle(); Sleep(2); }
        require(found->select(0) && atlas::distance(map.view.center, {180.2418, atlas::northing(52.0230)}) < 3, "Choosing a town did not go there");
        settle();
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        window.rethrow_callback_error();
    }
    {
        atlas::Atlas window{app, false, file};
        auto& map = dynamic_cast<atlas::Map&>(*window.elements().root().children().front());
        require(map.trip().stops().size() == 3 && map.trip().stops()[1].name == L"Vienna" && map.world.places[42].saved, "The trip or a bookmark did not outlive the program");
        window.show(SW_SHOWNOACTIVATE);
        window.invalidate();
        UpdateWindow(window.hwnd());
        auto& root = window.elements().root();
        auto* recent = find<controls::Button>(root, L"Recent");
        require(recent && window.focus_element(*recent) && window.elements().key({VK_RETURN, true}) && find<controls::List>(root)->items().label(0).starts_with(L"Saffron Walden, England"),
            "A town that was visited is not among the recent places");
    }
    app.close();
    return 0;
}

// Neither address is allowed, so nothing here ever goes online.
void stay_local() {
    THROW_IF_WIN32_BOOL_FALSE(SetEnvironmentVariableW(L"COMPOSIA_ATLAS_TILE_URL", L"none"));
    THROW_IF_WIN32_BOOL_FALSE(SetEnvironmentVariableW(L"COMPOSIA_ATLAS_SHAPE_URL", L"none"));
    THROW_IF_WIN32_BOOL_FALSE(SetEnvironmentVariableW(L"COMPOSIA_ATLAS_NAMES_URL", L"none"));
}

// The choice of maps, and what a run without a connection makes of it.
int layers(const testing::Options& options) {
    using atlas::Layer;
    testing::reset_keyboard();
    stay_local();
    const auto file = std::filesystem::temp_directory_path() / (L"composia-atlas-layers-" + std::to_wstring(GetCurrentProcessId())) / L"atlas.txt";
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(file.parent_path(), error); });
    Application app{options.warp};
    const auto run = [&](bool online, Layer expected, auto&& body) {
        atlas::Atlas window{app, online, file};
        window.show(SW_SHOWNOACTIVATE);
        auto& root = window.elements().root();
        auto& map = dynamic_cast<atlas::Map&>(*root.children().front());
        const auto paint = [&] { window.invalidate(); UpdateWindow(window.hwnd()); window.rethrow_callback_error(); app.commit(); };
        const auto settle = [&] { for (int i = 0; i < 3; ++i) { app.post([] { PostQuitMessage(0); }); app.run(); } window.rethrow_callback_error(); };
        paint();
        require(window.layer() == expected && map.streets == (expected != Layer::simple), "Atlas did not start on the map it was left on");
        // By keyboard, down to a row of the menu.
        const auto choose = [&](std::wstring_view now, int row, std::size_t rows) {
            auto* button = find<controls::Button>(root, now);
            require(button && window.focus_element(*button) && window.elements().key({VK_RETURN, true}), "The map button does not say which map is in use, or took no key");
            settle();
            const auto popup = FindWindowExW(nullptr, nullptr, nullptr, L"Choose the map");
            RECT box{};
            require(popup && IsWindowVisible(popup) && GetClientRect(popup, &box) && std::lround(static_cast<float>(box.bottom) / window.scale() / 36) == static_cast<long>(rows), "The choice of maps did not open, or offers a map that cannot show");
            for (int i = 0; i <= row; ++i) { PostMessageW(popup, WM_KEYDOWN, VK_DOWN, 1); }
            PostMessageW(popup, WM_KEYDOWN, VK_RETURN, 1);
            settle();
            paint();
        };
        body(window, map, choose);
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        window.rethrow_callback_error();
    };
    run(true, Layer::streets, [&](atlas::Atlas& window, atlas::Map& map, auto&& choose) {
        map.zoom(10);
        choose(L"Map: Streets", 2, 3);
        require(window.layer() == Layer::simple && !map.streets && map.view.zoom <= atlas::Map::simpleZoom * 1.01 && map.summary() == L"Choose Streets to look closer",
            "The simple map did not say where to find more");
    });
    run(true, Layer::simple, [&](atlas::Atlas& window, atlas::Map& map, auto&& choose) {
        choose(L"Map: Simple", 1, 3);
        require(window.layer() == Layer::drawn && map.streets, "The drawn map did not come");
        auto* credit = find<controls::Button>(window.elements().root(), L"OpenFreeMap \u00A9 OpenMapTiles Data from OpenStreetMap");
        require(credit && credit->bounds().width > 300, "The drawn map does not credit its makers");
    });
    run(true, Layer::drawn, [&](atlas::Atlas& window, atlas::Map& map, auto&& choose) {
        choose(L"Map: Drawn", 0, 3);
        require(window.layer() == Layer::streets && map.streets && find<controls::Button>(window.elements().root(), L"\u00A9 OpenStreetMap contributors"), "The streets did not come back");
    });
    // One run offline must not change what the next one online shows.
    run(false, Layer::simple, [&](atlas::Atlas&, atlas::Map& map, auto&& choose) {
        map.zoom(10);
        require(map.summary() != L"Choose Streets to look closer", "Atlas offers streets it cannot load");
        (void)choose;
    });
    run(true, Layer::streets, [](auto&&...) {});
    app.close();
    return 0;
}

// Two clicks and a way between them, from the first download to the next run.
int routes(const testing::Options& options) {
    testing::reset_keyboard();
    stay_local();
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-routes-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    const auto file = folder / L"atlas.txt";
    Fakes fakes;
    const std::vector regions{square("a/county", L"County", 40, 0, 52, 1, 53)};
    const auto at = [](double lat, double lon) { return atlas::Point{lon + 180, atlas::northing(lat)}; };
    Application app{options.warp};
    const auto run = [&](bool online, auto&& body) {
        atlas::Atlas window{app, online, file, {[](atlas::Tile) { return atlas::Http::Answer{}; }, {}, {}, fakes.tools(regions)}};
        window.show(SW_SHOWNOACTIVATE);
        auto& root = window.elements().root();
        auto& map = dynamic_cast<atlas::Map&>(*root.children().front());
        const auto paint = [&] { window.invalidate(); UpdateWindow(window.hwnd()); window.rethrow_callback_error(); app.commit(); };
        const auto turn = [&] { app.post([] { PostQuitMessage(0); }); app.run(); window.rethrow_callback_error(); };
        const auto until = [&](auto&& done, const char* what) { for (const auto due = GetTickCount64() + 20000; !done();) { require(GetTickCount64() < due, what); turn(); Sleep(1); } };
        const auto press = [&](std::wstring_view name) {
            auto* control = find<controls::Button>(root, name);
            require(control && window.focus_element(*control) && window.elements().key({VK_RETURN, true}), "A command of the trip is missing or disabled");
            paint();
        };
        // On the map, right of the panel.
        const auto click = [&](atlas::Point p) {
            const auto b = map.viewport_bounds();
            const auto s = map.view.screen(p);
            const auto where = MAKELPARAM(std::lround((b.x + s.x) * window.scale()), std::lround((b.y + s.y) * window.scale()));
            SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, where);
            SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, where);
            paint();
        };
        const auto look = [&](atlas::Point p, int level) { map.zoom(level - static_cast<int>(std::lround(map.view.level()))); map.center(p); paint(); };
        paint();
        body(window, root, map, paint, until, press, click, look);
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        window.rethrow_callback_error();
    };
    const auto start = at(52.21, .13), end = at(52.205, .14), third = at(52.2, .135);
    const auto has = [](Element& root, std::wstring_view name) { return find<controls::Button>(root, name) != nullptr; };
    run(true, [&](atlas::Atlas& window, Element& root, atlas::Map& map, auto&& paint, auto&& until, auto&& press, auto&& click, auto&& look) {
        look(at(52.205, .12), 14);
        press(L"Trip");
        auto* list = find<controls::List>(root);
        auto* travel = find<controls::RadioGroup>(root);
        require(travel && travel->selected() == 0 && travel->select(1), "The trip has no choice of walking");
        click(start);
        require(!has(root, L"Get Valhalla and the roads, 40 MB") && fakes.saves == 0, "One stop asks for roads");
        click(end);
        // Nothing is fetched until the user says so. The straight line stays.
        require(map.trip().stops().size() == 2 && !map.has_route() && has(root, L"Get Valhalla and the roads, 40 MB") && fakes.saves == 0 && list->items().count == 2, "Two clicks do not offer the roads, or fetched them");
        press(L"Offline");
        require(!has(root, L"Get Valhalla and the roads, 40 MB") && has(root, L"Download this area"), "The offer of the roads covers another panel");
        press(L"Trip");
        fakes.slow = true;
        press(L"Get Valhalla and the roads, 40 MB");
        until([&] { return has(root, L"Stop") && std::filesystem::exists(folder / L"navigation" / L"engine"); }, "The preparation cannot be stopped");
        require(find<controls::Progress>(root) && says(root, L"the roads: "), "The preparation does not show how far it is");
        press(L"Stop");
        until([&] { return has(root, L"Get the roads, 40 MB"); }, "The preparation did not stop, or lost the programs");
        require(!find<controls::Progress>(root), "The progress stayed after the preparation");
        fakes.slow = false;
        press(L"Get the roads, 40 MB");
        until([&] { return map.has_route(); }, "There is no way after the roads came");
        // The stop, its two turns and the next stop.
        require(!has(root, L"Get the roads, 40 MB") && !has(root, L"Stop") && list->items().count == 4 && list->items().label(2) == L"Turn left onto Mill Road." && map.summary().ends_with(L"13 min"), "The turns are not listed, or the time is missing");
        require(list->select(2) && map.view.level() > 16.9 && atlas::distance(map.view.center, {start.x, end.y}) < .05 && !find<controls::Button>(root, L"Remove stop")->enabled(), "Choosing a turn did not show it");
        require(list->select(3) && atlas::distance(map.view.center, end) < .05 && find<controls::Button>(root, L"Remove stop")->enabled(), "Choosing the last stop did not show it");
        paint();

        // A third stop, a bicycle, and a stop that is dragged away.
        look(at(52.205, .12), 14);
        click(third);
        until([&] { return map.has_route() && list->items().count == 7; }, "A third stop has no way");
        require(travel->select(2), "The trip has no choice of cycling");
        until([&] { return map.has_route() && fakes.last.contains("bicycle"); }, "The bicycle got the way of the walker");
        press(L"Close results");
        const auto bounds = map.viewport_bounds();
        const auto pixel = [&](atlas::Point p) { const auto s = map.view.screen(p); return MAKELPARAM(std::lround((bounds.x + s.x) * window.scale()), std::lround((bounds.y + s.y) * window.scale())); };
        const auto away = at(52.215, .145);
        SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pixel(end));
        SendMessageW(window.hwnd(), WM_MOUSEMOVE, MK_LBUTTON, pixel(away));
        paint();
        const int before = fakes.questions;
        require(!map.has_route() && atlas::distance(map.trip().stops()[1].at, away) < .05, "A stop keeps its old way while it moves");
        SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, pixel(away));
        until([&] { return map.has_route() && fakes.questions == before + 1; }, "Letting go of a stop did not ask for the new way once");

        // From the menu, to a place and then from one.
        map.clear();
        const auto menu = [&](atlas::Point p, int row) {
            map.center(p);
            paint();
            window.focus_element(map);
            SendMessageW(window.hwnd(), WM_CONTEXTMENU, reinterpret_cast<WPARAM>(window.hwnd()), -1);
            const auto popup = FindWindowExW(nullptr, nullptr, nullptr, L"Map");
            until([&] { return popup && IsWindowVisible(popup); }, "The map's menu did not open");
            for (int i = 0; i < row; ++i) { PostMessageW(popup, WM_KEYDOWN, VK_DOWN, 1); }   // The first row is current already.
            PostMessageW(popup, WM_KEYDOWN, VK_RETURN, 1);
            until([&] { return !IsWindowVisible(popup); }, "Choosing did not close the map's menu");
        };
        press(L"Trip");
        travel->select(0);
        press(L"Close results");
        menu(end, 2);
        until([&] { return map.trip().stops().size() == 1 && map.wantsStart && find<controls::List>(root); }, "Directions to a place do not wait for the start");
        require(travel->selected() == 1 && travel->select(2), "Directions follow a straight line");
        require(map.is_end(0), "The place to go looks like the start");
        look(at(52.205, .12), 14);
        click(start);
        until([&] { return map.has_route(); }, "The start that was clicked leads nowhere");
        require(atlas::distance(map.trip().stops()[0].at, start) < .05 && atlas::distance(map.trip().stops()[1].at, end) < .05 && !map.wantsStart && map.is_end(1) && !map.is_end(0), "The start came after the end");
        menu(third, 1);
        until([&] { return map.has_route() && atlas::distance(map.trip().stops()[0].at, third) < .05; }, "A new start has no way");
        require(map.trip().stops().size() == 2 && atlas::distance(map.trip().stops()[0].at, third) < .05 && atlas::distance(map.trip().stops()[1].at, end) < .05, "Directions from a place did not change just the start");

        // From a search result, and too far away to walk.
        auto& search = *find<TextBox>(root);
        window.focus_element(search);
        search.set_text(L"cambridge");
        until([&] { return list->items().count && list->items().label(0).starts_with(L"Cambridge, England"); }, "The town was not found");
        require(list->select(0), "The town cannot be selected");
        press(L"Directions");
        until([&] { return map.has_route(); }, "Directions to a town lead nowhere");
        require(map.trip().stops()[1].name.starts_with(L"Cambridge, England") && map.trip().stops().size() == 2, "Directions to a town did not change just the end");
        map.edit([&](atlas::Trip& trip) { trip.add({at(48, 16), L"Vienna"}); });
        require(!map.has_route() && !has(root, L"Get the roads, 40 MB"), "A walk to Vienna was offered");
        map.pop();
        until([&] { return map.has_route(); }, "The way did not come back");
    });
    run(false, [&](atlas::Atlas&, Element& root, atlas::Map& map, auto&& paint, auto&& until, auto&& press, auto&&, auto&&) {
        // The next run, without a connection.
        until([&] { return map.has_route(); }, "The way did not outlive the program");
        press(L"Trip");
        auto* travel = find<controls::RadioGroup>(root);
        require(travel->selected() == 2 && travel->select(0) && !map.has_route() && find<controls::List>(root)->items().count == 2, "The straight line did not come back");
        require(travel->select(1), "Walking cannot be chosen again");
        until([&] { return map.has_route(); }, "The way did not come back");
        const int saves = fakes.saves;
        press(L"Offline");
        auto* list = find<controls::List>(root);
        require(list->items().count == 1 && list->items().label(0) == L"Roads, County" && list->select(0), "The roads are not listed");
        press(L"Delete area");
        paint();
        require(!list->items().count && !map.has_route() && !std::filesystem::exists(folder / L"navigation" / L"county"), "The roads were not deleted, or their way stayed");
        press(L"Trip");
        require(!has(root, L"Get Valhalla and the roads, 40 MB") && fakes.saves == saves, "Atlas offers a download when it was told to stay offline");
    });
    app.close();
    return 0;
}

// Downloads what is in view, finds a street in it and goes there without a connection.
int downloads(const testing::Options& options) {
    using atlas::Layer;
    using State = atlas::Offline::State;
    testing::reset_keyboard();
    stay_local();
    const auto folder = std::filesystem::temp_directory_path() / (L"composia-atlas-downloads-" + std::to_wstring(GetCurrentProcessId()));
    const auto cleanup = wil::scope_exit([&] { std::error_code error; std::filesystem::remove_all(folder, error); });
    auto file = folder / L"one" / L"atlas.txt";
    const auto calls = std::make_shared<std::atomic<int>>();
    const auto open = std::make_shared<wil::unique_event>();
    open->create(wil::EventOptions::ManualReset);
    const atlas::Offline::Get server = [calls, open](atlas::Tile key) {
        ++*calls;
        open->wait(10000);
        return atlas::Http::Answer{countryside(key), 200};
    };
    const atlas::Point home{(town.x + .5) / (1 << town.z) * 360, (town.y + .5) / (1 << town.z) * 360};
    Application app{options.warp};
    // The country of the map, and the one that Windows is set to.
    const auto home_name = atlas::home_country();
    const Country gb{"GB"}, own{home_name.empty() ? "GB" : home_name};
    const auto asked = std::make_shared<std::vector<std::string>>();
    const atlas::Gazetteer::Get streets = [asked, gb](const std::string& country, const atlas::Http::Progress& progress) {
        asked->push_back(country);
        (void)progress(gb.bytes.size());
        return atlas::Http::Answer{gb.bytes, 200};
    };
    const auto run = [&](bool online, auto&& body) {
        atlas::Atlas window{app, online, file, {server, {gb.pack, own.pack}, streets, {}}};
        window.show(SW_SHOWNOACTIVATE);
        auto& root = window.elements().root();
        auto& map = dynamic_cast<atlas::Map&>(*root.children().front());
        const auto paint = [&] { window.invalidate(); UpdateWindow(window.hwnd()); window.rethrow_callback_error(); app.commit(); };
        const auto until = [&](auto&& done, const char* what) {
            for (const auto due = GetTickCount64() + 20000; !done();) {
                require(GetTickCount64() < due, what);
                app.post([] { PostQuitMessage(0); });
                app.run();
                window.rethrow_callback_error();
                Sleep(2);
            }
        };
        const auto press = [&](std::wstring_view name) {
            auto* control = find<controls::Button>(root, name);
            require(control && window.focus_element(*control) && window.elements().key({VK_RETURN, true}), "A command of the offline maps is missing or disabled");
            paint();
        };
        paint();
        body(window, root, map, paint, until, press);
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        window.rethrow_callback_error();
    };
    // A street on the drawn map can be found once it was seen.
    open->SetEvent();
    run(true, [&](atlas::Atlas& window, Element& root, atlas::Map& map, auto&& paint, auto&& until, auto&&) {
        window.show_layer(Layer::drawn);
        map.zoom(16 - static_cast<int>(std::lround(map.view.level())));
        map.center(home);
        paint();
        auto& search = *find<TextBox>(root);
        window.focus_element(search);
        until([&] {
            search.set_text(search.text().ends_with(L'7') ? L"lane 8186 544" : L"lane 8186 5447");
            const auto* list = find<controls::List>(root);
            return list && list->items().count == 1 && list->items().label(0) == L"Lane 8186 5447, Testford";
        }, "A street that was seen cannot be found");
        window.show_layer(Layer::streets);
        map.fit();
    });
    open->ResetEvent();
    *calls = 0;
    run(true, [&](atlas::Atlas& window, Element& root, atlas::Map& map, auto&& paint, auto&& until, auto&& press) {
        press(L"Offline");
        auto* list = find<controls::List>(root);
        require(list && !list->items().count && !find<controls::Button>(root, L"Delete area")->enabled(), "The offline panel did not open empty");
        press(L"Download this area");
        require(!*calls && window.progress().state == State::stopped, "The whole world started to download");
        map.zoom(15 - static_cast<int>(std::lround(map.view.level())));
        map.center(home);
        paint();
        press(L"Download this area");
        require(window.progress().state == State::running && window.layer() == Layer::streets && !find<controls::Button>(root, L"Download this area"), "The download did not start, or changed the map");
        const auto* bar = find<controls::Progress>(root);
        require(bar && bar->value() == 0 && says(root, L"Starting"), "The download does not show how far it is");
        until([&] { return *calls > 0; }, "The download asked for nothing");
        press(L"Stop");
        require(!list->items().count, "An area without a single tile is listed");
        open->SetEvent();
        until([&] { return window.progress().state != State::running; }, "The download did not stop");
        require(window.progress().state == State::stopped, "Stop did something else");
        press(L"Download this area");
        until([&] { return window.progress().state != State::running; }, "The download did not end");
        require(window.progress().state == State::whole && list->items().count == 1 && list->items().label(0) == L"Testford", "The area is not listed");
        require(!find<controls::Progress>(root) && says(root, L"Done, "), "The end of the download does not show");

        // Its streets are places to search for, visit and bookmark.
        auto& search = *find<TextBox>(root);
        window.focus_element(search);
        search.set_text(L"lane 8186 5447");
        until([&] { return list->items().count == 1 && list->items().label(0) == L"Lane 8186 5447, Testford"; }, "A street in the area was not found");
        map.fit();
        require(list->select(0) && std::abs(map.view.center.x - home.x) < .01 && std::abs(map.view.center.y - home.y) < .01 && map.view.level() > 14, "Choosing a street did not go there");
        press(L"Bookmark");
        require(list->items().count == 1, "A bookmarked street is listed twice");
        press(L"Saved");
        require(list->items().count == 1 && list->items().label(0) == L"\u2605 Lane 8186 5447, Testford", "A street could not be bookmarked");
    });
    run(false, [&](atlas::Atlas& window, Element& root, atlas::Map& map, auto&& paint, auto&& until, auto&& press) {
        *calls = 0;
        require(window.layer() == Layer::drawn && std::ranges::any_of(map.world.places, [](const auto& p) { return p.saved && p.name == L"Lane 8186 5447, Testford"; }), "The area or the bookmark did not outlive the program");
        map.center(home);
        map.zoom(0);
        paint();
        const double count = std::exp2(std::round(map.view.level()));
        const atlas::Tile middle{static_cast<int>(std::round(map.view.level())), static_cast<int>(map.view.center.x / 360 * count), static_cast<int>(map.view.center.y / 360 * count)};
        until([&] { return map.source->pixels(middle) != nullptr; }, "The downloaded area does not show without a connection");
        press(L"Offline");
        auto* list = find<controls::List>(root);
        press(L"Download this area");
        require(!*calls && window.progress().state != State::running, "Atlas went online when it was told not to");
        map.fit();
        require(list->select(0) && map.view.level() > 14 && std::abs(map.view.center.x - home.x) < .01, "Choosing an area did not show it");
        press(L"Delete area");
        until([&] { return !list->items().count; }, "The area was not deleted");
        until([&] { return window.layer() == Layer::simple; }, "A map that is gone still shows");
        require(!*calls && asked->empty(), "Atlas went online when it was told not to");
    });

    // The first run offers the streets of the user's country, and asks no server before the answer.
    const auto show_town = [&](atlas::Map& map) { map.zoom(15 - static_cast<int>(std::lround(map.view.level()))); map.center(home); };
    const auto has = [](Element& root, std::wstring_view name) { return find<controls::Button>(root, name) != nullptr; };
    file = folder / L"two" / L"atlas.txt";
    run(true, [&](atlas::Atlas&, Element& root, atlas::Map& map, auto&& paint, auto&&, auto&& press) {
        require(has(root, L"Download") == !home_name.empty() && asked->empty(), "The first run did not offer street names, or did not wait for an answer");
        if (!home_name.empty()) { press(L"Not now"); }
        require(!has(root, L"Download") && !has(root, L"Not now") && map.focused() == !home_name.empty(), "The offer did not go away");
        show_town(map);
        paint();
    });
    const auto in_britain = atlas::country_name("GB");
    run(true, [&](atlas::Atlas& window, Element& root, atlas::Map&, auto&& paint, auto&& until, auto&& press) {
        require(!has(root, L"Download"), "The offer came back after an answer");
        press(L"Offline");
        // The panel has them for the country on the map.
        auto* list = find<controls::List>(root);
        const auto title = [&] {
            std::wstring name;
            for (const auto& child : list->parent()->children()) { if (const auto* button = dynamic_cast<controls::Button*>(child.get()); button && button->name().contains(in_britain)) { name = button->name(); } }
            return name;
        };
        until([&] { return title().ends_with(L" KB"); }, "The panel does not offer the country on the map");
        press(title());
        until([&] { return list->items().count == 1; }, "The street names did not arrive");
        require(*asked == std::vector<std::string>{"GB"} && list->items().label(0) == L"Street names, " + in_britain && title().ends_with(L", here already"), "The wrong country came, or it is not listed");
        auto& search = *find<TextBox>(root);
        window.focus_element(search);
        search.set_text(L"trinity stre");
        until([&] { return list->items().count && std::ranges::any_of(std::views::iota(std::size_t{}, list->items().count), [&](auto i) { return list->items().label(i) == L"Trinity Street, Cambridge"; }); }, "A street of the country was not found");
        paint();
        press(L"Offline");
        require(list->select(0), "The street names cannot be selected");
        press(L"Delete area");
        require(!list->items().count && title().ends_with(L" KB"), "The street names were not deleted");
    });
    if (home_name.empty()) { app.close(); return 0; }
    file = folder / L"three" / L"atlas.txt";
    asked->clear();
    run(true, [&](atlas::Atlas&, Element& root, atlas::Map&, auto&&, auto&& until, auto&& press) {
        press(L"Download");
        until([&] { return has(root, L"Close"); }, "The offered names did not arrive");
        require(*asked == std::vector{home_name} && std::filesystem::exists(folder / L"three" / L"names" / (std::wstring{home_name.begin(), home_name.end()} + L".names")), "The wrong country was downloaded");
        press(L"Close");
    });
    run(true, [&](atlas::Atlas&, Element& root, atlas::Map&, auto&&, auto&&, auto&&) { require(!has(root, L"Download"), "The offer came back after it was taken"); });
    app.close();
    return 0;
}

int navigation(const testing::Options& options) {
    atlas::View view{{800, 400}};
    const atlas::Point cursor{520, 120};
    const auto original = view.at(cursor);
    view.magnify(cursor, 2);
    const auto zoomed = view.screen(original);
    require(std::abs(zoomed.x - cursor.x) < 0.01 && std::abs(zoomed.y - cursor.y) < 0.01,
            "Zoom moved the place under the pointer");
    view.move({1000, -1000});
    require(std::abs(view.center.x - 270) < 0.001 && std::abs(view.center.y - 45) < 0.001, "Pan left the map");
    require(std::abs(atlas::distance({359, 180}, {1, 180}) - 222.39) < 0.1, "Long way around the date line");

    const auto pin = atlas::coordinates(L" 51.5074, -0.1278 ");
    require(pin && std::abs(atlas::latitude(pin->y) - 51.5074) < 1e-8 &&
            std::abs(pin->x - 179.8722) < 1e-8, "Coordinate lookup lost precision");
    require(!atlas::coordinates(L"89, 10") && !atlas::coordinates(L"0, 181") &&
            !atlas::coordinates(L"12,34 trailing"), "Accepted invalid coordinates");
    require(atlas::northing(90) == 0 && atlas::northing(-90) == 360, "Mercator latitude escaped the map");
    view.magnify({400, 200}, 65536);
    view.move(*pin);
    const auto street = view.at(cursor);
    view.magnify(cursor, 0.5f);
    require(std::abs(view.screen(street).x - cursor.x) < 0.01, "Street zoom drifted");
    Application app{options.warp};
    atlas::Atlas window{app, false};
    window.show(SW_SHOWNOACTIVATE);
    auto& root = window.elements().root();
    auto& map = dynamic_cast<atlas::Map&>(*root.children().front());
    const auto paint = [&] {
        window.invalidate();
        UpdateWindow(window.hwnd());
        window.rethrow_callback_error();
        app.commit();
    };
    paint();
    require(!map.source && !map.streets, "Offline mode started a tile source");
    const auto& places = map.world.places;
    require(places.size() == 1493, "Incomplete Natural Earth data");
    auto press = [&](std::wstring_view name) {
        auto* control = find<controls::Button>(root, name);
        require(control && window.focus_element(*control) && window.elements().key({VK_RETURN, true}),
                "Map command missing or not reachable by keyboard");
        paint();
    };
    require(!find<controls::List>(root), "The place drawer should start closed");
    const auto checkHit = [&](std::wstring_view name) {
        auto* control = find<controls::Button>(root, name);
        require(control != nullptr, "Missing floating control");
        const auto b = control->viewport_bounds();
        require(window.elements().hit_test({b.x + b.width / 2, b.y + b.height / 2}) == control,
                "Map covered a floating button");
    };
    checkHit(L"Zoom in");
    checkHit(L"Countries");
    press(L"Zoom in");
    require(map.view.zoom == 2, "Zoom button did not change the map");
    press(L"World");
    press(L"Cities");
    auto* list = find<controls::List>(root);
    require(list && list->items().count == 1251, "Wrong number of cities");
    press(L"Countries");
    require(list->items().count == 242, "Wrong number of countries");
    press(L"Browse places");
    auto& results = *list;
    auto* star = find<controls::Button>(root, L"Bookmark");
    require(star != nullptr, "The place drawer lost its bookmark button");
    auto& bookmark = *star;
    require(results.select(42) && window.focus_element(bookmark), "Cannot bookmark a selected place");
    require(window.elements().key({VK_RETURN, true}), "Bookmark did not handle Enter");
    paint();
    require(places[42].saved && results.selected() == 0 && bookmark.focused(), "Bookmark lost its selection or focus");
    require(window.elements().key({VK_RETURN, true}), "Cannot remove a bookmark");
    paint();
    require(!places[42].saved && results.selected() == 42 && bookmark.focused(), "Bookmark did not return to its place");
    press(L"Bookmark");
    press(L"Saved");
    require(results.items().count == 1 && results.select(0), "Could not select a saved result");
    press(L"Bookmark");
    require(results.items().count == 0 && find<TextBox>(root)->focused(), "Removing the last bookmark lost focus");
    press(L"Recent");
    require(results.items().count != 0, "Selected place was not remembered");
    press(L"Close results");
    require(!find<controls::List>(root), "Closed results still intercept map input");
    press(L"Add stop");
    press(L"Undo last stop");
    require(!map.has_stops() && !find<controls::Button>(root, L"Clear trip"), "Empty trip retained controls");
    press(L"Add stop");
    press(L"Clear trip");
    require(!map.has_stops() && map.focused(), "Clearing a trip lost map focus");
    const auto london = std::ranges::find(places, L"London", &atlas::Place::name);
    const auto paris = std::ranges::find(places, L"Paris", &atlas::Place::name);
    require(london != places.end() && paris != places.end(), "Missing city");
    map.locate(*london);
    map.add_stop(london->at);
    map.add_stop(paris->at);
    require(map.summary().starts_with(L"2 stops") && atlas::distance(london->at, paris->at) > 330 &&
            atlas::distance(london->at, paris->at) < 360, "Unexpected London to Paris distance");
    paint();
    require(window.focus_element(map), "Could not focus the map");
    require(window.elements().key({VK_BACK, true}) && map.summary() == L"1 stop", "Could not undo a stop");
    map.clear();
    map.streets = true;
    const auto center = map.viewport_bounds();
    const auto click = MAKELPARAM(std::lround((center.x + center.width / 2) * window.scale()),
                                std::lround((center.y + center.height / 2) * window.scale()));
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, click);
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, click);
    require(map.summary().starts_with(L"1 stop") && !window.pointer_captured(), "Map click did not leave one stop");
    map.clear();
    map.zoom(40);
    require(std::abs(map.view.level() - atlas::View::deepest) < 1e-6, "The deepest zoom is not the last level of tiles");
    paint();
    map.streets = false;
    map.fit();
    app.graphics().recreate();
    paint();
    require(window.elements().key({VK_HOME, true}) && map.view.zoom == 1, "Could not fit the world");
    paint();
    auto& search = *find<TextBox>(root);
    // The key preview can see the new text before the posted change notification.
    testing::reset_keyboard();
    require(window.focus_element(search), "Could not focus place search");
    THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, VK_RETURN, 1));
    search.set_text(L"51.5074, -0.1278");
    PostQuitMessage(0);
    require(app.run() == 0, "Place search did not finish");
    require(results.items().count == 1 && results.selected() == 0 && bookmark.enabled() &&
            atlas::distance(map.view.center, *pin) < 0.001, "A delayed edit cleared the selected pin");
    paint();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"trips", trips}, {"names", names}, {"countries", countries}, {"planning", planning}, {"navigation", navigation}, {"layers", layers}, {"tiles", tiles},
        {"shapes", shapes}, {"drawing", drawing}, {"offline", offline}, {"downloads", downloads}, {"routing", routing}, {"routes", routes}});
}
