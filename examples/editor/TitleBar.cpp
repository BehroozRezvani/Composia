#include "TitleBar.hpp"
#include <composia/ElementWindow.hpp>
#include <algorithm>
#include <cmath>

using namespace composia;

namespace editor {
namespace {
constexpr float iconWidth = 44, captionWidth = 46, stepWidth = 28, addWidth = 36, dragWidth = 48, widest = 240, narrowest = 104, closeSize = 24;

std::shared_ptr<ui::Button> tool(const Theme& theme, std::wstring name, wchar_t icon, std::function<void()> action, ButtonLook look = {}) {
    auto button = std::make_shared<ui::Button>(name, std::move(action));
    look.icon = icon;
    button->set_renderer(button_renderer(&theme, look));
    button->set_tooltip(std::move(name));
    button->set_focus_on_press(false);
    return button;
}
}

Tab::Tab(const Theme& theme) : Control(L"Untitled", UIA_TabItemControlTypeId, {ElementLayout::Kind::canvas}), theme_(theme), title_(L"Untitled") {
    set_focus_on_press(false);
    set_focusable(false);
    observe_layout();
    close_ = std::make_shared<ui::Button>(L"Close tab", [this] { if (bar_) { bar_->actions_.close(*this); } });
    close_->set_focusable(false);
    close_->set_focus_on_press(false);
    close_->set_preferred_size({closeSize, closeSize});
    close_->set_renderer([this, label = Label{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        // The dot marks unsaved changes until the pointer reaches the tab.
        const bool dot = modified_ && !hovered();
        if (!dot && !active_ && !hovered()) { return; }
        const auto b = c.bounds();
        if (s.hovered || s.pressed) {
            draw.context()->FillRoundedRectangle({{0, 0, b.width, b.height}, 4, 4}, draw.solid_brush(t.foreground, s.pressed ? .05f : .1f));
        }
        const wchar_t text[]{dot ? glyph::dot : glyph::close, 0};
        label.draw(draw, text, {0, 0, b.width, b.height}, t.foreground, {.size = dot ? 12.f : 9.f, .icon = !dot, .align = Label::Align::center});
    });
    add(close_);
    describe();
}

void Tab::describe() {
    auto a = *accessibility();
    a.name = title_;
    a.itemStatus = modified_ ? L"Modified" : L"";
    a.selected = active_;
    a.select = [this](SelectionAction action) {
        if (action == SelectionAction::remove || !bar_) { return false; }
        bar_->actions_.select(*this);
        return true;
    };
    set_accessibility(std::move(a));
}

void Tab::set_title(std::wstring title) {
    if (title == title_) { return; }
    title_ = std::move(title);
    describe();
    invalidate();
}

void Tab::set_modified(bool value) {
    if (value == modified_) { return; }
    modified_ = value;
    describe();
    invalidate();
}

void Tab::set_active(bool value) {
    if (value == active_) { return; }
    active_ = value;
    set_focusable(value);
    describe();
    invalidate();
}

void Tab::on_layout_updated() {
    const auto b = bounds();
    close_->set_offset({b.width - closeSize - 6, (b.height - closeSize) / 2 + 1});
}

void Tab::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    auto* dc = draw.context().get();
    const bool lit = active_ || dragging_;
    if (lit || hovered()) {
        // The lower corners fall outside the tab, so it joins the row below.
        dc->FillRoundedRectangle({{0, 4, b.width, b.height + 8}, 7, 7},
            lit ? draw.solid_brush(theme_.layer) : draw.solid_brush(theme_.tokens.foreground, .06f));
    }
    if (lit && theme_.contrast) { dc->DrawRoundedRectangle({{.5f, 4.5f, b.width - .5f, b.height + 8}, 7, 7}, draw.solid_brush(theme_.tokens.accent), 2); }
    if (!lit && !hovered()) { dc->FillRectangle({b.width - 1, 13, b.width, b.height - 11}, draw.solid_brush(theme_.tokens.foreground, .15f)); }
    label_.draw(draw, title_, {12, 2, b.width - closeSize - 22, b.height - 2}, lit ? theme_.tokens.foreground : theme_.muted, {.size = 12 * theme_.scale});
    if (focus_visible()) { draw_focus(draw, {3, 6, b.width - 6, b.height - 8}, 5, theme_); }
}

layout::Point Tab::in_window(layout::Point local) const noexcept {
    const auto b = viewport_bounds();
    return {b.x + local.x, b.y + local.y};
}

bool Tab::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    using Button = PointerEvent::Button;
    if (!bar_) { return false; }
    if (e.button == Button::middle) {
        if (e.kind == Kind::up && hovered()) { bar_->actions_.close(*this); }
        return true;
    }
    if (e.kind == Kind::down && e.button == Button::left) {
        press_ = e.position;
        dragging_ = false;
        pressed_ = capture_pointer();
        bar_->actions_.select(*this);
        return true;
    }
    if (!pressed_) { return false; }
    if (e.kind == Kind::move) {
        if (!dragging_ && std::hypot(e.position.x - press_.x, e.position.y - press_.y) >= 6) {
            dragging_ = true;
            bar_->dragFrom_ = bar_->index_of(*this);
        }
        if (dragging_) { bar_->drag(*this, in_window(e.position)); }
        return true;
    }
    if (e.kind != Kind::up || e.button != Button::left) { return false; }
    const auto at = in_window(e.position);
    const bool moved = std::exchange(dragging_, false);
    pressed_ = false;
    release_pointer();
    if (moved) { bar_->finish(*this, at, false); }
    return true;
}

