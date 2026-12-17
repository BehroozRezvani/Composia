#include "support/TestSupport.hpp"
#include "../examples/atlas/Atlas.hpp"
#include <cmath>

using namespace composia;
using testing::require;

namespace {
int navigation(const testing::Options& options) {
    atlas::View view{{800, 400}};
    const atlas::Point cursor{640, 120};
    const auto original = view.at(cursor);
    view.magnify(cursor, 2);
    const auto zoomed = view.screen(original);
    require(std::abs(zoomed.x - cursor.x) < 0.01 && std::abs(zoomed.y - cursor.y) < 0.01,
            "Zoom moved the place under the pointer");
    view.move({1000, -1000});
    require(std::abs(view.center.x - 270) < 0.001 && std::abs(view.center.y - 45) < 0.001, "Pan left the map");
    require(std::abs(atlas::distance({359, 90}, {1, 90}) - 222.39) < 0.1, "Long way around the date line");

    Application app{options.warp};
    atlas::Atlas window{app};
    window.show(SW_SHOWNOACTIVATE);
    auto& root = window.elements().root();
    auto& map = dynamic_cast<atlas::Map&>(*root.children().back());
    const auto paint = [&] {
        window.invalidate();
        UpdateWindow(window.hwnd());
        window.rethrow_callback_error();
        app.commit();
    };
    paint();
    const auto& places = map.world.places;
    require(places.size() == 1493, "Incomplete Natural Earth data");
    const auto& rail = root.children().front()->children();
    auto& results = dynamic_cast<controls::List&>(*rail[2]);
    auto& bookmark = *rail[3]->children().front();
    require(results.select(42) && window.focus_element(bookmark), "Cannot bookmark a selected place");
    require(window.elements().key({VK_RETURN, true}), "Bookmark did not handle Enter");
    paint();
    require(places[42].saved && results.selected() == 0 && bookmark.focused(), "Bookmark lost its selection or focus");
    require(window.elements().key({VK_RETURN, true}), "Cannot remove a bookmark");
    paint();
    require(!places[42].saved && results.selected() == 42 && bookmark.focused(), "Bookmark did not return to its place");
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
    app.graphics().recreate();
    paint();
    require(window.elements().key({VK_HOME, true}) && map.view.zoom == 1, "Could not fit the world");
    paint();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"navigation", navigation}});
}
