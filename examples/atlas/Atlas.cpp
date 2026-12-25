#include "Atlas.hpp"
#include "Files.hpp"
#include <composia/Accessible.hpp>
#include <composia/Application.hpp>
#include <composia/Panel.hpp>
#include <composia/TextLayout.hpp>
#include <winrt/Windows.Foundation.h>
#include <cmath>
#include <format>
#include <shellapi.h>
#include <shobjidl_core.h>

using namespace composia;
namespace ui = composia::controls;
using Kind = ElementLayout::Kind;

namespace atlas {
namespace {
using ui::StyleTokens;
void place(Element& element, float x, float y, float width, float height) {
    element.set_preferred_size({std::max(0.f, width), std::max(0.f, height)});
    element.set_offset({x, y});
}

StyleTokens palette(const Appearance& look) {
    auto t = StyleTokens::from(look);
    if (!look.highContrast) {
        t.background = look.dark ? 0x25292E : 0xFFFFFF;
        t.foreground = look.dark ? 0xF3F5F7 : 0x25333B;
        t.accent = look.dark ? 0x79E2DA : 0x006B73;
        t.accentForeground = look.dark ? 0x103432 : 0xFFFFFF;
        t.hover = look.dark ? 0x373F46 : 0xE8F2F3;
        t.border = look.dark ? 0x485058 : 0xDCE3E6;
    }
    return t;
}

void text(ScopedSurfaceDraw& d, std::wstring_view value, float size, unsigned color,
          float x, float y, float width, float height, bool center = false, bool icon = false, bool wrap = false) {
    if (width <= 0 || height <= 0 || value.empty()) { return; }
    TextLayout label(d.text_factory().get(), value, size, icon ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_SEMI_BOLD,
                     icon ? L"Segoe MDL2 Assets" : L"Segoe UI");
    label.resize(width, height);
    THROW_IF_FAILED(label.layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
    THROW_IF_FAILED(label.layout()->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP));
    if (center) { THROW_IF_FAILED(label.layout()->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER)); }
    auto* brush = d.solid_brush(color);
    d.context()->PushAxisAlignedClip({x, y, x + width, y + height}, D2D1_ANTIALIAS_MODE_ALIASED);
    d.context()->DrawTextLayout({x, y}, label.layout().get(), brush);
    d.context()->PopAxisAlignedClip();
}

// The transparent window surface carries only the controls. The map behind it
// can pan without repainting the controls or moving their hit targets.
void card(ScopedSurfaceDraw& d, layout::Rect b, float radius, const StyleTokens& t) {
    D2D1_ROUNDED_RECT box{{4, 3, b.width - 4, b.height - 5}, radius, radius};
    auto shadow = box;
    shadow.rect.top += 2;
    shadow.rect.bottom += 2;
    auto* dc = d.context().get();
    dc->DrawRoundedRectangle(shadow, d.solid_brush(0x102932, .09f), 6);
    dc->DrawRoundedRectangle(shadow, d.solid_brush(0x102932, .15f), 3);
    dc->FillRoundedRectangle(box, d.solid_brush(t.background));
    dc->DrawRoundedRectangle(box, d.solid_brush(t.border));
}

// A card, or a plain area without a radius, that places its children by hand.
std::shared_ptr<Panel> surface(Application& app, float radius, std::function<void(ScopedSurfaceDraw&, Size, const StyleTokens&)> draw = {}) {
    return std::make_shared<Panel>([&app, radius, draw = std::move(draw)](ScopedSurfaceDraw& d, Size size) {
        const auto t = palette(app.appearance());
        if (radius) { card(d, {0, 0, size.width, size.height}, radius, t); }
        else { d.context()->FillRectangle({0, 0, size.width, size.height}, d.solid_brush(t.background)); }
        if (draw) { draw(d, size, t); }
    }, ElementLayout{Kind::canvas});
}

// One row of a menu, with a check mark for the choice in effect.
void menu_row(ScopedSurfaceDraw& d, std::size_t, std::wstring_view name, Size size, ui::State s, const StyleTokens& t) {
    const bool lit = s.selected || s.hovered;
    const auto ink = lit && t.hover == t.background ? t.accentForeground : t.foreground;
    const D2D1_ROUNDED_RECT row{{4, 2, size.width - 4, size.height - 2}, 7, 7};
    if (lit) { d.context()->FillRoundedRectangle(row, d.solid_brush(t.hover == t.background ? t.accent : t.hover)); }
    if (s.checked) { text(d, L"\uE73E", 13, ink, size.width - 36, 0, 22, size.height, true, true); }
    text(d, name, 14, ink, 16, 0, size.width - 52, size.height);
}

constexpr float turnRoom = 74;   // For the distance after a turn.

std::wstring size_text(std::uint64_t bytes) { return bytes < 950'000 ? std::format(L"{} KB", (bytes + 999) / 1000) : std::format(L"{:.1f} MB", static_cast<double>(bytes) / 1e6); }

enum class Face { icon, rail, pill, primary, action, link };
std::shared_ptr<ui::Button> button(const wchar_t* title, wchar_t glyph, Face face, std::function<void()> action) {
    auto result = std::make_shared<ui::Button>(title, std::move(action));
    result->set_cursor(Cursor::hand);
    result->set_renderer([glyph, face](ScopedSurfaceDraw& d, const ui::Control& c, ui::State s, const StyleTokens& t) {
        const auto b = c.bounds();
        const float w = b.width, h = b.height;
        const bool floating = face == Face::pill || face == Face::link;
        if (floating) { card(d, b, face == Face::pill ? h / 2 - 4 : 6, t); }
        const float pad = floating ? 5.f : 2.f;
        const float r = face == Face::rail || face == Face::link ? 7.f : (h / 2 - pad);
        const D2D1_ROUNDED_RECT box{{pad, pad, w - pad, h - pad}, r, r};
        const bool hot = !s.disabled && (s.pressed || s.hovered);
        const bool accent = !s.disabled && (s.pressed || (hot && t.hover == t.background) || face == Face::primary);
        auto* dc = d.context().get();
        if (accent || hot) { dc->FillRoundedRectangle(box, d.solid_brush(accent ? t.accent : t.hover)); }
        if (s.focusVisible) { dc->DrawRoundedRectangle(box, d.solid_brush(t.focus), 2); }
        const auto ink = s.disabled ? t.disabled : accent ? t.accentForeground : t.foreground;
        if (face == Face::rail) {
            text(d, {&glyph, 1}, 20, ink, 0, 5, w, 28, true, true);
            text(d, c.name(), 12, ink, 0, 33, w, 20, true);
        } else if (face == Face::pill) {
            text(d, {&glyph, 1}, 15, ink, 13, 0, 20, h - 2, true, true);
            text(d, c.name(), 14, ink, 38, 0, w - 45, h - 2);
        } else if (face == Face::link || face == Face::action) {
            text(d, c.name(), face == Face::link ? 11.f : 14.f, ink, 0, 0, w, h - 2, true);
        } else {
            text(d, {&glyph, 1}, 18, ink, 0, 0, w, h, true, true);
        }
    });
    if (face == Face::icon || face == Face::primary) { result->set_tooltip(title); }
    return result;
}

std::shared_ptr<ui::Progress> progress_bar() {
    auto result = std::make_shared<ui::Progress>(L"Download progress", 0, 1);
    result->set_collapsed(true);
    result->set_renderer([](ScopedSurfaceDraw& d, const ui::Control& c, ui::State, const StyleTokens& t) {
        const auto b = c.bounds();
        const auto share = static_cast<const ui::Progress&>(c).value().value_or(0);
        d.context()->FillRectangle({0, 0, b.width, b.height}, d.solid_brush(t.border));
        d.context()->FillRectangle({0, 0, b.width * static_cast<float>(share), b.height}, d.solid_brush(t.accent));
    });
    return result;
}

void search_box(ScopedSurfaceDraw& d, TextBox& box, const StyleTokens& t) {
    const auto b = box.bounds();
    d.context()->FillRectangle({0, 0, b.width, b.height}, d.solid_brush(t.background));
    box.draw_text(d);
    box.draw_caret(d);
    if (box.focus_visible()) { d.context()->DrawLine({4, b.height - 1}, {b.width - 4, b.height - 1}, d.solid_brush(t.focus), 2); }
}

constexpr std::array layerNames{L"Streets", L"Drawn", L"Simple"};

// The button that opens the choice of maps shows and names the one in use.
class Overview {
public:
    void paint(ScopedSurfaceDraw& d, Map& map, Layer layer, const ui::State& s, const StyleTokens& t, Application& app) {
        const auto& look = app.appearance();
        const auto generation = app.graphics().generation();
        const unsigned landColor = look.highContrast ? t.foreground : 0x74AA8B;
        const unsigned waterColor = look.highContrast ? t.background : 0x24526A;
        if (!bitmap_ || generation_ != generation || landColor != land_ || waterColor != water_) {
            wil::com_ptr<ID2D1BitmapRenderTarget> target;
            THROW_IF_FAILED(d.context()->CreateCompatibleRenderTarget(D2D1::SizeF(72, 72), target.put()));
            auto* land = d.solid_brush(landColor);
            auto* water = d.solid_brush(waterColor);
            target->BeginDraw();
            target->Clear(D2D1::ColorF(waterColor));
            map.world.draw(*target.get(), {}, .2f, {72, 72}, land, water);
            THROW_IF_FAILED(target->EndDraw());
            THROW_IF_FAILED(target->GetBitmap(bitmap_.put()));
            generation_ = generation;
            land_ = landColor;
            water_ = waterColor;
        }
        auto* dc = d.context().get();
        card(d, {0, 0, 84, 80}, 10, t);
        if (layer == Layer::simple) { dc->DrawBitmap(bitmap_.get(), {8, 7, 76, 50}, 1, D2D1_INTERPOLATION_MODE_LINEAR, D2D1::RectF(0, 12, 72, 57)); }
        else { streets(d, look.highContrast, layer == Layer::drawn && look.dark, t); }
        text(d, layerNames[static_cast<std::size_t>(layer)], 12, s.disabled ? t.disabled : t.foreground, 8, 51, 68, 21, true);
        if (s.focusVisible || s.pressed || (s.hovered && !s.disabled)) {
            dc->DrawRoundedRectangle({{5, 4, 79, 74}, 9, 9}, d.solid_brush(t.focus), s.pressed ? 4.f : 2.f);
        }
    }
private:
    // A few blocks in the colors of the street map.
    static void streets(ScopedSurfaceDraw& d, bool contrast, bool night, const StyleTokens& t) {
        const auto pick = [&](unsigned light, unsigned dark) { return d.solid_brush(contrast ? t.foreground : night ? dark : light); };
        auto* dc = d.context().get();
        dc->PushAxisAlignedClip({8, 7, 76, 50}, D2D1_ANTIALIAS_MODE_ALIASED);
        const auto unclip = wil::scope_exit([&] { dc->PopAxisAlignedClip(); });
        dc->FillRectangle({8, 7, 76, 50}, d.solid_brush(contrast ? t.background : night ? 0x1C2226 : 0xE9E5DC));
        if (!contrast) {
            dc->FillRectangle({46, 7, 76, 24}, pick(0xBFE0B0, 0x1F3429));
            dc->DrawLine({8, 46}, {34, 53}, pick(0xA9D3DE, 0x14303F), 12);
        }
        auto* minor = pick(0xFFFFFF, 0x455059);
        for (const float x : {20.f, 58.f}) { dc->DrawLine({x, 5}, {x + 6, 52}, minor, 2); }
        for (const float y : {16.f, 40.f}) { dc->DrawLine({6, y + 3}, {78, y - 3}, minor, 2); }
        dc->DrawLine({6, 34}, {78, 22}, pick(0xF2A04C, 0x94683C), 4);
        dc->DrawLine({36, 5}, {44, 52}, pick(0xF7D358, 0x6A6147), 3);
    }
    wil::com_ptr<ID2D1Bitmap> bitmap_;
    unsigned land_{}, water_{};
    std::uint64_t generation_{};
};
}

// The system dialog for one trip file. Empty when the user cancels.
std::filesystem::path choose_trip(HWND owner, bool save) {
    const auto dialog = wil::CoCreateInstance<IFileDialog>(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog);
    constexpr COMDLG_FILTERSPEC types[]{{L"GPX route", L"*.gpx"}, {L"All files", L"*.*"}};
    THROW_IF_FAILED(dialog->SetFileTypes(ARRAYSIZE(types), types));
    THROW_IF_FAILED(dialog->SetDefaultExtension(L"gpx"));
    if (save) { THROW_IF_FAILED(dialog->SetFileName(L"Trip.gpx")); }
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) { return {}; }
    THROW_IF_FAILED(shown);
    wil::com_ptr<IShellItem> item;
    THROW_IF_FAILED(dialog->GetResult(item.put()));
    wil::unique_cotaskmem_string path;
    THROW_IF_FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, path.put()));
    return path.get();
}