void Tab::on_capture_lost() noexcept {
    pressed_ = false;
    if (!std::exchange(dragging_, false) || !bar_) { return; }
    try { bar_->finish(*this, {}, true); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

bool Tab::on_key(const KeyEvent& e) {
    if (!e.down || e.control || e.alt || !bar_) { return false; }
    const auto count = bar_->tabs_.size(), index = bar_->index_of(*this);
    auto to = index;
    switch (e.key) {
    case VK_LEFT: to = index ? index - 1 : count - 1; break;
    case VK_RIGHT: to = (index + 1) % count; break;
    case VK_HOME: to = 0; break;
    case VK_END: to = count - 1; break;
    case VK_DELETE: bar_->actions_.close(*this); return true;
    default: return false;
    }
    const auto next = bar_->tabs_[to];
    bar_->actions_.select(*next);
    if (auto* window = host_window()) { window->focus_element(*next); }
    return true;
}

bool Tab::on_context_menu(const ContextMenuEvent& e) {
    if (!bar_) { return false; }
    const auto at = in_window(e.position);
    bar_->actions_.menu(*this, {at.x, at.y, 0, 0}, e.keyboard);
    return true;
}

TitleBar::TitleBar(const Theme& theme, Actions actions)
    : Element({ElementLayout::Kind::canvas}), theme_(theme), actions_(std::move(actions)),
      view_(std::make_shared<Element>(ElementLayout{.kind = ElementLayout::Kind::scroll, .axis = layout::Axis::horizontal})),
      row_(std::make_shared<Element>(ElementLayout{ElementLayout::Kind::canvas})) {
    ElementAccessibility a;
    a.name = L"Tabs";
    a.automationId = L"tabs";
    a.controlType = UIA_TabControlTypeId;
    a.selection = ElementAccessibility::Selection{false, true};
    row_->set_accessibility(std::move(a));
    view_->add(row_);
    left_ = tool(theme, L"Scroll tabs left", glyph::left, [this] { step(-1); }, {.size = 10});
    right_ = tool(theme, L"Scroll tabs right", glyph::right, [this] { step(1); }, {.size = 10});
    left_->set_focusable(false);
    right_->set_focusable(false);
    add_ = tool(theme, L"New tab", glyph::add, [this] { actions_.add(); }, {.size = 12});
    add_->set_tooltip(L"New tab (Ctrl+N)");
    const auto post = [this](UINT message, WPARAM command) {
        if (auto* window = host_window()) { PostMessageW(window->hwnd(), message, command, 0); }
    };
    // Windows' own system commands keep its animations and the taskbar in step.
    minimize_ = tool(theme, L"Minimize", glyph::minimize, [post] { post(WM_SYSCOMMAND, SC_MINIMIZE); }, {.size = 10, .radius = 0});
    maximize_ = tool(theme, L"Maximize", glyph::maximize, [this, post] {
        post(WM_SYSCOMMAND, IsZoomed(host_window()->hwnd()) ? SC_RESTORE : SC_MAXIMIZE);
    }, {.size = 10, .radius = 0});
    close_ = tool(theme, L"Close", glyph::close, [post] { post(WM_CLOSE, 0); }, {.size = 10, .danger = true, .radius = 0});
    for (const auto& child : {std::shared_ptr<Element>{left_}, view_, std::shared_ptr<Element>{right_}, std::shared_ptr<Element>{add_},
             std::shared_ptr<Element>{minimize_}, std::shared_ptr<Element>{maximize_}, std::shared_ptr<Element>{close_}}) { Element::add(child); }
}

void TitleBar::insert(std::size_t index, std::shared_ptr<Tab> tab) {
    tab->bar_ = this;
    index = std::min(index, tabs_.size());
    row_->insert(index, tab);
    tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(index), std::move(tab));
    layout_tabs();
}

void TitleBar::remove(Tab& tab) {
    const auto index = index_of(tab);
    if (index == tabs_.size()) { return; }
    const auto held = tabs_[index];
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
    row_->remove(tab);
    held->bar_ = nullptr;
    held->set_active(false);
    layout_tabs();
}

void TitleBar::activate(Tab& tab) {
    for (const auto& other : tabs_) { other->set_active(other.get() == &tab); }
    row_->notify_selection_changed();
    reveal(index_of(tab));
}

std::size_t TitleBar::index_of(const Tab& tab) const noexcept {
    return static_cast<std::size_t>(std::ranges::find(tabs_, &tab, [](const auto& t) { return t.get(); }) - tabs_.begin());
}

std::size_t TitleBar::index_at(float x) const noexcept {
    const float in = x - row_->viewport_bounds().x;
    return std::min(tabs_.size(), static_cast<std::size_t>(std::max(0.f, in / tabWidth_ + .5f)));
}

void TitleBar::arrange(float width, bool maximized) {
    barWidth_ = width;
    const wchar_t icon = maximized ? glyph::restore : glyph::maximize;
    const std::wstring name = maximized ? L"Restore" : L"Maximize";
    if (maximize_->name() != name) {
        auto a = *maximize_->accessibility();
        a.name = name;
        maximize_->set_accessibility(std::move(a));
        maximize_->set_tooltip(name);
        maximize_->set_renderer(button_renderer(&theme_, {.icon = icon, .size = 10, .radius = 0}));
    }
    set_preferred_size({width, height});
    float x = width;
    for (auto* button : {close_.get(), maximize_.get(), minimize_.get()}) { place(*button, {x -= captionWidth, 0, captionWidth, 32}); }
    layout_tabs();
}

void TitleBar::layout_tabs() {
    const float room = std::max(0.f, barWidth_ - iconWidth - addWidth - dragWidth - 3 * captionWidth);
    const auto count = static_cast<float>(std::max<std::size_t>(1, tabs_.size()));
    const bool overflow = count * narrowest > room;
    const float view = overflow ? std::max(0.f, room - 2 * stepWidth) : room;
    tabWidth_ = std::floor(std::clamp(view / count, narrowest, widest));
    const float shown = std::min(view, tabWidth_ * count);
    const float start = iconWidth + (overflow ? stepWidth : 0);
    place(*left_, {iconWidth, 6, overflow ? stepWidth - 4 : 0.f, 28});
    place(*view_, {start, 0, shown, height});
    place(*right_, {start + shown + 4, 6, overflow ? stepWidth - 4 : 0.f, 28});
    place(*add_, {start + shown + (overflow ? stepWidth : 0) + 4, 6, addWidth - 6, 28});
    row_->set_preferred_size({tabWidth_ * count, height});
    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        if (!tabs_[i]->dragging_) { place(*tabs_[i], {tabWidth_ * static_cast<float>(i), 0, tabWidth_, height}); }
    }
    for (std::size_t i = 0; i < tabs_.size(); ++i) { if (tabs_[i]->active_) { reveal(i); } }
    invalidate();
}

