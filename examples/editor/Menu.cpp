#include "Menu.hpp"
#include <composia/Application.hpp>
#include <algorithm>
#include <cmath>

using namespace composia;

namespace editor {
namespace {
constexpr float rowHeight = 32, edge = 4, checkColumn = 34;

// Fills a row to notice the pointer resting on it. The row itself keeps the input.
class Hover final : public Element {
public:
    explicit Hover(std::function<void(bool)> changed) : changed_(std::move(changed)) {}
private:
    void on_hover_changed(bool inside) override { changed_(inside); }
    std::function<void(bool)> changed_;
};
}

std::wstring without_access_key(std::wstring_view label) {
    std::wstring text;
    for (std::size_t i = 0; i < label.size(); ++i) {
        if (label[i] == L'&' && i + 1 < label.size()) { ++i; }
        text += label[i];
    }
    return text;
}

wchar_t access_key(std::wstring_view label) noexcept {
    for (std::size_t i = 0; i + 1 < label.size(); ++i) {
        if (label[i] != L'&') { continue; }
        if (label[++i] != L'&') { return static_cast<wchar_t>(std::towupper(label[i])); }
    }
    return 0;
}

Menu::~Menu() {
    keys_.disconnect();
    closing_.disconnect();
    activation_.disconnect();
    child_.reset();
    if (!window_) { return; }
    // The menu can go while one of its own rows is running.
    if (window_->is_open()) { window_->close(); }
    auto& app = window_->application();
    app.retire(std::move(window_));
}

void Menu::show(ElementWindow& owner, layout::Rect anchor, std::wstring name, std::vector<MenuEntry> entries, bool keyboard) {
    if (entries.empty() || !owner.hwnd()) { return; }
    if (is_open()) { window_->close(); }
    entries_ = std::move(entries);
    opened_.reset();
    hovered_.reset();
    if (!window_ || window_->owner_hwnd() != GetAncestor(owner.hwnd(), GA_ROOT)) {
        keys_.disconnect();
        closing_.disconnect();
        if (window_) { owner.application().retire(std::move(window_)); }
        scope_ = std::make_shared<ui::StyleScope>(theme_.tokens,
            ElementLayout{.kind = ElementLayout::Kind::overlay, .padding = {0, edge, 0, edge}});
        list_ = std::make_shared<ui::List>(name, ui::Items{}, rowHeight, 400.f, ui::ListRole::menu);
        list_->set_row_renderer([this, labels = std::vector<Label>{}, access = std::vector<Label>{}](ScopedSurfaceDraw& draw, std::size_t row,
            std::wstring_view text, layout::Size size, ui::State s, const ui::StyleTokens& t) mutable {
            if (labels.size() < 3 * entries_.size()) { labels.resize(3 * entries_.size()); }
            const auto& entry = entries_[row];
            const bool lit = entry.enabled && (s.selected || s.hovered || s.pressed || opened_ == row);
            const auto ink = !entry.enabled ? t.disabled : lit && theme_.contrast ? t.accentForeground : t.foreground;
            auto* dc = draw.context().get();
            const D2D1_ROUNDED_RECT face{{edge, 1, size.width - edge, size.height - 1}, 4, 4};
            if (lit) { dc->FillRoundedRectangle(face, draw.solid_brush(theme_.contrast ? t.accent : t.foreground, theme_.contrast ? 1.f : .07f)); }
            const float font = 14 * theme_.scale;
            if (entry.checked.value_or(false)) {
                constexpr wchar_t mark[]{glyph::check, 0};
                labels[3 * row].draw(draw, mark, {edge, 0, checkColumn - edge, size.height}, ink, {.size = 12, .icon = true, .align = Label::Align::center});
            }
            const layout::Rect box{checkColumn, 0, size.width - checkColumn - 16, size.height};
            labels[3 * row + 1].draw(draw, text, box, ink, {.size = font});
            if (const auto mark = entry.label.find(L'&'); s.focusVisible && mark != entry.label.npos) {
                // Underline the access key for someone using the keyboard.
                auto* factory = draw.text_factory().get();
                const auto from = text_width(factory, text.substr(0, mark), font), to = text_width(factory, text.substr(0, mark + 1), font);
                const float y = size.height / 2 + font * .62f;
                dc->FillRectangle({box.x + from, y, box.x + to, y + 1}, draw.solid_brush(ink));
            }
            constexpr wchar_t arrow[]{glyph::right, 0};
            labels[3 * row + 2].draw(draw, entry.children.empty() ? std::wstring_view{entry.keys} : arrow, box,
                entry.enabled && !lit ? theme_.muted : ink, {.size = entry.children.empty() ? 12 * theme_.scale : 10,
                .icon = !entry.children.empty(), .align = Label::Align::right});
        });
        activation_ = list_->on_activate([this](std::size_t row) { choose(row); });
        scope_->add(list_);
        PopupWindow::Options options;
        options.background = theme_.layer;
        options.menu = true;
        window_ = std::make_unique<PopupWindow>(owner, scope_, name, options);
        keys_ = window_->on_key_preview([this](const KeyEvent& e) { return key(e); });
        closing_ = window_->on_closed([this](PopupWindow::CloseReason reason) {
            if (child_) { child_->close(); }
            if (closed) { closed(reason); }
        });
        delay_.emplace(owner.application(), [this] {
            if (hovered_ && hovered_ != opened_ && is_open()) {
                if (child_) { child_->close(); }
                if (!entries_[*hovered_].children.empty()) { open_child(*hovered_, false); }
            }
        });
    }
    // The popup is reused, so its name has to follow the menu it shows now.
    SetWindowTextW(window_->hwnd(), name.c_str());
    auto description = *list_->accessibility();
    description.name = std::move(name);
    list_->set_accessibility(std::move(description));
    scope_->set_tokens(theme_.tokens);
    window_->set_background(theme_.layer);
    window_->set_dark(theme_.dark);
    ui::Items items{entries_.size(), [this](std::size_t i) { return without_access_key(entries_[i].label); }};
    items.command = [this](std::size_t i) {
        auto command = std::make_shared<ui::Command>([] {});
        command->enabled.set(entries_[i].enabled);
        return command;
    };
    items.separator = [this](std::size_t i) { return entries_[i].label.empty(); };
    items.accelerator = [this](std::size_t i) { return entries_[i].keys; };
    items.checked = [this](std::size_t i) { return entries_[i].checked; };
    items.content = [this](std::size_t i) { return std::make_shared<Hover>([this, i](bool inside) { hover(i, inside); }); };
    const float row = std::ceil(rowHeight * theme_.scale);
    items.height = [this, row](std::size_t i) { return entries_[i].label.empty() ? ui::List::separatorHeight : row; };
    float width = 0, height = 2 * edge;
    auto* factory = owner.application().graphics().text_factory().get();
    for (const auto& entry : entries_) {
        const auto keys = text_width(factory, entry.keys, 12 * theme_.scale);
        width = std::max(width, text_width(factory, without_access_key(entry.label), 14 * theme_.scale) + (keys > 0 ? keys + 36 : 24));
        height += entry.label.empty() ? ui::List::separatorHeight : row;
    }
    width = std::clamp(width + checkColumn + 20, 180.f, 480.f);
    list_->set_items(std::move(items));
    list_->set_preferred_size({width, height - 2 * edge});
    const float scale = owner.scale();
    RECT screen{std::lround(anchor.x * scale), std::lround(anchor.y * scale), std::lround((anchor.x + anchor.width) * scale),
        std::lround((anchor.y + anchor.height) * scale)};
    MapWindowPoints(owner.hwnd(), nullptr, reinterpret_cast<POINT*>(&screen), 2);
    if (parent_) { window_->show_at({screen.right, screen.top}, {width, height}); }
    else if (anchor.width <= 0) { window_->show_at({screen.left, screen.top}, {width, height}); }
    else { window_->show_below(screen, {width, height}); }
    if (!is_open()) { return; }
    window_->focus_element(*list_);
    if (keyboard) { list_->navigate({VK_HOME, true}); }
}

void Menu::close() {
    if (delay_) { delay_->stop(); }
    if (child_) { child_->close(); }
    if (is_open()) { window_->close(); }
}

void Menu::hover(std::size_t row, bool inside) {
    if (!inside || !delay_) { return; }
    hovered_ = row;
    if (row == opened_ && child_ && child_->is_open()) { delay_->stop(); return; }
    // Moving diagonally to an open submenu crosses other rows. Windows waits as long.
    UINT wait = 400;
    SystemParametersInfoW(SPI_GETMENUSHOWDELAY, 0, &wait, 0);
    delay_->start(std::chrono::milliseconds{std::clamp(wait, 1u, 1000u)});
}

void Menu::open_child(std::size_t row, bool keyboard) {
    if (!entries_[row].enabled || !is_open()) { return; }
    if (!child_) {
        child_ = std::make_unique<Menu>(theme_, this);
        child_->closed = [this](PopupWindow::CloseReason) {
            if (const auto open = std::exchange(opened_, std::nullopt); open && is_open()) { list_->refresh(*open); }
        };
    }
    const auto b = list_->viewport_bounds();
    const auto r = list_->row_bounds(row);
    opened_ = row;
    list_->refresh(row);
    child_->show(*window_, {b.x + edge, b.y + r.y - static_cast<float>(list_->scroll_offset()) - edge, b.width - 2 * edge, r.height},
        without_access_key(entries_[row].label), entries_[row].children, keyboard);
}

void Menu::choose(std::size_t row) {
    if (row >= entries_.size() || !entries_[row].enabled || entries_[row].label.empty()) { return; }
    if (!entries_[row].children.empty()) { open_child(row, true); return; }
    auto& top = root();
    const auto id = entries_[row].id;
    // Copy the handler. It can open this menu again or destroy it with its window.
    const auto run = top.chosen;
    top.close();
    if (run) { run(id); }
}

bool Menu::key(const KeyEvent& e) {
    if (!e.down || e.control || e.alt) { return false; }
    const auto row = list_->current();
    if (e.key == VK_RIGHT && row && !entries_[*row].children.empty()) { open_child(*row, true); return true; }
    if (e.key == VK_LEFT && parent_) { close(); return true; }
    if (e.key == VK_LEFT || e.key == VK_RIGHT) {
        const auto step = root().sideways;
        if (step) { step(e.key == VK_RIGHT); }
        return true;
    }
    if (e.key == VK_MENU || e.key == VK_F10) { root().close(); return true; }
    // A letter runs the command with that access key.
    if ((e.key >= 'A' && e.key <= 'Z') || (e.key >= '0' && e.key <= '9')) {
        const auto match = std::ranges::find_if(entries_, [&](const MenuEntry& m) { return m.enabled && access_key(m.label) == e.key; });
        if (match != entries_.end()) { choose(static_cast<std::size_t>(match - entries_.begin())); }
        return true;
    }
    return false;
}
}
