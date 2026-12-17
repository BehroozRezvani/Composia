#include "Atlas.hpp"
#include <composia/Application.hpp>
#include <composia/TextLayout.hpp>
#include <format>

using namespace composia;
namespace ui = composia::controls;
using Kind = ElementLayout::Kind;

namespace atlas {
namespace {
void text(ScopedSurfaceDraw& draw, std::wstring_view value, float size, unsigned color, float x, float y) {
    TextLayout label(draw.text_factory().get(), value, size, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    label.resize(600, size * 2);
    draw.context()->DrawTextLayout({x, y}, label.layout().get(), draw.solid_brush(color));
}

class Heading final : public Element {
public:
    explicit Heading(const Map& map) : map_(map) { set_preferred_size({0, 68}); }
    void paint(ScopedSurfaceDraw& d) override {
        const auto t = ui::StyleTokens::from(host_window()->application().appearance());
        text(d, L"Atlas", 27, t.foreground, 0, 0);
        text(d, L"Find a city or country", 14, t.foreground, 0, 45);
        const auto& v = map_.view;
        const float x = bounds().width - 98, y = 6, scale = 96.f / 360;
        auto* dc = d.context().get();
        // Only the viewport outline moves when panning.
        const auto generation = host_window()->application().graphics().generation();
        if (!overview_ || generation != generation_ || dpi_ != host_window()->dpi() ||
            land_ != t.border || water_ != t.hover) {
            wil::com_ptr<ID2D1BitmapRenderTarget> target;
            THROW_IF_FAILED(dc->CreateCompatibleRenderTarget(D2D1::SizeF(96, 48), target.put()));
            auto* land = d.solid_brush(t.border);
            auto* water = d.solid_brush(t.hover);
            target->BeginDraw();
            target->Clear(D2D1::ColorF(t.hover));
            map_.world.draw(*target.get(), {}, scale, {96, 48}, land, water);
            THROW_IF_FAILED(target->EndDraw());
            THROW_IF_FAILED(target->GetBitmap(overview_.put()));
            generation_ = generation;
            dpi_ = host_window()->dpi();
            land_ = t.border;
            water_ = t.hover;
        }
        dc->DrawBitmap(overview_.get(), {x, y, x + 96, y + 48});
        const auto a = v.at({}), b = v.at({v.size.width, v.size.height});
        dc->DrawRectangle({x + std::max(0.f, a.x) * scale, y + std::max(0.f, a.y) * scale,
                           x + std::min(360.f, b.x) * scale, y + std::min(180.f, b.y) * scale},
                          d.solid_brush(t.accent), 2);
    }
private:
    const Map& map_;
    wil::com_ptr<ID2D1Bitmap> overview_;
    std::uint64_t generation_{};
    unsigned dpi_{}, land_{}, water_{};
};

class Status final : public Element {
public:
    explicit Status(const Map& map) : map_(map) { set_preferred_size({0, 57}); }
    void paint(ScopedSurfaceDraw& d) override {
        const auto t = ui::StyleTokens::from(host_window()->application().appearance());
        text(d, map_.summary(), 16, t.foreground, 0, 4);
        text(d, std::format(L"{:.1f}×   ·   Click to add stops", map_.view.zoom), 13, t.foreground, 0, 32);
    }
private:
    const Map& map_;
};

void button(ScopedSurfaceDraw& d, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
    const auto b = c.bounds();
    D2D1_ROUNDED_RECT box{{1, 1, b.width - 1, b.height - 1}, 6, 6};
    const bool hover = s.hovered && !s.disabled;
    const bool active = s.selected || s.pressed || (hover && t.hover == t.pressed);
    d.context()->FillRoundedRectangle(box, d.solid_brush(active ? t.accent : hover ? t.pressed : t.hover));
    if (t.hover == t.background) { d.context()->DrawRoundedRectangle(box, d.solid_brush(t.border)); }
    if (s.focusVisible) { d.context()->DrawRoundedRectangle(box, d.solid_brush(t.focus), 2); }
    const auto color = s.disabled ? t.disabled : active ? t.accentForeground : t.foreground;
    TextLayout label(d.text_factory().get(), c.name(), 14, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    label.resize(b.width, b.height);
    THROW_IF_FAILED(label.layout()->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
    THROW_IF_FAILED(label.layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
    d.context()->DrawTextLayout({0, 0}, label.layout().get(), d.solid_brush(color));
}
}

Atlas::Atlas(Application& app)
    : ElementWindow(app, L"Composia Atlas", 1120, 664,
          std::make_shared<Element>(ElementLayout{Kind::flex, layout::Axis::horizontal})),
      map_(std::make_shared<Map>(app)), rail_(std::make_shared<ui::StyleScope>(std::nullopt,
          ElementLayout{.kind=Kind::flex, .gap=6, .padding=layout::Insets::all(14)})),
      search_(std::make_shared<TextBox>(TextBox::Options{.name=L"Find a city or country", .maxLength=96})),
      results_(std::make_shared<ui::List>(L"Places", ui::Items{}, 34, 64)),
      save_(std::make_shared<ui::Button>(L"Bookmark", [this] { bookmark(); })) {
    elements().root().add(rail_);
    elements().root().add(map_);
    rail_->set_preferred_size({274, 0});
    const auto heading = std::make_shared<Heading>(*map_);
    const auto status = std::make_shared<Status>(*map_);
    rail_->add(heading);
    search_->set_preferred_size({0, 36});
    rail_->add(search_);
    results_->set_flex_grow(1);
    results_->set_row_renderer([](ScopedSurfaceDraw& d, std::size_t, std::wstring_view name, Size size,
                                  ui::State s, const ui::StyleTokens& t) {
        const D2D1_RECT_F r{1, 1, size.width - 1, size.height - 1};
        if (s.selected || s.hovered) { d.context()->FillRectangle(r, d.solid_brush(s.selected ? t.accent : t.hover)); }
        text(d, name, 14, s.selected ? t.accentForeground : t.foreground, 7, 6);
        if (s.focusVisible) { d.context()->DrawRectangle(r, d.solid_brush(t.focus), 2); }
    });
    rail_->add(results_);
    auto row = [this](std::initializer_list<std::shared_ptr<ui::Control>> items) {
        auto bar = std::make_shared<Element>(ElementLayout{Kind::flex, layout::Axis::horizontal, 4});
        for (const auto& item : items) {
            item->set_preferred_size({0, 34});
            item->set_flex_grow(1);
            item->set_renderer(button);
            bar->add(item);
        }
        rail_->add(bar);
    };
    auto labels = std::make_shared<ui::Toggle>(L"Names", true);
    auto borders = std::make_shared<ui::Toggle>(L"Borders", true);
    row({save_, labels, borders});
    row({std::make_shared<ui::Button>(L"Zoom out", [this] { map_->zoom(0.5f); }),
         std::make_shared<ui::Button>(L"World", [this] { map_->fit(); }),
         std::make_shared<ui::Button>(L"Zoom in", [this] { map_->zoom(2); })});
    rail_->add(status);
    row({std::make_shared<ui::Button>(L"Add stop", [this] { map_->add_stop(map_->view.center); }),
         std::make_shared<ui::Button>(L"Undo", [this] { map_->pop(); }),
         std::make_shared<ui::Button>(L"Clear", [this] { map_->clear(); })});
    map_->changed = [heading, status] { heading->invalidate(); status->invalidate(); };
    connections_.push_back(labels->on_change([this](bool value) { map_->names = value; map_->refresh(); }));
    connections_.push_back(borders->on_change([this](bool value) { map_->borders = value; map_->refresh(); }));
    connections_.push_back(search_->on_text_changed([this] { filter(); }));
    connections_.push_back(results_->on_selection([this](auto i) {
        save_->set_enabled(i.has_value());
        if (i) { map_->locate(map_->world.places[matches_[*i]]); }
    }));
    connections_.push_back(on_key_preview([this](const KeyEvent& e) {
        if (e.alt) { return false; }
        if (e.control && e.key == 'F') { focus_element(*search_); search_->select(0, -1); return true; }
        if (!e.control && search_->focused() && (e.key == VK_RETURN || e.key == VK_DOWN) && !search_->composing()) {
            filter();
            if (!matches_.empty()) { results_->select(0); focus_element(*results_); }
            return true;
        }
        return false;
    }));
    on_appearance_changed();
    filter();
}

void Atlas::filter(std::optional<std::size_t> keep) {
    const auto query = search_->text();
    auto& places = map_->world.places;
    matches_.clear();
    for (std::size_t i = 0; i < places.size(); ++i) {
        const auto& name = places[i].name;
        if (query.empty() || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE |
            NORM_IGNORENONSPACE, name.c_str(), -1, query.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0) {
            matches_.push_back(i);
        }
    }
    std::stable_partition(matches_.begin(), matches_.end(), [&](auto i) { return places[i].saved; });
    ui::Items items{matches_.size(), [this](std::size_t i) {
        const auto& place = map_->world.places[matches_[i]];
        return (place.saved ? L"★ " : L"") + place.label();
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
    results_->set_items(std::move(items));
    save_->set_enabled(false);
}

void Atlas::bookmark() {
    if (const auto row = results_->selected()) {
        const auto id = matches_[*row];
        auto& place = map_->world.places[id];
        place.saved = !place.saved;
        filter(id);
        map_->refresh();
    }
}

void Atlas::on_paint() {
    ElementWindow::on_paint();
    if (hwnd() && !IsIconic(hwnd())) { application().render([this] { map_->render(); }); }
}

void Atlas::on_appearance_changed() {
    const auto& look = application().appearance();
    const auto t = ui::StyleTokens::from(look);
    set_dark_title_bar(look.dark);
    rail_->set_tokens(t);
    elements().set_background(t.background);
    auto style = search_->options();
    const auto rgb = [](unsigned color) { return RGB(GetBValue(color), GetGValue(color), GetRValue(color)); };
    style.foreground = rgb(t.foreground);
    style.background = rgb(t.hover);
    style.selectionColor = rgb(t.accent);
    style.selectedTextColor = rgb(t.accentForeground);
    search_->set_style(style);
    map_->refresh();
}

std::optional<LRESULT> Atlas::on_message(UINT message, WPARAM w, LPARAM l) {
    if (message == WM_GETMINMAXINFO && hwnd()) {
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {MulDiv(640, dpi(), 96), MulDiv(480, dpi(), 96)};
        return 0;
    }
    return ElementWindow::on_message(message, w, l);
}
}