void TitleBar::reveal(std::size_t index) {
    const double from = tabWidth_ * static_cast<double>(index), view = view_->bounds().width;
    if (from < view_->scroll_offset()) { view_->set_scroll_offset(from); }
    else if (from + tabWidth_ > view_->scroll_offset() + view && view > 0) { view_->set_scroll_offset(from + tabWidth_ - view); }
}

void TitleBar::step(int by) { view_->set_scroll_offset(view_->scroll_offset() + by * static_cast<double>(tabWidth_)); }

bool TitleBar::on_pointer(const PointerEvent& e) {
    // Wheel over the tabs scrolls them. Everything else on the bar belongs to Windows.
    if (e.kind != PointerEvent::Kind::wheel || view_->scroll_limit() <= 0) { return false; }
    view_->set_scroll_offset(view_->scroll_offset() - e.wheelDelta * static_cast<double>(tabWidth_) / 2);
    return true;
}

void TitleBar::drag(Tab& tab, layout::Point pointer) {
    const float last = tabWidth_ * static_cast<float>(tabs_.size() - 1);
    const float left = std::clamp(pointer.x - tab.press_.x - row_->viewport_bounds().x, 0.f, last);
    const auto from = index_of(tab), to = static_cast<std::size_t>(std::lround(left / tabWidth_));
    if (from != to) {
        auto held = tabs_[from];
        tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(from));
        tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(to), std::move(held));
        layout_tabs();
    }
    tab.set_z_index(1);
    tab.set_offset({left, 0});
}

