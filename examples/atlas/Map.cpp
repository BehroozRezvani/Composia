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
    view.magnify({b.width / 2, b.height / 2}, 1);
    update();
}

void Map::refresh() { repaint_ = true; update(); }

void Map::fit() {
    view.zoom = 1;
    view.move({180, 180});
    update();
}

void Map::zoom(float factor) {
    view.magnify({view.size.width / 2, view.size.height / 2}, streets ? factor : std::min(factor, static_cast<float>(128 / view.zoom)));
    update();
}

void Map::locate(const Place& place) {
    marker_ = place.at;
    view.zoom = place.country.empty() ? 8.f : (streets ? 2048.f : 32.f);
    view.magnify({view.size.width / 2, view.size.height / 2}, 1);
    view.move(place.at);
    refresh();
}

void Map::add_stop(Point p) {
    if (p.x < 0 || p.x > 360 || p.y < 0 || p.y > 360) { return; }
    if (!route_.empty()) { length_ += distance(route_.back(), p); }
    route_.push_back(p);
    refresh();
}

void Map::pop() {
    if (route_.empty()) { return; }
    const auto end = route_.back();
    route_.pop_back();
    length_ = route_.size() < 2 ? 0 : length_ - distance(route_.back(), end);
    refresh();
}

void Map::clear() {
    route_.clear();
    length_ = 0;
    refresh();
}

std::wstring Map::summary() const {
    if (route_.size() == 1) { return L"1 stop   ·   0.0 km"; }
    if (!route_.empty()) { return std::format(L"{} stops   ·   {:.1f} km", route_.size(), length_); }
    return std::format(L"{:.5f}° {}   {:.5f}° {}", std::abs(latitude(view.center.y)), view.center.y <= 180 ? L"N" : L"S",
                       std::abs(view.center.x - 180), view.center.x >= 180 ? L"E" : L"W");
}

