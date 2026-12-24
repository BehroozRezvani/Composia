#include "Atlas.hpp"
#include <composia/Application.hpp>
#include <composia/TextLayout.hpp>
#include <cmath>
#include <format>
#include <shellapi.h>

using namespace composia;

namespace atlas {
Map::Map(Application& app)
    : world(app.graphics().d2d_factory().get()), layer(app.compositor().CreateContainerVisual()), app_(app),
      brush_(app.compositor().CreateSurfaceBrush()), cursor_(app.compositor().CreateSpriteVisual()) {
    set_focusable(true);
    observe_layout();
    ElementAccessibility a;
    a.name = L"Atlas map";
    a.helpText = L"Arrows pan, plus and minus zoom, Enter adds a stop at the center, Backspace removes it. Home fits the world.";
    a.value = ElementAccessibility::Value{};
    set_accessibility(std::move(a));
    brush_.Stretch(composition::CompositionStretch::None);
    brush_.HorizontalAlignmentRatio(0);
    brush_.VerticalAlignmentRatio(0);
    auto image = app.compositor().CreateSpriteVisual();
    image.Brush(brush_);
    image.RelativeSizeAdjustment({1, 1});
    layer.Clip(app.compositor().CreateInsetClip());
    layer.Children().InsertAtTop(image);
    cursor_.Size({7, 7});
    cursor_.RelativeOffsetAdjustment({0.5f, 0.5f, 0});
    cursor_.Offset({-3.5f, -3.5f, 0});
    layer.Children().InsertAtTop(cursor_);
}

void Map::update() {
    dirty_ = true;
    set_accessible_value(std::format(L"{}, {:.1f}×", summary(), view.zoom));
    if (changed) { changed(); }
    else { invalidate(); }
}

void Map::on_layout_updated() {
    const auto b = bounds();
    layer.Size({b.width, b.height});
    layer.Offset({b.x, b.y, 0});
    view.size = {b.width, b.height};
    if (const auto covered = std::exchange(covered_, std::nullopt)) { show_trip(*covered); }
    // A new size keeps the level and shows more or less of the map. The world still fills the window.
    if (streets && view.zoom > 1) { view.step({b.width / 2, b.height / 2}, 0); }
    else { view.magnify({b.width / 2, b.height / 2}, 1); }
    update();
}

void Map::refresh() { repaint_ = true; update(); }

void Map::fit() {
    view.zoom = 1;
    view.move({180, 180});
    update();
}

void Map::zoom(int levels, std::optional<Point> anchor) {
    const auto at = anchor.value_or(Point{view.size.width / 2, view.size.height / 2});
    if (streets) { view.step(at, levels); }
    else { view.magnify(at, std::min(std::exp2(levels), simpleZoom / view.zoom)); }
    update();
}

void Map::center(Point p) {
    view.move(p);
    update();
}

void Map::mark(std::optional<Point> p) {
    marker_ = p;
    refresh();
}

void Map::locate(const Place& place) {
    marker_ = place.at;
    // A country, a city, or the streets around a pasted position.
    view.zoom = place.country.empty() ? 8 : !streets ? 32 : place.rank == 11 ? 16384 : 2048;
    if (streets) { view.step({view.size.width / 2, view.size.height / 2}, 0); }
    else { view.magnify({view.size.width / 2, view.size.height / 2}, 1); }
    view.move(place.at);
    refresh();
}

void Map::edit(const std::function<void(Trip&)>& change) {
    wantsStart = false;
    change(trip_);
    route_ = {};
    length_ = trip_.length();
    refresh();
    if (tripChanged) { tripChanged(); }
}

void Map::set_trip(Trip trip) { edit([&](Trip& mine) { mine = std::move(trip); }); }

void Map::show_trip(float covered) {
    const auto& stops = trip_.stops();
    if (stops.empty()) { return; }
    if (view.size.width <= 0) { covered_ = covered; return; }   // The first layout comes back here.
    const auto [west, east] = std::ranges::minmax(stops, {}, [](const Stop& s) { return s.at.x; });
    const auto [north, south] = std::ranges::minmax(stops, {}, [](const Stop& s) { return s.at.y; });
    show({west.at.x, north.at.y}, {east.at.x, south.at.y}, covered, 80);
}

void Map::show(Point low, Point high, float covered, float edge) {
    if (view.size.width - covered < 4 * edge) { covered = 0; }
    view.zoom = 1;
    const auto fits = [&](float room, double extent) { return (room - 2 * edge) / (std::max(extent, 1e-6) * view.scale()); };
    view.zoom = std::min({fits(view.size.width - covered, high.x - low.x), fits(view.size.height, high.y - low.y), streets ? 32768. : 32.});
    if (streets) { view.step({view.size.width / 2, view.size.height / 2}, -1); }   // The whole level that still fits it.
    else { view.magnify({view.size.width / 2, view.size.height / 2}, 1); }
    view.move({(low.x + high.x) / 2 - covered / 2 / view.scale(), (low.y + high.y) / 2});
    refresh();
}

const Place* Map::near_place(Point p) const {
    const Place* nearest{};
    double best = 9 / view.scale();   // Nine DIPs.
    for (const auto& place : world.places) {
        if (place.country.empty() || (!place.visible && !place.saved)) { continue; }
        if (const auto away = std::hypot(place.at.x - p.x, place.at.y - p.y); away < best) { best = away; nearest = &place; }
    }
    return nearest;
}

void Map::add_stop(Point p) {
    if (p.x < 0 || p.x > 360 || p.y < 0 || p.y > 360) { return; }
    const auto* place = near_place(p);
    trip_.add(place ? Stop{place->at, place->name} : Stop{p, {}});
    if (std::exchange(wantsStart, false) && trip_.stops().size() == 2) { trip_.move(1, 0); }
    length_ = trip_.length();
    damage(trip_.stops().size() - 1);
    update();
    if (tripChanged) { tripChanged(); }
}

// Repaints just the tiles that a stop and the lines to its neighbors cross.
void Map::damage(std::size_t stop) {
    if (!tiles_ || repaint_) { return; }
    const auto& route = trip_.stops();
    double left = 360, top = 360, right{}, bottom{};
    for (auto i = stop ? stop - 1 : 0; i <= std::min(stop + 1, route.size() - 1); ++i) {
        // A line over the date line touches both edges.
        const bool around = i > (stop ? stop - 1 : 0) && std::abs(route[i].at.x - route[i - 1].at.x) > 180;
        left = around ? 0 : std::min(left, route[i].at.x);
        right = around ? 360 : std::max(right, route[i].at.x);
        top = std::min(top, route[i].at.y);
        bottom = std::max(bottom, route[i].at.y);
    }
    // On the surface, which can be a part of the world.
    const double scale = 256. * (1 << level_) / 360, width = tiles_->size().cx;
    const auto across = [&](double at, int base, int by) { return static_cast<LONG>(std::clamp(at * scale - 256. * base + by, 0., width)); };
    const int beside = streets ? 12 : 90;   // The built-in map's names make room for the pin.
    tiles_->invalidate({across(left, base_.x, -beside), across(top, base_.y, -32), across(right, base_.x, beside), across(bottom, base_.y, 28)});
}

void Map::set_route(Route route) {
    route_ = std::move(route);
    length_ = has_route() ? route_.kilometers() : trip_.length();
    refresh();
}

// Back to the straight line for one part.
void Map::drop_route(std::size_t leg) {
    if (leg >= route_.legs.size() || route_.legs[leg].line.empty()) { return; }
    route_.legs[leg] = {};
    repaint_ = true;
}

void Map::look(Point p) {
    marker_ = p;
    if (streets && view.level() < 17) { view.step({view.size.width / 2, view.size.height / 2}, 17 - static_cast<int>(std::lround(view.level()))); }
    view.move(p);
    refresh();
}

void Map::drag_stop(std::size_t stop, Point to) {
    drop_route(stop);
    if (stop) { drop_route(stop - 1); }
    damage(stop);
    trip_.place(stop, to);
    damage(stop);
    length_ = trip_.length();
    update();
}

void Map::pop() {
    if (!trip_.empty()) { edit([](Trip& trip) { trip.remove(trip.stops().size() - 1); }); }
}

void Map::clear() {
    if (!trip_.empty()) { edit([](Trip& trip) { trip.clear(); }); }
}

std::optional<std::size_t> Map::stop_at(layout::Point p) const {
    for (std::size_t i = trip_.stops().size(); i-- > 0;) {
        const auto at = view.screen(trip_.stops()[i].at);
        const double up = is_end(i) ? std::clamp(at.y - p.y, 0., double{pinHeight}) : 0;   // Anywhere on the pin.
        if (std::hypot(at.x - p.x, at.y - up - p.y) <= 10) { return i; }
    }
    return {};
}

std::optional<Cursor> Map::cursor_at(layout::Point p) const {
    return held_ ? Cursor::resize_all : stop_at(p) ? Cursor::hand : dragging_ && pressed_ ? Cursor::resize_all : Cursor::arrow;
}

bool Map::on_context_menu(const ContextMenuEvent& e) {
    if (!menu) { return false; }
    const auto at = e.keyboard ? layout::Point{view.size.width / 2, view.size.height / 2} : e.position;
    menu({at, e.keyboard}, view.at({at.x, at.y}));
    return true;
}

std::wstring Map::summary() const {
    if (trip_.stops().size() == 1) { return L"1 stop"; }
    if (trip_.empty() && !closer.empty() && !streets && view.zoom >= simpleZoom * .99) { return closer; }
    if (has_route()) { return std::format(L"{}   ·   {}", distance_text(length_), time_text(route_.seconds())); }
    if (!trip_.empty()) { return std::format(L"{} stops   ·   {}", trip_.stops().size(), distance_text(length_)); }
    return std::format(L"{:.5f}° {}   {:.5f}° {}", std::abs(latitude(view.center.y)), view.center.y <= 180 ? L"N" : L"S",
                       std::abs(view.center.x - 180), view.center.x >= 180 ? L"E" : L"W");
}

bool Map::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    if (e.kind == Kind::wheel) {
        // A notch is a level. A touchpad rolls in small parts, which add up to one.
        rolled_ += std::abs(e.wheelDelta) >= 1 ? e.wheelDelta : e.wheelDelta / 2;
        const auto levels = static_cast<int>(rolled_);
        rolled_ -= static_cast<float>(levels);
        if (levels) { zoom(levels, Point{e.position.x, e.position.y}); }
        return true;
    }
    if (e.kind == Kind::down && e.button == PointerEvent::Button::left) {
        if (dismiss && dismiss()) { return true; }
        press_ = e.position;
        anchor_ = view.at({press_.x, press_.y});
        dragging_ = false;
        pressed_ = capture_pointer();
        if (pressed_) { held_ = stop_at(e.position); }
        if (held_) {
            const auto at = view.screen(trip_.stops()[*held_].at);
            grip_ = {at.x - press_.x, at.y - press_.y};
        }
        return true;
    }
    if (!pressed_) { return false; }
    const auto p = e.position;
    if (e.kind == Kind::move) {
        if (std::hypot(p.x - press_.x, p.y - press_.y) >= 3) { dragging_ = true; }
        if (dragging_ && held_) {
            const auto to = view.at({p.x + grip_.x, p.y + grip_.y});
            drag_stop(*held_, {std::clamp(to.x, 0., 360.), std::clamp(to.y, 0., 360.)});
        } else if (dragging_) {
            const auto under = view.at({p.x, p.y});
            view.move({view.center.x + anchor_.x - under.x, view.center.y + anchor_.y - under.y});
            update();
        }
        return true;
    }
    if (e.kind != Kind::up || e.button != PointerEvent::Button::left) { return false; }
    const auto stop = std::exchange(held_, std::nullopt);
    pressed_ = false;
    release_pointer();
    if (stop) {
        // Let go over a city, a stop takes its place and name.
        if (const auto* place = dragging_ ? near_place(trip_.stops()[*stop].at) : nullptr) {
            const Stop named{place->at, place->name};
            edit([&](Trip& trip) {
                trip.remove(*stop);
                trip.add(named);
                trip.move(trip.stops().size() - 1, *stop);
            });
        } else if (dragging_ && tripChanged) { tripChanged(); }
        return true;
    }
    if (!dragging_ && std::hypot(p.x - press_.x, p.y - press_.y) < 3) { add_stop(anchor_); }
    return true;
}