Atlas::Atlas(Application& app, bool online, std::filesystem::path file)
    : Atlas(app, online, std::move(file), {[server = std::make_shared<ShapeServer>()](Tile key) { return server->get(key); }, Gazetteer::known(), Gazetteer::fetch, Navigator::usual()}) {}

Atlas::Atlas(Application& app, bool online, std::filesystem::path file, Servers servers)
    : ElementWindow(app, L"Composia Atlas", 1120, 664,
          std::make_shared<ui::StyleScope>(std::nullopt, ElementLayout{Kind::canvas})),
      map_(std::make_shared<Map>(app)), rail_(surface(app, 0)),
      bar_(surface(app, 24)), zoom_(surface(app, 9)),
      layers_(std::make_shared<ui::Button>(L"Map", [this] { choose_layer(); })),
      search_(std::make_shared<TextBox>(TextBox::Options{.name=L"Search Atlas", .maxLength=96, .placeholder=L"Search Atlas"})),
      results_(std::make_shared<ui::List>(L"Places", ui::Items{}, 36, 64)),
      save_(button(L"Bookmark", 0, Face::action, [this] { bookmark(); })), file_(std::move(file)),
      pause_(app, [this] { keep(); }), online_(online), shapes_(std::move(servers.shapes)),
      gazetteer_(file_.empty() ? file_ : file_.parent_path() / L"names", std::move(servers.packs), std::move(servers.names)),
      navigator_(file_.empty() ? file_ : file_.parent_path() / L"navigation", std::move(servers.roads)) {
    if (!file_.empty()) { offline_ = std::make_shared<Offline>(file_.parent_path() / L"offline.db"); }
    if (online || offline_) { map_->source = std::make_unique<Tiles>(hwnd(), Tiles::Source{}); }
    composition_target().root().Children().InsertAtBottom(map_->layer);
    auto& root = elements().root();
    root.add(map_);
    root.add(rail_);
    root.add(bar_);
    auto tool = [](Element& parent, std::shared_ptr<ui::Button> control, float x, float y, float w, float h) {
        place(*control, x, y, w, h);
        parent.add(control);
    };
    auto toggle = [this](Panel value) { display(panel_ == value ? Panel::closed : value); };
    tool(*rail_, button(L"Browse places", L'\uE700', Face::icon, [toggle] { toggle(Panel::places); }), 12, 13, 44, 44);
    tool(*rail_, button(L"Saved", L'\uE734', Face::rail, [toggle] { toggle(Panel::saved); }), 3, 79, 62, 62);
    tool(*rail_, button(L"Recent", L'\uE81C', Face::rail, [toggle] { toggle(Panel::recent); }), 3, 149, 62, 62);
    tool(*rail_, button(L"Trip", L'\uE7C1', Face::rail, [toggle] { toggle(Panel::trip); }), 3, 219, 62, 62);
    tool(*rail_, button(L"World", L'\uE774', Face::rail, [this] { display(Panel::closed); map_->fit(); }), 3, 289, 62, 62);
    if (offline_) { tool(*rail_, button(L"Offline", L'\uE896', Face::rail, [toggle] { toggle(Panel::offline); }), 3, 359, 62, 62); }

    search_->set_tooltip(L"Find a place or paste latitude, longitude");
    search_->set_painter([this](ScopedSurfaceDraw& d, TextBox& field) { search_box(d, field, palette(application().appearance())); });
    bar_->add(search_);
    bar_->add(button(L"Search places", L'\uE721', Face::icon, [this] { go(); }));
    bar_->add(button(L"Open pin or directions in OpenStreetMap", L'\uE816', Face::primary, [this] { map_->directions(); }));
    cities_ = button(L"Cities", L'\uE707', Face::pill, [toggle] { toggle(Panel::cities); });
    countries_ = button(L"Countries", L'\uE774', Face::pill, [toggle] { toggle(Panel::countries); });
    add_ = button(L"Add stop", L'\uE7C1', Face::pill, [this] { map_->add_stop(map_->view.center); });
    root.add(cities_);
    root.add(countries_);
    root.add(add_);

    sheet_ = surface(app, 16);
    title_ = label(*sheet_, 17);
    notice_ = label(*sheet_, 12);
    way_ = label(*sheet_, 13, DWRITE_TEXT_ALIGNMENT_CENTER);
    hint_ = label(*sheet_, 13, DWRITE_TEXT_ALIGNMENT_CENTER);
    results_->set_row_renderer([this](ScopedSurfaceDraw& d, std::size_t row, std::wstring_view name, Size size,
                                      ui::State s, const StyleTokens& t) {
        const D2D1_ROUNDED_RECT r{{1, 1, size.width - 3, size.height - 1}, 9, 9};
        if (s.selected || s.hovered) { d.context()->FillRoundedRectangle(r, d.solid_brush(s.selected ? t.accent : t.hover)); }
        const auto color = s.selected ? t.accentForeground : t.foreground;
        if (panel_ == Panel::trip && row < rows_.size() && rows_[row].turn) {
            const auto& turn = map_->route().legs[rows_[row].stop].turns[*rows_[row].turn];
            constexpr wchar_t arrows[]{L'\uE74A', L'\uE72B', L'\uE72A', L'\uE7A7'};
            text(d, {&arrows[static_cast<std::size_t>(turn.side)], 1}, 12, color, 34, 0, 20, size.height, true, true);
            text(d, turn.text, 13, color, 62, 0, size.width - 62 - turnRoom, size.height, false, false, true);
            text(d, distance_text(turn.kilometers), 12, color, size.width - 12 - 58, 0, 58, size.height, true);
            if (s.focusVisible) { d.context()->DrawRoundedRectangle(r, d.solid_brush(t.focus), 2); }
            return;
        }
        const auto stopped = panel_ == Panel::trip && row < rows_.size() ? rows_[row].stop : 0;
        const bool stop = panel_ == Panel::trip && row < rows_.size();
        const bool area = panel_ == Panel::offline && row < areas_.size();
        const bool country = panel_ == Panel::offline && !area && row - areas_.size() < kept_.size();
        const auto* pack = country ? gazetteer_.offer(kept_[row - areas_.size()]) : nullptr;
        const auto past = areas_.size() + kept_.size();
        const auto* roads = panel_ == Panel::offline && row >= past && row - past < regions_.size() ? &regions_[row - past] : nullptr;
        const bool along = stop && stopped && stopped <= map_->route().legs.size() && !map_->route().legs[stopped - 1].line.empty();
        const float leg = (stop && stopped) || area || pack || roads ? 78.f : 0.f;
        if (stop) { text(d, std::to_wstring(stopped + 1), 13, color, 5, 0, 25, size.height, true); }
        else if (roads) { text(d, L"\uE805", 14, color, 5, 0, 25, size.height, true, true); }
        else if (country) { text(d, L"\uE8D2", 14, color, 5, 0, 25, size.height, true, true); }
        else if (area) { text(d, L"\uE896", 14, color, 5, 0, 25, size.height, true, true); }
        else { text(d, L"\uE707", 15, color, 5, 0, 25, size.height, true, true); }
        text(d, name, 14, color, 34, 0, size.width - 46 - leg, size.height);
        if (leg) { text(d, roads ? size_text(roads->bytes) : pack ? size_text(pack->bytes) : along ? distance_text(map_->route().legs[stopped - 1].kilometers) : !area ? distance_text(map_->trip().leg(stopped)) : areas_[row].bytes ? size_text(areas_[row].bytes) : L"", 12, color, size.width - 12 - leg, 0, leg, size.height, true); }
        if (s.focusVisible) { d.context()->DrawRoundedRectangle(r, d.solid_brush(t.focus), 2); }
    });
    sheet_->add(results_);
    sheetDone_ = progress_bar();
    sheet_->add(sheetDone_);
    sheet_->add(save_);
    to_ = button(L"Directions", 0, Face::action, [this] {
        if (const auto i = results_->selected()) { direct({spot(matches_[*i]).at, spot(matches_[*i]).label()}, map_->wantsStart); }
    });
    to_->set_enabled(false);
    sheet_->add(to_);
    travel_ = std::make_shared<ui::RadioGroup>(L"Way to travel", std::vector<std::wstring>{L"Line", L"Walk", L"Cycle"}, 0, layout::Axis::horizontal);
    for (std::size_t i = 0; i < 3; ++i) {
        travel_->option(i).set_preferred_size({72, 33});
        travel_->option(i).set_cursor(Cursor::hand);
        travel_->option(i).set_renderer([](ScopedSurfaceDraw& d, const ui::Control& c, ui::State s, const StyleTokens& t) {
            const auto b = c.bounds();
            const D2D1_ROUNDED_RECT box{{2, 2, b.width - 2, b.height - 2}, 14, 14};
            const bool lit = s.checked || s.selected;
            if (lit || s.hovered) { d.context()->FillRoundedRectangle(box, d.solid_brush(lit ? t.accent : t.hover)); }
            if (s.focusVisible) { d.context()->DrawRoundedRectangle(box, d.solid_brush(t.focus), 2); }
            text(d, c.name(), 13, lit ? t.accentForeground : t.foreground, 0, 0, b.width, b.height - 1, true);
        });
    }
    guide_ = button(L"Get the roads", 0, Face::action, [this] { get_roads(); });
    web_ = button(L"Web search \u2197", 0, Face::action, [this] {
        const auto query = search_->text();
        if (query.empty()) { return; }
        const auto encoded = winrt::Windows::Foundation::Uri::EscapeComponent(query);
        const auto url = std::wstring{L"https://www.openstreetmap.org/search?query="} + encoded.c_str();
        ShellExecuteW(hwnd(), L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    });
    web_->set_enabled(false);
    web_->set_tooltip(L"Send this search to OpenStreetMap in your browser");
    sheet_->add(web_);
    shut_ = button(L"Close results", L'\uE711', Face::icon, [this] { display(Panel::closed); });
    sheet_->add(shut_);
    up_ = button(L"Move stop up", L'\uE70E', Face::icon, [this] { move_stop(-1); });
    down_ = button(L"Move stop down", L'\uE70D', Face::icon, [this] { move_stop(1); });
    remove_ = button(L"Remove stop", L'\uE74D', Face::icon, [this] { remove_stop(); });
    import_ = button(L"Open\u2026", 0, Face::action, [this] { import_trip(); });
    export_ = button(L"Save\u2026", 0, Face::action, [this] { export_trip(); });
    import_->set_tooltip(L"Open a route from a GPX file");
    export_->set_tooltip(L"Save the trip as a GPX route");

    fetch_ = button(L"Download this area", 0, Face::action, [this] { download(); });
    names_ = button(L"Street names", 0, Face::action, [this] { download_names(); });
    drop_ = button(L"Delete area", L'\uE74D', Face::icon, [this] { delete_area(); });
    sheet_->add(travel_);
    for (const auto& tool : {guide_, fetch_, names_, drop_, up_, down_, remove_, import_, export_}) { sheet_->add(tool); }
    sheet_->set_z_index(1);
    root.add(sheet_);
    layers_->set_enabled(map_->source != nullptr);
    layers_->set_cursor(Cursor::hand);
    layers_->set_renderer([this, overview = Overview{}](ScopedSurfaceDraw& d, const ui::Control&, ui::State s,
                                                       const StyleTokens& t) mutable {
        overview.paint(d, *map_, layer_, s, t, application());
    });
    root.add(layers_);
    auto home = button(L"Center on selected place or fit the world", L'\uE81D', Face::icon, [this] {
        const auto i = results_->selected();
        if (i && panel_ != Panel::trip && panel_ != Panel::offline) { map_->locate(spot(matches_[*i])); }
        else { map_->fit(); }
    });
    auto center = surface(app, 22);
    tool(*center, home, 4, 3, 40, 40);
    root.add(center);
    homeCard_ = center;
    tool(*zoom_, button(L"Zoom in", L'\uE710', Face::icon, [this] { map_->zoom(1); }), 4, 4, 40, 38);
    tool(*zoom_, button(L"Zoom out", L'\uE738', Face::icon, [this] { map_->zoom(-1); }), 4, 43, 40, 38);
    root.add(zoom_);

    status_ = surface(app, 10, [this](ScopedSurfaceDraw& d, Size b, const StyleTokens& t) {
        text(d, map_->summary(), 12, t.foreground, 12, 0, b.width - 24 - (map_->has_stops() ? 72 : 0), b.height - 2, true);
    });
    undo_ = button(L"Undo last stop", L'\uE7A7', Face::icon, [this] { map_->pop(); });
    clear_ = button(L"Clear trip", L'\uE74D', Face::icon, [this] { map_->clear(); });
    place(*undo_, 181, 4, 34, 30);
    place(*clear_, 215, 4, 34, 30);
    for (const auto& tool : {undo_, clear_}) {
        tool->set_collapsed(true);
        status_->add(tool);
    }
    root.add(status_);
    scaleBar_ = surface(app, 6, [this](ScopedSurfaceDraw& d, Size, const StyleTokens& t) {
        // A horizontal DIP at the center latitude. Pick the longest 1, 2 or 5 step that fits.
        const auto& view = map_->view;
        const double meters = distance(view.center, {view.center.x + 1 / view.scale(), view.center.y}) * 1000;
        const double limit = meters * 69, base = std::pow(10., std::floor(std::log10(limit)));
        const double step = base * (limit >= 5 * base ? 5 : limit >= 2 * base ? 2 : 1);
        const auto label = step < 1000 ? std::format(L"{:.0f} m", step) : std::format(L"{:.0f} km", step / 1000);
        text(d, label, 11, t.foreground, 5, 0, 61, 31, true);
        const float end = 67 + static_cast<float>(step / meters);
        auto* ink = d.solid_brush(t.foreground);
        d.context()->DrawLine({67, 18}, {end, 18}, ink, 1.5f);
        for (const auto x : {67.f, end}) { d.context()->DrawLine({x, 12}, {x, 19}, ink, 1.5f); }
    });
    root.add(scaleBar_);
    credit_ = button(L"\u00A9 OpenStreetMap contributors", 0, Face::link, [this] {
        ShellExecuteW(hwnd(), L"open", layer_ == Layer::drawn ? L"https://openfreemap.org/" : L"https://www.openstreetmap.org/copyright", nullptr, nullptr, SW_SHOWNORMAL);
    });
    root.add(credit_);

    map_->changed = [this] {
        if (panel_ == Panel::offline) { name_country(); }
        status_->invalidate();
        scaleBar_->invalidate();
        const bool active = map_->has_stops();
        if (!active && (undo_->focused() || clear_->focused())) { focus_element(*map_); }
        for (const auto& tool : {undo_, clear_}) { tool->set_collapsed(!active); }
    };
    map_->dismiss = [this] {
        // These are used together with the map.
        if (panel_ == Panel::closed || panel_ == Panel::trip || panel_ == Panel::offline) { return false; }
        display(Panel::closed);
        return true;
    };
    map_->tripChanged = [this] {
        if (panel_ == Panel::trip) { list_stops(chosen_stop()); }
        find_way();
        pause_.start(std::chrono::seconds{1});
    };
    connections_.push_back(travel_->on_selection([this](std::size_t i) { find_way(); (void)i; pause_.start(std::chrono::seconds{1}); }));
    map_->menu = [this](const ContextMenuEvent& e, Point p) { map_menu(e, p); };
    connections_.push_back(search_->on_text_changed([this] {
        web_->set_enabled(!search_->text().empty());
        if (lastQuery_ != search_->text()) { display(Panel::places); }
    }));
    connections_.push_back(results_->on_selection([this](auto i) {
        if (panel_ == Panel::trip) {
            const auto count = map_->trip().stops().size();
            const auto stop = chosen_stop();
            up_->set_enabled(stop && *stop > 0);
            down_->set_enabled(stop && *stop + 1 < count);
            remove_->set_enabled(stop.has_value());
            if (stop) { map_->center(map_->trip().stops()[*stop].at); }
            else if (i && *i < rows_.size()) {
                const auto& leg = map_->route().legs[rows_[*i].stop];
                map_->look(leg.line[leg.turns[*rows_[*i].turn].at]);
            }
            return;
        }
        if (panel_ == Panel::offline) {
            drop_->set_enabled(i && (*i >= areas_.size() || progress_.state != Offline::State::running));
            if (i && *i < areas_.size()) {
                const auto& b = areas_[*i].bounds;
                map_->show({b.west + 180, northing(b.north)}, {b.east + 180, northing(b.south)}, 0, -8);   // As it was downloaded.
            }
            return;
        }
        save_->set_enabled(i.has_value());
        to_->set_enabled(i.has_value());
        if (!i) { return; }
        auto id = matches_[*i];
        const auto chosen = spot(id);
        const bool named = chosen.rank != 11 || id >= firstFound || std::ranges::contains(recent_, id);   // Not a pasted position.
        if (id >= firstFound) { id = matches_[*i] = adopt(id); }
        if (named) {
            std::erase(recent_, id);
            recent_.insert(recent_.begin(), id);
            if (recent_.size() > 12) { recent_.pop_back(); }
            pause_.start(std::chrono::seconds{1});
        }
        map_->locate(chosen);
    }));
    connections_.push_back(results_->on_activate([this](std::size_t i) {
        if (panel_ == Panel::trip || panel_ == Panel::offline) { return; }
        map_->locate(spot(matches_[i]));
        display(Panel::closed);
    }));
    connections_.push_back(on_key_preview([this](const KeyEvent& e) {
        if (!e.down || e.alt || search_->composing()) { return false; }
        if (e.control && e.key == 'F') {
            display(Panel::places);
            focus_element(*search_);
            search_->select(0, -1);
            return true;
        }
        if (e.key == VK_ESCAPE && panel_ != Panel::closed) { display(Panel::closed); return true; }
        if (panel_ == Panel::trip && results_->focused() && !e.shift) {
            if (e.key == VK_DELETE) { remove_stop(); return true; }
            if (e.control && (e.key == VK_UP || e.key == VK_DOWN)) { move_stop(e.key == VK_UP ? -1 : 1); return true; }
        }
        if (panel_ == Panel::offline && results_->focused() && e.key == VK_DELETE && drop_->enabled()) { delete_area(); return true; }
        if (!e.control && !e.shift && search_->focused() && (e.key == VK_RETURN || e.key == VK_DOWN)) {
            go();
            return true;
        }
        return false;
    }));
    connections_.push_back(on_destroy([this] {
        pause_.stop();
        if (offline_) { offline_->stop(); }
        gazetteer_.stop();
        navigator_.stop();
        navigator_.forget();
        keep();
    }));
    show_layer(Layer::streets);
    restore();
    sheet_->set_collapsed(true);   // Only now, as nothing can be chosen in it while it is.
    offer_names();
    if (!gazetteer_.here().empty()) { open_names(); }   // A large country takes a few seconds.
    on_resize();
    on_appearance_changed();
}

Atlas::~Atlas() = default;

void Atlas::on_resize() {
    const auto b = client_bounds();
    const auto w = b.width, h = b.height;
    const auto width = sheet_width();
    place(*map_, railWidth, 0, w - railWidth, h);
    place(*rail_, 0, 0, railWidth, h);
    place(*bar_, 80, 11, width, 56);
    place(*search_, 18, 10, width - 116, 34);
    place(*bar_->children()[1], width - 94, 8, 38, 38);
    place(*bar_->children()[2], width - 52, 8, 38, 38);
    place(*cities_, 93 + width, 17, 90, 43);
    place(*countries_, 185 + width, 17, 115, 43);
    place(*add_, 302 + width, 17, 109, 43);
    arrange_results();
    place(*layers_, 80, h - 92, 84, 80);
    place(*status_, 171, h - 49, 257, 39);
    if (offer_) {
        const float card = std::min(w - 260, 430.f);
        place(*offer_, 171, h - 162, card, 106);
        place(*offerTitle_, 20, 9, card - 40, 26);
        place(*offerText_, 20, 33, card - 40, 20);
        place(*offerDone_, 20, 53, card - 40, 3);
        place(*accept_, 14, 58, (card - 32) / 2, 38);
        place(*decline_, 18 + (card - 32) / 2, 58, (card - 32) / 2, 38);
    }
    place(*homeCard_, w - 59, h - 178, 48, 48);
    place(*zoom_, w - 59, h - 128, 48, 86);
    const float credit = credit_->name().size() > 30 ? 316.f : 196.f;
    place(*scaleBar_, w - credit - 151, h - 36, w < 584 + credit ? 0.f : 145.f, 33);
    place(*credit_, w - credit - 6, h - 36, credit, 33);
    ElementWindow::on_resize();
}

float Atlas::sheet_width() const { return std::clamp(client_bounds().width - 422.f, 250.f, 378.f); }

std::shared_ptr<composia::Text> Atlas::label(Element& parent, float size, DWRITE_TEXT_ALIGNMENT align) {
    auto result = std::make_shared<composia::Text>(L"", composia::Text::Style{.fontSize = size, .weight = DWRITE_FONT_WEIGHT_SEMI_BOLD,
        .alignment = align, .vertical = DWRITE_PARAGRAPH_ALIGNMENT_CENTER});
    parent.add(result);
    return labels_.emplace_back(std::move(result));
}

void Atlas::arrange_results() {
    const auto b = client_bounds();
    const auto width = sheet_width();
    const bool trip = panel_ == Panel::trip, offline = panel_ == Panel::offline;
    const auto rows = trip ? rows_.size() : offline ? areas_.size() + kept_.size() + regions_.size() : matches_.size();
    // A second row of them, and a line about the way.
    const float tools = offline ? 38.f : trip ? (guided_ ? 38.f : 0.f) + (way_->text().empty() ? 0.f : 27.f) : 0.f;
    const auto height = std::clamp(103.f + tools + 36.f * static_cast<float>(std::min<std::size_t>(rows, 9)),
                                   165.f + tools, std::clamp(b.height - 175.f, 165.f + tools, 427.f + tools));
    place(*sheet_, sheetLeft, 72, width, height);
    place(*results_, 13, 47, width - 26, height - 101 - tools);

    static constexpr std::array titles{L"", L"Places", L"Saved places", L"Recent places", L"Cities", L"Countries", L"Trip", L"Offline maps"};
    const bool noted = offline && !notice_->text().empty();
    title_->set_text(titles[static_cast<std::size_t>(panel_)]);
    place(*title_, 20, noted ? 4.f : 9.f, width - 75, noted ? 26.f : 34.f);
    notice_->set_collapsed(!noted);
    place(*notice_, 20, 26, width - 34, 19);
    way_->set_collapsed(!trip || way_->text().empty());
    place(*way_, 20, height - 76 - (guided_ ? 38.f : 0.f), width - 40, 26);
    hint_->set_text(trip ? L"Click the map to add stops." : offline ? L"Move the map to a town and download what is in view." :
        panel_ == Panel::saved ? L"Bookmark a result to save it here." : panel_ == Panel::recent ? L"Places you visit will appear here." :
        L"No local matches. Try web search.");
    hint_->set_collapsed(rows || (offline && progress_.state == Offline::State::running));
    place(*hint_, 12, 52, width - 24, 44);
    // How much has arrived of what this panel is getting.
    const auto share = [](std::uint64_t done, std::uint64_t total) {
        return std::optional{total ? std::min(1., static_cast<double>(done) / static_cast<double>(total)) : 0.};
    };
    const auto names = !coming_.empty() ? share(arrived_, gazetteer_.offer(coming_)->bytes) : std::nullopt;
    const auto done = trip ? (making_ ? share(making_->done, making_->state == Navigator::State::preparing ? 100 : making_->total) : std::nullopt) :
        !offline ? std::nullopt : names ? names : progress_.state == Offline::State::running ? share(progress_.done, progress_.total) : std::nullopt;
    sheetDone_->set_collapsed(!done);
    if (done) { sheetDone_->set_value(done); }
    place(*sheetDone_, 20, offline ? 45.f : height - 90, width - 40, 3);
    if (offer_) {
        offerDone_->set_collapsed(!names);
        if (names) { offerDone_->set_value(names); }
    }

    const float web = (width - 30) * (to_->collapsed() ? .5f : .38f), rest = (width - 30 - web) / (to_->collapsed() ? 1 : 2);
    place(*save_, 15, height - 49, rest, 38);
    place(*to_, 15 + rest, height - 49, rest, 38);
    place(*web_, width - 15 - web, height - 49, web, 38);
    const float way = std::min(72.f, (width - 120) / 3);
    for (std::size_t i = 0; i < 3; ++i) { travel_->option(i).set_preferred_size({way, 33}); }
    place(*travel_, 66, 8, 3 * way, 33);
    place(*guide_, 15, height - 49 - 38, width - 30, 38);
    place(*shut_, width - 49, 8, 33, 33);
    float x = 13;
    for (auto* tool : {up_.get(), down_.get(), remove_.get()}) { place(*tool, x, height - 48, 36, 36); x += 38; }
    const float half = (width - 14 - x - 4) / 2;
    place(*import_, x + 4, height - 49, half, 38);
    place(*export_, x + 4 + half, height - 49, half, 38);
    place(*drop_, 13, height - 48, 36, 36);
    place(*fetch_, 55, height - 49 - tools, width - 70, 38);
    place(*names_, 55, height - 49, width - 70, 38);
}

// The buttons at the foot of the sheet fit what it lists.
void Atlas::choose_tools() {
    const bool trip = panel_ == Panel::trip;
    const auto show = [&](const std::shared_ptr<ui::Control>& tool, bool wanted) {
        if (!wanted && (tool->focused() || std::ranges::any_of(tool->children(), [](const auto& part) { return part->focused(); }))) { focus_element(*results_); }
        tool->set_collapsed(!wanted);
    };
    const bool offline = panel_ == Panel::offline;
    for (const auto& tool : {save_, web_}) { show(tool, !trip && !offline); }
    show(to_, !trip && !offline && !file_.empty());
    show(travel_, trip && !file_.empty());
    show(guide_, trip && guided_);
    for (const auto& tool : {fetch_, names_, drop_}) { show(tool, offline); }
    for (const auto& tool : {up_, down_, remove_, import_, export_}) { show(tool, trip); }
}

void Atlas::display(Panel value) {
    if (value == Panel::closed) {
        if (!sheet_->collapsed()) {
            focus_element(*map_);
            sheet_->set_collapsed(true);
        }
        panel_ = value;
        return;
    }
    sheet_->set_collapsed(false);
    if (panel_ != value) { lastQuery_.reset(); }
    panel_ = value;
    if (value == Panel::places || value == Panel::offline) { open_names(); }
    choose_tools();
    if (value == Panel::trip) { list_stops({}); }
    else if (value == Panel::offline) { if (progress_.state != Offline::State::running) { notice_->set_text({}); } list_areas(); }
    else { filter(); }
}

// ---- Maps

bool Atlas::available(Layer layer) const {
    if (layer == Layer::simple || !map_->source) { return layer == Layer::simple; }
    return online_ || (layer == Layer::drawn && offline_ && !offline_->areas().empty());
}

Layer Atlas::closest() const { return available(wanted_) ? wanted_ : available(Layer::drawn) ? Layer::drawn : Layer::simple; }

void Atlas::show_layer(Layer choice) {
    if (wanted_ != choice) { pause_.start(std::chrono::seconds{1}); }
    wanted_ = choice;
    const auto layer = layer_ = closest();
    const bool night = layer == Layer::drawn && application().appearance().dark && !application().appearance().highContrast;
    map_->streets = layer != Layer::simple;
    map_->pale = !night;
    if (!drawn_) {
        Drawn::Stored stored;
        std::function<void(Tile, const Shapes&)> seen;
        if (offline_) {
            stored = [offline = offline_](Tile key) { return offline->shapes(key); };
            seen = [offline = offline_](Tile key, const Shapes& shapes) { offline->remember(key, shapes); };
        }
        drawn_ = std::make_shared<Drawn>(std::move(stored), online_ ? shapes_ : Offline::Get{}, std::move(seen));
    }
    if (layer == Layer::drawn) { map_->source->use([drawn = drawn_, night](Tile key) { return drawn->picture(key, night); }); }
    if (layer == Layer::streets) {
        // Without a connection, a downloaded area takes the place of its pictures.
        map_->source->use([pictures = Tiles::pictures(), drawn = drawn_](Tile key) {
            auto result = pictures(key);
            if (result.bytes.empty() && !result.wait) { result.bytes = drawn->picture(key, false, false); }
            return result;
        });
    }
    map_->zoom(0);   // Within what this layer can show.
    map_->refresh();
    name_maps();
}

// What depends on the map in use, and on whether there are downloaded areas.
void Atlas::name_maps() {
    const bool areas = offline_ && !offline_->areas().empty();
    map_->closer = available(Layer::streets) ? L"Choose Streets to look closer" : areas ? L"Choose Drawn to look closer" : L"";
    layers_->set_name(std::wstring{L"Map: "} + layerNames[static_cast<std::size_t>(layer_)]);
    credit_->set_name(layer_ == Layer::drawn ? L"OpenFreeMap \u00A9 OpenMapTiles Data from OpenStreetMap" :
        areas ? L"\u00A9 OpenStreetMap contributors \u00A9 OpenMapTiles" : L"\u00A9 OpenStreetMap contributors");
    layers_->set_tooltip(L"Choose the map");
    on_resize();
}

void Atlas::choose_layer() {
    static constexpr std::array about{L"Streets, pictures from OpenStreetMap", L"Drawn, also dark and offline", L"Simple, built in"};
    std::vector<Layer> choices;
    for (const auto layer : {Layer::streets, Layer::drawn, Layer::simple}) { if (available(layer)) { choices.push_back(layer); } }
    ui::Items items{choices.size(), [choices](std::size_t i) { return std::wstring{about[static_cast<std::size_t>(choices[i])]}; }};
    items.command = [this, choices](std::size_t i) { return std::make_shared<ui::Command>([this, layer = choices[i]] { show_layer(layer); }); };
    items.checked = [this, choices](std::size_t i) { return std::optional{choices[i] == layer_}; };
    if (!layerMenu_) {
        layerMenu_ = std::make_unique<ui::ContextMenu>(L"Choose the map", items, 36.f, 300.f, 300.f);
        layerMenu_->set_row_renderer(menu_row);
    } else { layerMenu_->set_items(items); }
    layerMenu_->set_tokens(palette(application().appearance()));
    const auto b = layers_->viewport_bounds();
    layerMenu_->show(*this, layout::Point{b.x + 4, b.y - 36.f * static_cast<float>(choices.size()) - 8});
}

// ---- Offline maps

void Atlas::list_areas(std::optional<std::size_t> select) {
    areas_ = offline_->areas();
    kept_ = gazetteer_.here();
    regions_ = navigator_.here();
    if (panel_ != Panel::offline) { return; }
    const bool running = progress_.state == Offline::State::running;
    results_->replace_items({areas_.size() + kept_.size() + regions_.size(), [this](std::size_t i) {
        if (i >= areas_.size() + kept_.size()) { return L"Roads, " + regions_[i - areas_.size() - kept_.size()].region->name; }
        if (i >= areas_.size()) { return L"Street names, " + country_name(kept_[i - areas_.size()]); }
        return areas_[i].name.empty() ? std::wstring{!i && progress_.state == Offline::State::running ? L"Downloading\u2026" : L"Unfinished"} : areas_[i].whole ? areas_[i].name : areas_[i].name + L" (part)";
    }}, select);
    drop_->set_enabled(select && !running);
    fetch_->set_name(running ? L"Stop" : L"Download this area");
    name_country();
    arrange_results();
}

void Atlas::download() {
    if (progress_.state == Offline::State::running) { offline_->stop(); return; }
    const auto& view = map_->view;
    const auto low = view.at({0, 0}), high = view.at({view.size.width, view.size.height});
    const Offline::Bounds bounds{low.x - 180, latitude(high.y), high.x - 180, latitude(low.y)};
    if (!online_) { note(L"Atlas started offline. Start it again to download."); }
    else if (Offline::count(bounds) > Offline::mostTiles) { note(L"That is too much at once. Zoom in first."); }
    else {
        progress_ = {Offline::State::running, 0, Offline::count(bounds), 0};
        notice_->set_text(L"Starting\u2026");
        offline_->download(bounds, shapes_, user_language(), [&app = application(), report = lifetime_.guard([this](Offline::Progress p) { downloaded(p); })](Offline::Progress p) {
            app.post([report, p]() mutable { report(p); });
        });
    }
    list_areas();
}

void Atlas::delete_area() {
    const auto row = results_->selected();
    if (row && *row >= areas_.size() && *row - areas_.size() < kept_.size()) {
        gazetteer_.remove(kept_[*row - areas_.size()]);
        list_areas();
        return;
    }
    if (row && *row >= areas_.size() + kept_.size()) {
        if (making_) { return; }
        navigator_.remove(*regions_[*row - areas_.size() - kept_.size()].region);
        list_areas();
        find_way();
        return;
    }
    if (!row || *row >= areas_.size() || progress_.state == Offline::State::running) { return; }
    notice_->set_text(L"Deleting\u2026");
    drop_->set_enabled(false);
    arrange_results();
    offline_->remove(areas_[*row].id, [&app = application(), done = lifetime_.guard([this] {
        notice_->set_text({});
        list_areas();
        areas_changed();
    })] { app.post(done); });
}

// Under the title of the panel, and for a screen reader.
void Atlas::note(std::wstring what) {
    announce(automation_provider(), what, L"offline");
    notice_->set_text(std::move(what));
    arrange_results();
}

void Atlas::downloaded(const Offline::Progress& p) {
    progress_ = p;
    const auto size = size_text(p.bytes);
    switch (p.state) {
    case Offline::State::running:
        notice_->set_text(std::format(L"{} of {} pieces, {}", p.done, p.total, size));
        if (p.done == 1) { list_areas(); }   // It has a row now.
        else { arrange_results(); }
        return;
    case Offline::State::whole: note(p.bytes ? std::format(L"Done, {} downloaded.", size) : L"Done. It was all here already."); break;
    case Offline::State::full: note(std::format(L"Stopped at the limit of {}. Zoom in for the rest.", size)); break;
    case Offline::State::stopped: note(p.bytes ? L"Stopped. What arrived is kept." : L"Stopped."); break;
    case Offline::State::unsaved: note(L"This area could not be saved on your disk."); break;
    case Offline::State::failed: note(p.bytes ? L"The connection was lost. What arrived is kept." : L"The map server did not answer."); break;
    }
    list_areas();
    areas_changed();
}

void Atlas::areas_changed() {
    if (closest() != layer_) { show_layer(wanted_); return; }
    name_maps();
    // Places that had no picture may have one now.
    if (map_->source) { map_->source->again(); }
    map_->refresh();
}

// ---- The street names of a country

// The button offers them for the country at the center of the map.
void Atlas::name_country() {
    inView_ = gazetteer_.country(map_->view.center);
    const auto* pack = gazetteer_.offer(inView_);
    const bool here = std::ranges::contains(kept_, inView_);
    const auto name = country_name(inView_);
    names_->set_name(!coming_.empty() ? L"Stop the street names" : !pack ? L"No street names for this place" :
        L"Street names: " + name + (here ? L", here already" : L", " + size_text(pack->bytes)));
    names_->set_enabled(!coming_.empty() || (pack && !here));
}

void Atlas::download_names() {
    if (!coming_.empty()) { gazetteer_.stop(); return; }
    if (!online_) { note(L"Atlas started offline. Start it again to download."); return; }
    download_names(inView_);
}

void Atlas::download_names(const std::string& country) {
    const auto* pack = gazetteer_.offer(country);
    if (!pack || !coming_.empty()) { return; }
    coming_ = country;
    offered_ = true;   // No need to ask any more.
    pause_.start(std::chrono::seconds{1});
    gazetteer_.download(*pack, [&app = application(), report = lifetime_.guard([this](Gazetteer::State state, std::size_t bytes) { named(state, bytes); })](Gazetteer::State state, std::size_t bytes) {
        app.post([report, state, bytes]() mutable { report(state, bytes); });
    });
    named(Gazetteer::State::running, 0);
    list_areas();
}

void Atlas::named(Gazetteer::State state, std::size_t bytes) {
    using State = Gazetteer::State;
    const auto* pack = gazetteer_.offer(coming_);
    arrived_ = bytes;
    if (state == State::running) {
        notice_->set_text(std::format(L"Street names: {} of {}", size_text(bytes), size_text(pack ? pack->bytes : 0)));
        arrange_results();
    }
    else {
        coming_.clear();
        note(state == State::done ? L"Ready. The search knows the streets now." : state == State::stopped ? L"Stopped." :
            state == State::unsaved ? L"The street names could not be saved on your disk." : L"The street names did not arrive. Try again under Offline.");
        list_areas();
    }
    if (!offer_) { return; }
    // The card that asked goes on to say how it went.
    offerText_->set_text(std::wstring{notice_->text()});
    accept_->set_enabled(false);
    decline_->set_name(state == State::running ? L"Stop" : L"Close");
}

void Atlas::open_names() {
    gazetteer_.open([&app = application(), ready = lifetime_.guard([this] {
        if (panel_ == Panel::offline) { name_country(); }
        if (panel_ != Panel::places || search_->text().empty()) { return; }
        lastQuery_.reset();
        filter();
    })] { app.post(ready); });
}

// Once, for the country that Windows is set to. Nothing is asked of a server before the user agrees.
void Atlas::offer_names() {
    const auto country = home_country();
    const auto* pack = gazetteer_.offer(country);
    if (!online_ || offered_ || !pack || std::ranges::contains(gazetteer_.here(), country)) { return; }
    offer_ = surface(application(), 16);
    offerTitle_ = label(*offer_, 15);
    offerTitle_->set_text(L"Find streets by name, also offline?");
    offerText_ = label(*offer_, 12);
    offerText_->set_text(std::format(L"{}, {} from GitHub", country_name(country), size_text(pack->bytes)));
    accept_ = button(L"Download", 0, Face::action, [this, country] { download_names(country); });
    decline_ = button(L"Not now", 0, Face::action, [this] { answered(); });
    offerDone_ = progress_bar();
    offer_->add(offerDone_);
    offer_->add(accept_);
    offer_->add(decline_);
    elements().root().add(offer_);
}

void Atlas::answered() {
    if (!coming_.empty()) { gazetteer_.stop(); return; }
    offered_ = true;
    pause_.start(std::chrono::seconds{1});
    if (decline_->focused() || accept_->focused()) { focus_element(*map_); }
    elements().root().remove(*offer_);
    application().post(lifetime_.guard([this] { offer_.reset(); }));   // Its button is still at work.
}

// ---- The trip

// Each stop, and after it the turns on the way to the next.
void Atlas::list_stops(std::optional<std::size_t> select) {
    const auto& stops = map_->trip().stops();
    if (select && *select >= stops.size()) { select = stops.empty() ? std::nullopt : std::optional{stops.size() - 1}; }
    rows_.clear();
    for (std::size_t stop = 0; stop < stops.size(); ++stop) {
        rows_.push_back({stop, {}});
        if (!map_->has_route() || stop + 1 == stops.size()) { continue; }
        for (std::size_t turn = 0; turn < map_->route().legs[stop].turns.size(); ++turn) { rows_.push_back({stop, turn}); }
    }
    ui::Items items{rows_.size(), [this](std::size_t i) {
        const auto& row = rows_[i];
        return row.turn ? map_->route().legs[row.stop].turns[*row.turn].text : map_->trip().stops()[row.stop].label();
    }};
    // Long directions take two or three lines.
    items.height = [this, width = sheet_width() - 26 - 62 - turnRoom](std::size_t i) {
        const auto& row = rows_[i];
        if (!row.turn) { return 36.f; }
        TextLayout label(application().graphics().text_factory().get(), map_->route().legs[row.stop].turns[*row.turn].text, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI");
        label.resize(width, 200);
        return std::max(32.f, std::ceil(label.metrics().height) + 12);
    };
    const auto row = select ? std::optional{row_of(*select)} : std::nullopt;
    results_->replace_items(std::move(items), row);
    if (row) { results_->reveal(*row); }
    up_->set_enabled(select && *select > 0);
    down_->set_enabled(select && *select + 1 < stops.size());
    remove_->set_enabled(select.has_value());
    export_->set_enabled(!stops.empty());
    arrange_results();
}

std::optional<std::size_t> Atlas::chosen_stop() const {
    const auto row = results_->selected();
    return row && *row < rows_.size() && !rows_[*row].turn ? std::optional{rows_[*row].stop} : std::nullopt;
}

std::size_t Atlas::row_of(std::size_t stop) const {
    return static_cast<std::size_t>(std::ranges::find_if(rows_, [&](const Row& row) { return row.stop == stop && !row.turn; }) - rows_.begin());
}

void Atlas::move_stop(int by) {
    const auto from = chosen_stop();
    if (!from || (by < 0 && !*from) || (by > 0 && *from + 1 >= map_->trip().stops().size())) { return; }
    const auto to = by < 0 ? *from - 1 : *from + 1;
    map_->edit([&](Trip& trip) { trip.move(*from, to); });
    results_->go_to(row_of(to));
}

void Atlas::remove_stop() {
    if (const auto stop = chosen_stop()) { map_->edit([&](Trip& trip) { trip.remove(*stop); }); }
}

// ---- The way along the streets

void Atlas::set_travel(Travel travel) {
    if (static_cast<Travel>(travel_->selected()) != travel) { travel_->select(static_cast<std::size_t>(travel)); }
}

void Atlas::say_way(std::wstring text, std::wstring button) {
    way_->set_text(std::move(text));
    guided_ = !button.empty();
    if (guided_) { guide_->set_name(std::move(button)); }
    if (panel_ == Panel::trip) {
        choose_tools();
        arrange_results();
    }
}

void Atlas::go_straight(std::wstring text, std::wstring button) {
    if (!map_->route().legs.empty()) {
        map_->set_route({});
        if (panel_ == Panel::trip) { list_stops(chosen_stop()); }
    }
    say_way(std::move(text), std::move(button));
}

void Atlas::find_way() {
    const auto travel = static_cast<Travel>(travel_->selected());
    const auto& stops = map_->trip().stops();
    ++question_;
    navigator_.forget();
    if (travel == Travel::line || file_.empty()) { go_straight({}); return; }
    if (stops.size() < 2) { go_straight(stops.empty() ? L"Click the map for the start." : map_->wantsStart ? L"Now click the start, or search for it." : L"Now click where to go, or search for it."); return; }
    const auto* region = navigator_.region(stops);
    if (!region) { go_straight(L"These stops are too far apart to walk or cycle."); return; }
    if (making_ && !navigator_.ready(*region)) {
        const auto& p = *making_;
        go_straight(p.state == Navigator::State::downloading ? std::format(L"Getting the roads: {} of {}", size_text(p.done), size_text(p.total)) :
            std::format(L"Preparing the roads: {} %", p.done), L"Stop");
        return;
    }
    if (!navigator_.ready(*region)) {
        go_straight(online_ ? L"This needs the roads of " + region->name + L"." : L"Start Atlas online to get the roads of " + region->name + L".",
            online_ ? std::format(L"{}, {} MB", navigator_.has_engine() ? L"Get the roads" : L"Get Valhalla and the roads", navigator_.megabytes(*region)) : std::wstring{});
        return;
    }
    say_way(L"Finding the way\u2026");
    navigator_.find(*region, stops, travel, [&app = application(), show = lifetime_.guard([this](std::uint64_t question, std::shared_ptr<Navigator::Answer> answer) {
        using Outcome = Navigator::Outcome;
        if (question != question_) { return; }
        if (answer->outcome != Outcome::found) {
            go_straight(answer->outcome == Outcome::no_road ? L"There is no road near one of the stops." : answer->outcome == Outcome::no_way ? L"There is no way between these stops." : L"The way could not be found.");
            announce(automation_provider(), way_->text(), L"way");
            return;
        }
        map_->set_route(std::move(answer->route));
        say_way(std::format(L"{}, {}", distance_text(map_->route().kilometers()), time_text(map_->route().seconds())));
        announce(automation_provider(), way_->text(), L"way");
        if (panel_ == Panel::trip) { list_stops(chosen_stop()); }
    }), question = question_](Navigator::Answer answer) {
        app.post([show, question, answer = std::make_shared<Navigator::Answer>(std::move(answer))]() mutable { show(question, std::move(answer)); });
    });
}

// Downloads and prepares the roads around the stops, or stops that.
void Atlas::get_roads() {
    if (making_) { navigator_.stop(); return; }
    const auto* region = navigator_.region(map_->trip().stops());
    if (!region || !online_) { return; }
    making_ = {Navigator::State::downloading, 0, std::uint64_t{navigator_.megabytes(*region)} * 1'000'000};
    navigator_.prepare(*region, [&app = application(), report = lifetime_.guard([this](Navigator::Progress p) {
        using State = Navigator::State;
        const bool working = p.state == State::downloading || p.state == State::preparing;
        making_ = working ? std::optional{p} : std::nullopt;
        if (!working && panel_ == Panel::offline) { list_areas(); }
        find_way();
        if (working) { return; }
        const auto* trouble = p.state == State::missing ? L"The roads did not arrive. Try again later." : p.state == State::broken ? L"The roads could not be prepared on this computer." :
            p.state == State::unsaved ? L"There is not enough room on your disk for the roads." : nullptr;
        if (trouble) { say_way(trouble, std::wstring{guided_ ? guide_->name() : std::wstring_view{}}); }
        announce(automation_provider(), way_->text(), L"way");
    })](Navigator::Progress p) { app.post([report, p]() mutable { report(p); }); });
    find_way();
}

// A new start or a new end, as a menu or a search result asks.
void Atlas::direct(Stop stop, bool start) {
    const auto count = map_->trip().stops().size();
    const bool waiting = map_->wantsStart && count == 1;
    map_->edit([&](Trip& trip) {
        if (count >= 2 || (waiting && !start)) { trip.remove(start ? 0 : count - 1); }
        trip.add(std::move(stop));
        if (start) { trip.move(trip.stops().size() - 1, 0); }
        // Without a start, the next stop is it.
        map_->wantsStart = !start && trip.stops().size() == 1;
    });
    display(Panel::trip);
    if (static_cast<Travel>(travel_->selected()) == Travel::line) { set_travel(Travel::walk); }
    find_way();
}

void Atlas::message(const std::wstring& what) { MessageBoxW(hwnd(), what.c_str(), L"Composia Atlas", MB_OK | MB_ICONWARNING); }

void Atlas::export_trip(std::filesystem::path path) {
    if (path.empty()) { path = choose_trip(hwnd(), true); }
    if (!path.empty() && !write_file(path, write_gpx(map_->trip()))) { message(L"The trip could not be saved there."); }
}

void Atlas::import_trip(std::filesystem::path path) {
    if (path.empty()) { path = choose_trip(hwnd(), false); }
    if (path.empty()) { return; }
    auto trip = read_gpx(read_file(path));
    if (trip.empty()) { message(L"This file has no route that Atlas can read."); return; }
    map_->mark({});
    map_->set_trip(std::move(trip));
    display(Panel::trip);
    map_->show_trip(sheetLeft + sheet_width() - railWidth);
}

// What someone would want to do with the point under the pointer.
void Atlas::map_menu(const ContextMenuEvent& e, Point p) {
    const auto under = map_->stop_at(e.position);
    std::vector<std::pair<std::wstring, std::function<void()>>> choices;
    if (!under) { choices.emplace_back(L"Add stop here", [this, p] { map_->add_stop(p); }); }
    else {
        choices.emplace_back(L"Remove " + map_->trip().stops()[*under].label(), [this, under] { map_->edit([&](Trip& trip) { trip.remove(*under); }); });
    }
    if (!file_.empty()) {
        const auto* place = map_->near_place(p);
        const Stop here = under ? map_->trip().stops()[*under] : place ? Stop{place->at, place->name} : Stop{p, {}};
        choices.emplace_back(L"Directions from here", [this, here] { direct(here, true); });
        choices.emplace_back(L"Directions to here", [this, here] { direct(here, false); });
    }
    choices.emplace_back(L"Center here", [this, p] { map_->center(p); });
    choices.emplace_back(L"Copy " + position_text(p), [this, text = position_text(p)] {
        if (!OpenClipboard(hwnd())) { return; }
        const auto close = wil::scope_exit([] { CloseClipboard(); });
        const auto bytes = (text.size() + 1) * sizeof(wchar_t);
        wil::unique_hglobal memory{GlobalAlloc(GMEM_MOVEABLE, bytes)};
        if (!memory) { return; }
        std::memcpy(GlobalLock(memory.get()), text.c_str(), bytes);
        GlobalUnlock(memory.get());
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, memory.get())) { memory.release(); }   // Windows owns it now.
    });
    ui::Items items{choices.size(), [choices](std::size_t i) { return choices[i].first; }};
    items.command = [choices](std::size_t i) { return std::make_shared<ui::Command>(choices[i].second); };
    if (!menu_) {
        menu_ = std::make_unique<ui::ContextMenu>(L"Map", items, 36.f, 300.f, 270.f);
        menu_->set_row_renderer(menu_row);
    } else { menu_->set_items(items); }
    menu_->set_tokens(palette(application().appearance()));
    menu_->show(*this, *map_, e);
}