bool Map::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    if (e.kind == Kind::wheel) {
        const auto factor = std::exp2(e.wheelDelta / 2);
        view.magnify({e.position.x, e.position.y}, streets ? factor : std::min(factor, static_cast<float>(128 / view.zoom)));
        update();
        return true;
    }
    if (e.kind == Kind::down && e.button == PointerEvent::Button::left) {
        if (dismiss && dismiss()) { return true; }
        press_ = e.position;
        anchor_ = view.at({press_.x, press_.y});
        dragging_ = false;
        pressed_ = capture_pointer();
        return true;
    }
    if (!pressed_) { return false; }
    const auto p = e.position;
    if (e.kind == Kind::move) {
        if (std::hypot(p.x - press_.x, p.y - press_.y) >= 3) { dragging_ = true; }
        if (dragging_) {
            const auto under = view.at({p.x, p.y});
            view.move({view.center.x + anchor_.x - under.x, view.center.y + anchor_.y - under.y});
            update();
        }
        return true;
    }
    if (e.kind != Kind::up || e.button != PointerEvent::Button::left) { return false; }
    release_pointer();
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
    case VK_ADD: case VK_OEM_PLUS: zoom(2); return true;
    case VK_SUBTRACT: case VK_OEM_MINUS: zoom(0.5f); return true;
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
    auto pin = route_.empty() ? marker_.value_or(view.center) : route_.back();
    auto url = std::format(L"https://www.openstreetmap.org/?mlat={:.6f}&mlon={:.6f}#map=16/{:.6f}/{:.6f}",
        latitude(pin.y), pin.x - 180, latitude(pin.y), pin.x - 180);
    if (route_.size() >= 2) {
        const auto start = route_[route_.size() - 2];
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
    level_ = std::clamp(static_cast<int>(std::round(std::log2(width / 256))), 0, 16);
    // Keep the viewport within the decoded tile budget even on very large displays.
    while (level_ > 0 && (view.size.width * (1 << level_) / width + 2) *
           (view.size.height * (1 << level_) / width + 2) > 512) { --level_; }
    const LONG pixels = 256 << level_;
    const float level = static_cast<float>(pixels);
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
    if (pixels != labelWidth_) { place_names(level / 360); labelWidth_ = static_cast<LONG>(level); }
    const double ratio = width / pixels;
    const auto origin = view.screen({});
    const RECT visible{static_cast<LONG>(std::floor(-origin.x / ratio)), static_cast<LONG>(std::floor(-origin.y / ratio)),
        static_cast<LONG>(std::ceil((view.size.width - origin.x) / ratio)),
        static_cast<LONG>(std::ceil((view.size.height - origin.y) / ratio))};
    if (source) {
        std::vector<Tile> keys;
        const int count = 1 << level_;
        if (streets) {
            for (int y = std::max(0L, visible.top / 256); y < count && y * 256 < visible.bottom; ++y) {
                for (int x = std::max(0L, visible.left / 256); x < count && x * 256 < visible.right; ++x) {
                    keys.push_back({level_, x, y});
                }
            }
        }
        std::ranges::sort(keys, {}, [&](Tile key) {
            return std::hypot(key.x + 0.5 - view.center.x * count / 360,
                              key.y + 0.5 - view.center.y * count / 360);
        });
        // Overscan can already contain the local fallback. Only invalidate tiles
        // completed at this zoom, including notifications queued behind this paint.
        for (auto key : source->request(std::move(keys))) {
            if (key.z == level_) {
                tiles_->invalidate({256 * key.x, 256 * key.y, 256 * key.x + 256, 256 * key.y + 256});
            }
        }
    }
    tiles_->update(visible, [this](ScopedSurfaceDraw& d, const RECT& rect) { tile(d, rect); });
    brush_.Scale({static_cast<float>(ratio), static_cast<float>(ratio)});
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
    const auto accent = look.highContrast ? c.hotlight : look.dark ? 0xFFAD80u : 0xCA432Bu;
    const auto& dc = draw.context();
    dc->Clear(D2D1::ColorF(water));
    const float mapWidth = static_cast<float>(tiles_->size().cx);
    const float scale = mapWidth / 360;
    const layout::Point origin{static_cast<float>(-tile.left), static_cast<float>(-tile.top)};
    constexpr float w = 256, h = 256;
    const auto data = source && streets ? source->pixels({level_, tile.left / 256, tile.top / 256}) : nullptr;
    if (data) {
        wil::com_ptr<ID2D1Bitmap1> bitmap;
        const auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        THROW_IF_FAILED(dc->CreateBitmap({256, 256}, data->data(), 1024, &props, bitmap.put()));
        dc->DrawBitmap(bitmap.get(), {0, 0, w, h});
    } else {
        world.draw(*dc.get(), origin, scale, {w, h}, draw.solid_brush(land),
                   draw.solid_brush(water), draw.solid_brush(border));
    }
    const auto pixel = [&](Point p) {
        return D2D1_POINT_2F{static_cast<float>(p.x * mapWidth / 360 + origin.x),
                            static_cast<float>(p.y * mapWidth / 360 + origin.y)};
    };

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
        dc->DrawTextLayout({p.x - width / 2, p.y - (city ? 21 : 10)}, label.layout().get(), draw.solid_brush(ink));
    }
    if (marker_) {
        const auto p = pixel(*marker_);
        dc->DrawEllipse({p, 8, 8}, draw.solid_brush(0xFFFFFF), 6);
        dc->DrawEllipse({p, 8, 8}, draw.solid_brush(accent), 3);
    }
    for (std::size_t i = 0; i < route_.size(); ++i) {
        const auto p = pixel(route_[i]);
        if (i) {
            auto a = pixel(route_[i - 1]);
            if (std::abs(a.x - p.x) > mapWidth / 2) {
                const auto shift = a.x < p.x ? mapWidth : -mapWidth;
                dc->DrawLine(a, {p.x - shift, p.y}, draw.solid_brush(accent), 3);
                a.x += shift;
            }
            dc->DrawLine(a, p, draw.solid_brush(accent), 3);
        }
        dc->FillEllipse({p, 6, 6}, draw.solid_brush(accent));
        dc->FillEllipse({p, 3, 3}, draw.solid_brush(land));
    }
}
}