void TitleBar::finish(Tab& tab, layout::Point pointer, bool cancelled) {
    const auto held = tabs_[index_of(tab)];
    tab.set_z_index(0);
    const bool outside = pointer.y < -12 || pointer.y > height + 24 || pointer.x < 0 || pointer.x > barWidth_;
    auto to = index_of(tab);
    if (cancelled || outside) {
        // The strip goes back as it was before a drop elsewhere takes the tab.
        tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(to));
        tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(dragFrom_), held);
        to = dragFrom_;
    }
    layout_tabs();
    if (to != dragFrom_) {
        restore_order();
        actions_.moved(dragFrom_, to);
    }
    if (outside && !cancelled) { actions_.dropped(tab, pointer); }
}

// Focus and UI Automation follow the order of the children, which stayed put during the drag.
void TitleBar::restore_order() {
    auto* window = host_window();
    std::shared_ptr<Tab> focused;
    for (const auto& tab : tabs_) {
        if (tab->focused()) { focused = tab; }
        row_->remove(*tab);
    }
    for (const auto& tab : tabs_) { row_->add(tab); }
    if (focused && window) { window->focus_element(*focused); }
}

LRESULT TitleBar::frame_hit(const Element* hit) const noexcept {
    if (hit == maximize_.get()) { return HTMAXBUTTON; }
    return hit == this || hit == view_.get() || hit == row_.get() ? HTCAPTION : HTCLIENT;
}

void TitleBar::paint(ScopedSurfaceDraw& draw) {
    // A sheet of paper with a folded corner and three lines of text.
    auto* dc = draw.context().get();
    const float x = 15, y = 12;
    dc->FillRoundedRectangle({{x, y, x + 14, y + 17}, 2, 2}, draw.solid_brush(theme_.contrast ? theme_.tokens.foreground : theme_.tokens.accent));
    auto* ink = draw.solid_brush(theme_.contrast ? theme_.base : 0xFFFFFF);
    for (const float line : {4.f, 7.5f, 11.f}) { dc->FillRectangle({x + 3, y + line, x + (line > 10 ? 8 : 11), y + line + 1.5f}, ink); }
}
}