// ---- Between runs

void Atlas::keep() {
    if (file_.empty()) { return; }
    Kept kept{map_->trip(), {}, {}, map_->view, wanted_, offered_, static_cast<Travel>(travel_->selected())};
    const auto& places = map_->world.places;
    for (const auto& place : places) { if (place.saved) { kept.saved.push_back({place.at, place.name}); } }
    for (const auto id : recent_) { kept.recent.push_back({places[id].at, places[id].name}); }
    // A worker writes, after the write before it has finished.
    writer_ = std::jthread{[file = file_, bytes = write_kept(kept)] {
        if (!write_file(file, bytes)) { OutputDebugStringW(L"Atlas could not keep its state.\n"); }
    }};
}

void Atlas::restore() {
    if (file_.empty()) { return; }
    const auto kept = read_kept(read_file(file_));
    auto& places = map_->world.places;
    // The same name can be a city and a country, or two cities.
    const auto find = [&](const Stop& stop) {
        const auto found = std::ranges::find_if(places, [&](const Place& p) { return p.name == stop.name && distance(p.at, stop.at) < 5; });
        return found == places.end() ? std::optional<std::size_t>{} : static_cast<std::size_t>(found - places.begin());
    };
    for (const auto& stop : kept.saved) {
        if (const auto id = find(stop)) { places[*id].saved = true; }
        else { places.push_back({stop.at, 11, stop.label(), L"Pin", true}); }
    }
    for (const auto& stop : kept.recent) {
        const auto id = find(stop);
        recent_.push_back(id ? *id : places.size());
        if (!id) { places.push_back({stop.at, 11, stop.label(), L"Pin"}); }
    }
    if (kept.view) { map_->view.center = kept.view->center; map_->view.zoom = kept.view->zoom; }
    if (kept.layer != wanted_) { show_layer(kept.layer); }
    offered_ = kept.offered;
    set_travel(kept.travel);
    if (!kept.trip.empty()) { map_->set_trip(kept.trip); }
}