bool Map::on_key(const KeyEvent& e) {
    if (!e.down || e.alt || e.control) { return false; }
    const auto step = (e.shift ? 160. : 40.) / view.scale();
    auto p = view.center;
    switch (e.key) {
    case VK_LEFT: p.x -= step; break;
    case VK_RIGHT: p.x += step; break;
    case VK_UP: p.y -= step; break;
    case VK_DOWN: p.y += step; break;
    case VK_ADD: case VK_OEM_PLUS: zoom(1); return true;
    case VK_SUBTRACT: case VK_OEM_MINUS: zoom(-1); return true;
    case VK_HOME: fit(); return true;
    case VK_RETURN: if (!(e.keyData & (1L << 30))) { add_stop(p); } return true;
    case VK_BACK: pop(); return true;
    default: return false;
    }
    view.move(p);
    update();
    return true;
}

void Map::directions() const {
    const auto& route = trip_.stops();
    auto pin = route.empty() ? marker_.value_or(view.center) : route.back().at;
    auto url = std::format(L"https://www.openstreetmap.org/?mlat={:.6f}&mlon={:.6f}#map=16/{:.6f}/{:.6f}",
        latitude(pin.y), pin.x - 180, latitude(pin.y), pin.x - 180);
    if (route.size() >= 2) {
        const auto start = route[route.size() - 2].at;
        url = std::format(L"https://www.openstreetmap.org/directions?route={:.6f}%2C{:.6f}%3B{:.6f}%2C{:.6f}",
            latitude(start.y), start.x - 180, latitude(pin.y), pin.x - 180);
    }
    ShellExecuteW(host_window()->hwnd(), L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Map::arrived() {
    if (!source || !tiles_ || !streets) { return; }
    dirty_ = true;
    // Only the map changed. Leave the retained surface above it untouched.
    if (auto* host = host_window(); host && !IsIconic(host->hwnd())) {
        app_.render([this] { render(); });
    }
}

// Zoom the brush continuously and change the raster resolution only at powers of two.
// Panning within a level keeps the overlapping tiles.
void Map::render() {
    cursor_.IsVisible(focus_visible());
    if (!dirty_ && generation_ == app_.graphics().generation()) { return; }
    if (view.size.width <= 0 || view.size.height <= 0) {
        if (source) { source->request({}); }
        return;
    }
    const auto width = view.scale() * 360;
    const int before = std::exchange(level_, std::clamp(static_cast<int>(std::round(std::log2(width / 256))), 0, View::deepest));
    // Keep the viewport within the decoded tile budget even on very large displays.
    while (level_ > 0 && (view.size.width * (1 << level_) / width + 2) *
           (view.size.height * (1 << level_) / width + 2) > 512) { --level_; }
    const int count = 1 << level_, side = std::min(count, windowTiles);
    const LONG pixels = 256 * side;
    const double ratio = width / (256. * count);
    const auto corner = view.screen({});   // Of the world.
    // The world's tiles in view, then where the surface has to be to hold them.
    const auto first = [&](double at) { return static_cast<int>(std::floor(-at / ratio / 256)); };
    const auto last = [&](double at, float extent) { return static_cast<int>(std::floor((extent - at) / ratio / 256)); };
    const Tile low{level_, first(corner.x), first(corner.y)}, high{level_, last(corner.x, view.size.width), last(corner.y, view.size.height)};
    const auto holds = [&](int base, int from, int to) { return (base == 0 || from > base) && (base + side == count || to < base + side - 1); };
    if (before != level_ || !holds(base_.x, low.x, high.x) || !holds(base_.y, low.y, high.y)) {
        const auto around = [&](int from, int to) { return std::clamp((from + to - side) / 2, 0, count - side); };
        base_ = {level_, around(low.x, high.x), around(low.y, high.y)};
        repaint_ = true;
    }
    // Recreate at the current zoom. A resized virtual surface can revert to its
    // original extent when Composition replaces the rendering device.
    if (!tiles_ || generation_ != app_.graphics().generation()) {
        tiles_.emplace(app_.graphics(), SIZE{pixels, pixels}, 256, 1024);
        brush_.Surface(tiles_->surface());
    } else if (tiles_->size().cx != pixels) { tiles_->resize({pixels, pixels}); }
    else if (repaint_) { tiles_->clear(); }
    if (!cursor_.Brush() || repaint_) {
        const auto& look = app_.appearance();
        const auto rgb = look.highContrast ? look.colors.highlight : 0xFF7030u;
        cursor_.Brush(app_.compositor().CreateColorBrush({255, GetBValue(rgb), GetGValue(rgb), GetRValue(rgb)}));
    }
    if (level_ != labelLevel_) { place_names(256.f * static_cast<float>(count) / 360); labelLevel_ = level_; }
    const bool whole = std::abs(ratio - 1) < 1e-4;
    Point origin{corner.x + 256. * base_.x * ratio, corner.y + 256. * base_.y * ratio};
    // At a whole level each map pixel gets one of its own on the screen, and names stay sharp.
    if (whole) {
        const double dots = host_window()->scale();
        origin = {std::round(origin.x * dots) / dots, std::round(origin.y * dots) / dots};
    }
    const RECT visible{static_cast<LONG>(std::floor(-origin.x / ratio)), static_cast<LONG>(std::floor(-origin.y / ratio)),
        static_cast<LONG>(std::ceil((view.size.width - origin.x) / ratio)),
        static_cast<LONG>(std::ceil((view.size.height - origin.y) / ratio))};
    if (source) {
        std::vector<Tile> keys;
        if (streets) {
            for (int y = std::max(0, low.y); y <= std::min(high.y, count - 1); ++y) {
                for (int x = std::max(0, low.x); x <= std::min(high.x, count - 1); ++x) { keys.push_back({level_, x, y}); }
            }
        }
        std::ranges::sort(keys, {}, [&](Tile key) {
            return std::hypot(key.x + 0.5 - view.center.x * count / 360,
                              key.y + 0.5 - view.center.y * count / 360);
        });
        // Overscan can already contain the local fallback. Only invalidate tiles
        // completed at this zoom, including notifications queued behind this paint.
        for (auto key : source->request(std::move(keys))) {
            if (key.z == level_ && key.x >= base_.x && key.y >= base_.y && key.x < base_.x + side && key.y < base_.y + side) {
                const LONG x = 256 * (key.x - base_.x), y = 256 * (key.y - base_.y);
                tiles_->invalidate({x, y, x + 256, y + 256});
            }
        }
    }
    tiles_->update(visible, [this](ScopedSurfaceDraw& d, const RECT& rect) { tile(d, rect); });
    const auto drawn = whole ? 1.f : static_cast<float>(ratio);
    brush_.Scale({drawn, drawn});
    brush_.Offset({static_cast<float>(origin.x), static_cast<float>(origin.y)});
    generation_ = app_.graphics().generation();
    dirty_ = repaint_ = false;
}

// Place names in DIPs once per zoom level. A label crossing a tile edge must
// win the same space on both tiles, regardless of which tile was painted first.
void Map::place_names(float scale) {
    std::vector<D2D1_RECT_F> occupied;
    for (auto& place : world.places) { place.visible = false; }
    for (unsigned rank = 0; rank <= 10; ++rank) {
        for (auto& place : world.places) {
            const bool city = !place.country.empty();
            if (place.rank != rank || scale < std::exp2(rank / 2.f) * (city ? 6.f : 1.f)) { continue; }
            const auto x = static_cast<float>(place.at.x * scale);
            const auto y = static_cast<float>(place.at.y * scale) - (city ? 11 : 0);
            const auto half = (city ? 4.f : 4.5f) * place.name.size() + 6;
            if (x < half || x + half > scale * 360) { continue; }
            const D2D1_RECT_F box{x - half, y - 11, x + half, y + 11};
            if (std::ranges::any_of(occupied, [&](const auto& b) {
                return box.left < b.right && b.left < box.right && box.top < b.bottom && b.top < box.bottom;
            })) { continue; }
            place.visible = true;
            occupied.push_back(box);
        }
    }
}

void Map::tile(ScopedSurfaceDraw& draw, const RECT& tile) {
    const auto& look = app_.appearance();
    const auto& c = look.colors;
    const auto water = look.highContrast ? c.window : look.dark ? 0x152D3Bu : 0xCFE6EDu;
    const auto land = look.highContrast ? c.buttonFace : look.dark ? 0x395349u : 0xF6F4E5u;
    const auto border = look.highContrast ? c.windowText : look.dark ? 0x93A99Au : 0x819B8Du;
    const auto ink = look.highContrast ? c.windowText : look.dark ? 0xFFFAEBu : 0x203E45u;
    const auto& dc = draw.context();
    dc->Clear(D2D1::ColorF(water));
    constexpr float w = 256, h = 256;
    const Tile key{level_, base_.x + tile.left / 256, base_.y + tile.top / 256};
    const double mapWidth = 256. * (1 << level_);
    const auto near_tile = [&](Point p) { return Point{p.x * mapWidth / 360 - 256. * key.x, p.y * mapWidth / 360 - 256. * key.y}; };
    const auto dot = [](Point p) { return D2D1_POINT_2F{static_cast<float>(p.x), static_cast<float>(p.y)}; };
    const auto pixel = [&](Point p) { return dot(near_tile(p)); };
    const auto image = [&](Tile wanted) { return source && streets ? source->pixels(wanted) : nullptr; };
    // Until a tile arrives, the piece of a coarser one stands in for it, or the four closer ones.
    struct Part { std::shared_ptr<const Tiles::Bytes> image; D2D1_RECT_F to, from; };
    std::vector<Part> parts;
    constexpr D2D1_RECT_F full{0, 0, w, h};
    if (auto own = image(key)) { parts.push_back({std::move(own), full, full}); }
    for (int up = 1; parts.empty() && up <= std::min(key.z, 6); ++up) {
        auto coarse = image({key.z - up, key.x >> up, key.y >> up});
        if (!coarse) { continue; }
        const float size = w / static_cast<float>(1 << up);
        const float x = size * static_cast<float>(key.x & ((1 << up) - 1)), y = size * static_cast<float>(key.y & ((1 << up) - 1));
        parts.push_back({std::move(coarse), full, {x, y, x + size, y + size}});
    }
    if (parts.empty() && key.z < View::deepest) {
        for (int i = 0; i < 4; ++i) {
            const float x = static_cast<float>(i % 2) * w / 2, y = static_cast<float>(i / 2) * h / 2;
            if (auto closer = image({key.z + 1, 2 * key.x + i % 2, 2 * key.y + i / 2})) { parts.push_back({std::move(closer), {x, y, x + w / 2, y + h / 2}, full}); }
        }
        if (parts.size() < 4) { parts.clear(); }
    }
    const bool data = !parts.empty();
    // The street pictures are light in either theme.
    const bool dark = look.dark && !(data && pale);
    const auto accent = look.highContrast ? c.hotlight : dark ? 0xFFAD80u : 0xCA432Bu;
    const auto rim = look.highContrast ? c.window : dark ? 0x1C2226u : 0xFFFFFFu;   // Keeps it apart from the map.
    if (data) {
        const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        for (const auto& [picture, to, from] : parts) {
            wil::com_ptr<ID2D1Bitmap1> bitmap;
            THROW_IF_FAILED(dc->CreateBitmap({256, 256}, picture->data(), 1024, &props, bitmap.put()));
            dc->DrawBitmap(bitmap.get(), to, 1, D2D1_INTERPOLATION_MODE_LINEAR, from);
        }
    } else if (level_ <= 14) {
        world.draw(*dc.get(), {-256.f * static_cast<float>(key.x), -256.f * static_cast<float>(key.y)}, static_cast<float>(mapWidth / 360),
                   {w, h}, draw.solid_brush(land), draw.solid_brush(water), draw.solid_brush(border));
    } else if (world.land({(key.x + .5) * 256 * 360 / mapWidth, (key.y + .5) * 256 * 360 / mapWidth})) {
        // The outlines are far coarser than a tile here, and floats would misplace them.
        dc->Clear(D2D1::ColorF(land));
    }

    const auto& route = trip_.stops();
    const auto on = [&](const Stop& stop, Point p) { return std::hypot(stop.at.x - p.x, stop.at.y - p.y) * mapWidth / 360 < 3; };
    for (const auto& place : world.places) {
        const auto p = pixel(place.at);
        if (p.x < -220 || p.y < -30 || p.x > w + 220 || p.y > h + 30) { continue; }
        const bool city = !place.country.empty();
        if (place.saved) { dc->FillEllipse({p, 5, 5}, draw.solid_brush(accent)); }
        if (data || !place.visible) { continue; }
        if (city) { dc->FillEllipse({p, 2, 2}, draw.solid_brush(ink)); }
        TextLayout label(draw.text_factory().get(), place.name, city ? 12.f : 14.f,
                         city ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD);
        label.resize(420, 28);
        const auto width = label.metrics().width;
        // A name stands over its city, but under it where the pin is.
        const bool pinned = city && !route.empty() && is_end(route.size() - 1) && on(route.back(), place.at);
        dc->DrawTextLayout({p.x - width / 2, p.y + (pinned ? 3 : city ? -21 : -10)}, label.layout().get(), draw.solid_brush(ink));
    }
    if (marker_ && std::ranges::none_of(route, [&](const Stop& stop) { return on(stop, *marker_); })) {
        const auto p = pixel(*marker_);
        dc->DrawEllipse({p, 8, 8}, draw.solid_brush(0xFFFFFF), 6);
        dc->DrawEllipse({p, 8, 8}, draw.solid_brush(accent), 3);
    }
    // Close in, the next stop can be a hundred million pixels away. Draw only the part near the tile.
    const auto leg = [&](Point a, Point b, float thick = 3) {
        double from{}, to{1};
        for (const auto axis : {&Point::x, &Point::y}) {
            const double by = b.*axis - a.*axis;
            if (std::abs(by) < 1e-9) { if (a.*axis < -8 || a.*axis > w + 8) { return; } continue; }
            const double enter = (-8 - a.*axis) / by, leave = (w + 8 - a.*axis) / by;
            from = std::max(from, std::min(enter, leave));
            to = std::min(to, std::max(enter, leave));
        }
        if (from >= to) { return; }
        const auto along = [&](double t) { return dot({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}); };
        dc->DrawLine(along(from), along(to), draw.solid_brush(accent), thick);
    };
    // The way along the streets, as the runs of its points that come near the tile.
    wil::com_ptr<ID2D1PathGeometry> way;
    wil::com_ptr<ID2D1GeometrySink> sink;
    const auto follow = [&](const std::vector<Point>& line) {
        bool open{};
        Point before = near_tile(line.front());
        for (std::size_t i = 1; i < line.size(); ++i) {
            const auto next = near_tile(line[i]);
            const bool passes = std::max(before.x, next.x) > -12 && std::min(before.x, next.x) < w + 12 && std::max(before.y, next.y) > -12 && std::min(before.y, next.y) < h + 12;
            if (passes && !way) {
                wil::com_ptr<ID2D1Factory> factory;
                dc->GetFactory(factory.put());
                THROW_IF_FAILED(factory->CreatePathGeometry(way.put()));
                THROW_IF_FAILED(way->Open(sink.put()));
            }
            if (passes && !open) { sink->BeginFigure(dot(before), D2D1_FIGURE_BEGIN_HOLLOW); }
            if (passes) { sink->AddLine(dot(next)); }
            if (!passes && open) { sink->EndFigure(D2D1_FIGURE_END_OPEN); }
            open = passes;
            before = next;
        }
        if (open) { sink->EndFigure(D2D1_FIGURE_END_OPEN); }
    };
    for (std::size_t i = 0; i < route.size(); ++i) {
        if (i && i <= route_.legs.size() && !route_.legs[i - 1].line.empty()) {
            const auto& line = route_.legs[i - 1].line;
            follow(line);
            // From the stop to the street, and at the end from there.
            leg(near_tile(route[i - 1].at), near_tile(line.front()), 1.5f);
            leg(near_tile(line.back()), near_tile(route[i].at), 1.5f);
        } else if (i) {
            auto a = near_tile(route[i - 1].at);
            const auto b = near_tile(route[i].at);
            if (std::abs(a.x - b.x) > mapWidth / 2) {
                const auto shift = a.x < b.x ? mapWidth : -mapWidth;
                leg(a, {b.x - shift, b.y});
                a.x += shift;
            }
            leg(a, b);
        }
    }
    if (way) {
        THROW_IF_FAILED(sink->Close());
        wil::com_ptr<ID2D1Factory> factory;
        dc->GetFactory(factory.put());
        wil::com_ptr<ID2D1StrokeStyle> round;
        THROW_IF_FAILED(factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, round.put()));
        dc->DrawGeometry(way.get(), draw.solid_brush(rim), 8, round.get());
        dc->DrawGeometry(way.get(), draw.solid_brush(accent), 5, round.get());
    }
    // A disc where the trip starts, a pin where it ends and rings between them. The shapes differ,
    // so they do not need their colors.
    for (std::size_t i = 0; i < route.size(); ++i) {
        const auto p = pixel(route[i].at);
        if (p.x < -12 || p.y < -12 || p.x > w + 12 || p.y > h + pinHeight + 12) { continue; }
        if (is_end(i)) {
            // The sides touch the head, so there is no corner where they meet it.
            constexpr float r = 9, low = r * r / pinHeight;
            const float side = std::sqrt(r * r - low * low), y = p.y - pinHeight;
            wil::com_ptr<ID2D1Factory> factory;
            dc->GetFactory(factory.put());
            wil::com_ptr<ID2D1PathGeometry> pin;
            wil::com_ptr<ID2D1GeometrySink> outline;
            THROW_IF_FAILED(factory->CreatePathGeometry(pin.put()));
            THROW_IF_FAILED(pin->Open(outline.put()));
            outline->BeginFigure(p, D2D1_FIGURE_BEGIN_FILLED);
            outline->AddLine({p.x - side, y + low});
            outline->AddArc({{p.x + side, y + low}, {r, r}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE});
            outline->EndFigure(D2D1_FIGURE_END_CLOSED);
            THROW_IF_FAILED(outline->Close());
            dc->DrawGeometry(pin.get(), draw.solid_brush(rim), 3);
            dc->FillGeometry(pin.get(), draw.solid_brush(accent));
            dc->FillEllipse({{p.x, y}, 3.5f, 3.5f}, draw.solid_brush(rim));
        } else if (i == 0) {
            dc->FillEllipse({p, 9, 9}, draw.solid_brush(rim));
            dc->FillEllipse({p, 7.5f, 7.5f}, draw.solid_brush(look.highContrast ? accent : dark ? 0x7FD8A0u : 0x1B7A45u));
            dc->FillEllipse({p, 2.5f, 2.5f}, draw.solid_brush(rim));
        } else {
            dc->FillEllipse({p, 7, 7}, draw.solid_brush(accent));
            dc->FillEllipse({p, 4, 4}, draw.solid_brush(rim));
        }
    }
}
}
