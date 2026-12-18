#include "support/TestSupport.hpp"
#include "../examples/atlas/Atlas.hpp"
#include <atomic>
#include <cmath>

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
        if (auto* item = find<T>(*child, name)) { return item; }
    }
    return nullptr;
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
    require(window.elements().key({VK_BACK, true}) && map.summary().starts_with(L"1 stop"), "Could not undo a stop");
    map.clear();
    map.streets = true;
    const auto center = map.viewport_bounds();
    const auto click = MAKELPARAM(std::lround((center.x + center.width / 2) * window.scale()),
                                std::lround((center.y + center.height / 2) * window.scale()));
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, click);
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, click);
    require(map.summary().starts_with(L"1 stop") && !window.pointer_captured(), "Map click did not leave one stop");
    map.clear();
    map.zoom(1000000);
    require(map.view.scale() * 360 <= 16777216.01, "Map exceeded the maximum tile resolution");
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
    return testing::run(argc, argv, {{"navigation", navigation}, {"tiles", tiles}});
}