void Atlas::go() {
    display(Panel::places);
    if (matches_.empty()) { return; }
    if (results_->selected() == 0) { map_->locate(spot(matches_.front())); }
    results_->go_to(0);
    focus_element(*results_);
}

// Everything by that name, the best first: what Atlas labels itself, the towns of the world, and
// the streets in downloaded areas or seen before.
void Atlas::look_up(const std::wstring& query) {
    const auto wanted = fold(query);
    const auto& places = map_->world.places;
    const auto& center = map_->view.center;
    while (plain_.size() < places.size()) { plain_.push_back(fold(places[plain_.size()].name)); }
    std::vector<std::pair<float, std::size_t>> rated;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const auto& place = places[i];
        if (place.rank == 11 && (!place.saved || std::ranges::contains(matches_, i))) { continue; }
        const auto fits = match(plain_[i], wanted);
        if (!fits) { continue; }
        // A low guess from the rank of a city. The towns of the world know its people.
        const double people = place.country.empty() ? 5e7 : place.rank == 11 ? streetPeople : std::exp2(20. - place.rank);
        rated.emplace_back(rate(*fits, people, distance(place.at, center)) + (place.saved ? 100.f : 0.f), i);
    }
    const auto add = [&](std::vector<Found> found) {
        for (auto& hit : found) {
            Place place{hit.at, hit.town ? 10u : 11u, std::move(hit.name), hit.where.empty() ? std::wstring{L"Pin"} : std::move(hit.where)};
            // The same town can come from two places, and a bookmark has its whole label for a name.
            const auto known = std::ranges::find_if(rated, [&](const auto& other) {
                const auto& there = spot(other.second);
                return (there.name == place.name || there.name == place.label()) && distance(there.at, place.at) < (hit.town ? 15 : 2);
            });
            if (known != rated.end()) { known->first = std::max(known->first, hit.score); continue; }
            rated.emplace_back(hit.score, firstFound + found_.size());
            found_.push_back(std::move(place));
        }
    };
    add(gazetteer_.search(query, center));
    if (offline_) { add(offline_->search(query, center)); }
    std::ranges::stable_sort(rated, std::ranges::greater{}, [](const auto& r) { return r.first; });
    for (const auto& [score, id] : rated) { matches_.push_back(id); }
}

// What was found becomes a pin of its own, which bookmarks and recent places can keep.
std::size_t Atlas::adopt(std::size_t found) {
    auto& places = map_->world.places;
    Place pin{spot(found).at, 11, spot(found).label(), L"Pin"};
    const auto known = std::ranges::find_if(places, [&](const Place& p) { return p.rank == 11 && p.name == pin.name && distance(p.at, pin.at) < 1; });
    if (known != places.end()) { return static_cast<std::size_t>(known - places.begin()); }
    places.push_back(std::move(pin));
    return places.size() - 1;
}

void Atlas::filter(std::optional<std::size_t> keep) {
    const auto query = search_->text();
    // Enter may already have handled this edit before the posted text change.
    if (!keep && lastQuery_ == query) { return; }
    lastQuery_ = query;
    auto& places = map_->world.places;
    matches_.clear();
    found_.clear();
    if (const auto pin = coordinates(query); panel_ == Panel::places && pin) {
        const auto name = std::format(L"{:.6f}, {:.6f}", latitude(pin->y), pin->x - 180);
        const auto found = std::ranges::find(places, name, &Place::name);
        if (found != places.end()) {
            matches_.push_back(static_cast<std::size_t>(found - places.begin()));
        } else {
            // Reuse an unsaved coordinate while the query is being edited.
            const auto slot = std::ranges::find_if(places, [&](const Place& p) { return p.rank == 11 && !p.saved && !std::ranges::contains(recent_, static_cast<std::size_t>(&p - places.data())); });
            plain_.resize(std::min(plain_.size(), static_cast<std::size_t>(slot - places.begin())));
            matches_.push_back(static_cast<std::size_t>(slot - places.begin()));
            const Place result{*pin, 11, name, L"Pin"};
            if (slot == places.end()) { places.push_back(result); }
            else { *slot = result; }
        }
    }
    if (panel_ == Panel::places && !query.empty()) { look_up(query); }
    else for (std::size_t i = 0; i < places.size(); ++i) {
        if (panel_ == Panel::recent) { matches_ = recent_; break; }
        if (panel_ == Panel::saved) { if (places[i].saved) { matches_.push_back(i); } continue; }
        if (panel_ == Panel::cities || panel_ == Panel::countries) {
            if (places[i].rank != 11 && places[i].country.empty() == (panel_ == Panel::countries)) { matches_.push_back(i); }
            continue;
        }
        if (places[i].rank != 11 || places[i].saved) { matches_.push_back(i); }
    }
    if (panel_ != Panel::recent && query.empty()) {
        std::stable_partition(matches_.begin(), matches_.end(), [&](auto i) { return places[i].saved; });
    }
    arrange_results();
    ui::Items items{matches_.size(), [this](std::size_t i) {
        const auto& shown = spot(matches_[i]);
        return (shown.saved ? L"★ " : L"") + shown.label();
    }};
    if (keep) {
        const auto it = std::ranges::find(matches_, *keep);
        if (it != matches_.end()) {
            const auto row = static_cast<std::size_t>(it - matches_.begin());
            results_->replace_items(std::move(items), row);
            results_->reveal(row);
            return;
        }
    }
    if (save_->focused()) {
        if (matches_.empty()) { focus_element(*search_); }
        else { focus_element(*results_); }
    }
    results_->set_items(std::move(items));
    save_->set_enabled(false);
}

void Atlas::bookmark() {
    if (const auto row = results_->selected()) {
        auto id = matches_[*row];
        if (id >= firstFound) { id = adopt(id); }
        auto& place = map_->world.places[id];
        place.saved = !place.saved;
        filter(id);
        map_->refresh();
        pause_.start(std::chrono::seconds{1});
    }
}

void Atlas::on_paint() {
    ElementWindow::on_paint();
    if (hwnd() && !IsIconic(hwnd())) { application().render([this] { map_->render(); }); }
}

void Atlas::on_appearance_changed() {
    const auto& look = application().appearance();
    const auto t = palette(look);
    set_dark_title_bar(look.dark);
    set_dark_tooltips(look.dark);
    static_cast<ui::StyleScope&>(elements().root()).set_tokens(t);
    elements().set_background(std::nullopt);
    auto style = search_->options();
    const auto rgb = [](unsigned color) { return RGB(GetBValue(color), GetGValue(color), GetRValue(color)); };
    style.foreground = rgb(t.foreground);
    style.background = rgb(t.background);
    style.selectionColor = rgb(t.accent);
    style.selectedTextColor = rgb(t.accentForeground);
    style.placeholderColor = rgb(look.highContrast ? t.foreground : look.dark ? 0xB4BCC4 : 0x5F6D75);
    search_->set_style(style);
    for (const auto& text : labels_) {
        auto words = text->style();
        words.foreground = t.foreground;
        text->set_style(std::move(words));
    }
    if (layer_ == Layer::drawn) { show_layer(wanted_); }   // In the colors of the new theme.
    map_->refresh();
}

std::optional<LRESULT> Atlas::on_message(UINT message, WPARAM w, LPARAM l) {
    if (message == WM_LBUTTONDOWN && elements().hit_test(pointer_position(l)) == search_.get()) {
        display(Panel::places);
    }
    if (message == Tiles::ready) { map_->arrived(); return 0; }
    if (message == WM_DESTROY && map_ && map_->source) { map_->source->stop(); }
    if (message == WM_GETMINMAXINFO && hwnd()) {
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(720, dpi(), 96), MulDiv(480, dpi(), 96)};
        return 0;
    }
    return ElementWindow::on_message(message, w, l);
}
}
