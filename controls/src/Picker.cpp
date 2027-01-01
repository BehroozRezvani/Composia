#include <composia/Picker.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/Panel.hpp>
#include <composia/TextBox.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace composia::controls {
namespace {
constexpr float defaultPopupHeight = 192;

bool light(std::uint32_t rgb) {
    const auto r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
    return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.5 * 255;
}

void style_popup(PopupWindow& window, const StyleTokens& palette) {
    window.set_background(palette.background);
    window.set_dark(!light(palette.background));
}

float checked_padding(float value) {
    if (!std::isfinite(value) || value < 0) { throw std::invalid_argument("Expected a finite, nonnegative padding"); }
    return value;
}

// The space around the rows in a popup window. One that is shortened for lack of room keeps at
// least half of its height for the rows.
class PopupFrame final : public StyleScope {
public:
    explicit PopupFrame(std::optional<StyleTokens> tokens = std::nullopt) : StyleScope(std::move(tokens)) { observe_layout(); }
    void fit(float side, float edge, float rows) {
        side_ = side;
        edge_ = edge;
        rows_ = rows;
        pad(edge);
    }
private:
    void on_layout_updated() override {
        const float height = bounds().height, spare = (height - rows_) / 2;
        // The scale of the window can leave a rounding error.
        pad(spare > edge_ - .01f ? edge_ : std::max(std::min(edge_, height / 4), spare));
    }
    void pad(float edge) { set_layout({.padding = {side_, edge, side_, edge}}); }
    float side_{}, edge_{}, rows_{};
};

// A row lookup can dispatch more keyboard input before the outer preview finishes.
auto preview_selection(bool& active) {
    const bool previous = std::exchange(active, true);
    return wil::scope_exit([&active, previous] { active = previous; });
}

class PopupLayer final : public Element {
public:
    explicit PopupLayer(std::weak_ptr<Picker> picker)
        : Element({ElementLayout::Kind::canvas}), picker_(std::move(picker)) {
        set_z_index(std::numeric_limits<int>::max());
    }
    float padding{}, verticalPadding{};
    bool align{};
    std::optional<float> openingCenter;
private:
    bool on_pointer(const PointerEvent& e) override {
        if (e.kind == PointerEvent::Kind::down &&
            (children().empty() || !children().front()->bounds().contains(e.position.x, e.position.y))) {
            if (auto picker = picker_.lock()) { picker->close(); }
        }
        return true;
    }
    std::weak_ptr<Picker> picker_;
};
}

PopupHost::PopupHost(std::shared_ptr<Element> content) {
    add(std::move(content));
    observe_layout();
}
PopupHost::~PopupHost() {
    try { dismiss(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void PopupHost::present(Picker& picker) {
    auto siblings = picker.parent()->children();
    auto it = std::find_if(siblings.begin(), siblings.end(), [&](const auto& p) { return p.get() == &picker; });
    auto anchor = std::static_pointer_cast<Picker>(*it);
    // Dismissing the previous popup can change focus or detach this trigger.
    const auto ready = [&] { return picker.host() == this && picker.focused() && picker.interactive() && !layer_; };
    dismiss();
    if (!ready()) { return; }
    for (auto* p = picker.list_->parent(); p; p = p->parent()) {
        if (auto* oldHost = dynamic_cast<PopupHost*>(p)) {
            oldHost->dismiss();
            if (!ready()) { return; }
            break;
        }
    }
    auto layer = std::make_shared<PopupLayer>(anchor);
    if (auto style = picker.presentation_) {
        layer->padding = style->padding;
        layer->verticalPadding = style->verticalPadding;
        layer->align = style->alignSelection;
        auto frame = std::make_shared<Panel>(style->paintHost);
        frame->add(picker.list_);
        layer->add(std::move(frame));
    } else {
        layer->add(picker.list_);
    }
    add(layer);
    anchor_ = anchor;
    layer_ = std::move(layer);
    picker.set_expanded(true);
    on_layout_updated();
}
void PopupHost::dismiss() {
    if (!layer_) { return; }
    auto layer = std::move(layer_);
    auto picker = anchor_.lock();
    anchor_.reset();
    if (layer->parent() == this) { remove(*layer); }
    if (!layer->children().empty()) {
        auto frame = layer->children().front();
        if (picker && picker->list_->parent() == frame.get()) { frame->remove(*picker->list_); }
        layer->remove(*frame);
    }
    if (picker) { picker->set_expanded(false); }
}
void PopupHost::on_layout_updated() {
    if (!layer_) { return; }
    auto picker = anchor_.lock();
    if (!picker || !picker->expanded() || picker->host() != this || !picker->interactive()) { dismiss(); return; }
    auto anchor = picker->viewport_bounds(true);
    auto view = viewport_bounds(true);
    if (anchor.width <= 0 || anchor.height <= 0) { dismiss(); return; }
    const auto origin = viewport_bounds();
    auto& layer = static_cast<PopupLayer&>(*layer_);
    const float below = std::max(0.f, view.y + view.height - anchor.y - anchor.height);
    const float above = std::max(0.f, anchor.y - view.y);
    const float available = layer.align ? view.height : std::max(above, below);
    // In a small host leave room for the list before reserving space for its frame.
    const float pad = std::min({layer.padding, view.width / 4, available / 4});
    const float edge = pad + std::min(layer.verticalPadding, available / 4 - pad);
    const float wanted = picker->popup_height();
    const bool down = below >= wanted + 2 * edge || below >= above;
    const float height = std::min(wanted, available - 2 * edge);
    if (height <= 0) { dismiss(); return; }
    const float width = std::min(anchor.width, view.width - 2 * pad);
    const auto center = picker->prepare_list({width, height}, layer.align && !layer.openingCenter);
    if (layer.align && !layer.openingCenter) { layer.openingCenter = center; }
    const layout::Size size{width + 2 * pad, height + 2 * edge};
    auto& frame = *layer.children().front();
    if (&frame != picker->list_.get()) {
        frame.set_layout({.padding = {pad, edge, pad, edge}});
        frame.set_preferred_size(size);
        picker->list_->set_offset({});
    }
    float x = anchor.x, y = anchor.y + (down ? anchor.height : -size.height);
    if (layer.align) {
        // A row and its trigger can differ by an odd number of pixels. Keep the
        // frame on pixel boundaries, as it is in a separate popup window.
        const auto* window = host_window();
        const float scale = window ? window->scale() : 1;
        x = std::round((anchor.x + (anchor.width - size.width) / 2) * scale) / scale;
        y = std::round((anchor.y + anchor.height / 2 - edge - *layer.openingCenter) * scale) / scale;
    }
    frame.set_offset({std::clamp(x - view.x, 0.f, std::max(0.f, view.width - size.width)) + view.x - origin.x,
                      std::clamp(y - view.y, 0.f, std::max(0.f, view.height - size.height)) + view.y - origin.y});
}

Picker::Picker(std::wstring name, Items items, bool menu, float rowHeight, std::optional<float> maxHeight)
    : Pressable(name, menu ? UIA_MenuItemControlTypeId : UIA_ComboBoxControlTypeId),
      list_(std::make_shared<List>(name, std::move(items), rowHeight, maxHeight.value_or(defaultPopupHeight),
                                   menu ? ListRole::menu : ListRole::list)),
      rowHeight_(rowHeight), maxHeight_(maxHeight), menu_(menu) {
    if (maxHeight && (!std::isfinite(*maxHeight) || *maxHeight <= 0)) {
        throw std::invalid_argument("Expected positive popup height");
    }
    list_->set_focusable(false);
    auto a = *accessibility();
    a.expansion = ElementAccessibility::Switch{false, [this](bool expanded) {
        if (expanded) { THROW_HR_IF(static_cast<HRESULT>(UIA_E_INVALIDOPERATION), !open()); }
        else { close(); }
    }};
    if (!menu) { a.value = ElementAccessibility::Value{}; }
    set_accessibility(std::move(a));
    selection_ = list_->on_selection([this](List::Index index) {
        if (expanded() && !preview_ && !menu_ && (!index || index != list_->choosing_)) { commit(index); }
    });
    // A trigger that moves while its list is open in a window closes it.
    observe_layout();
    activation_ = list_->on_activate([this](std::size_t index) {
        // The keyboard can rest on a heading, but choosing it does nothing: the popup stays open.
        const auto alive = alive_;
        const auto list = list_;
        const auto current = list->selection_guard();
        if (!list->selectable(index) || !*alive || !current()) {
            if (!*alive) { list->retire_generation(); }
            return;
        }
        // A row that toggles in place, such as a menu's option, leaves the popup open.
        const auto staysOpen = list->items().staysOpen;
        const bool stay = staysOpen && staysOpen(index);
        if (!*alive) { list->retire_generation(); return; }
        if (!current()) { return; }
        if (!stay) { close(); }
        // A menu's choice is an action, so the same row again counts.
        if (*alive && current()) { commit(index, stay || menu_); }
    });
}
void Picker::set_popup_presentation(PopupPresentation style) {
    if (!std::isfinite(style.minimumRowHeight) || style.minimumRowHeight < 0 ||
        !std::isfinite(style.padding) || style.padding < 0 ||
        !std::isfinite(style.verticalPadding) || style.verticalPadding < 0) {
        throw std::invalid_argument("Expected finite, nonnegative popup dimensions");
    }
    presentation_ = std::make_shared<PopupPresentation>(std::move(style));
    close();
}
void Picker::set_popup_tokens(std::optional<StyleTokens> tokens) {
    list_->set_tokens(std::move(tokens));
    const auto palette = list_->own_tokens().value_or(this->tokens());
    if (scope_) { scope_->set_tokens(palette); }
    if (window_ && window_->hwnd()) { style_popup(*window_, palette); }
    // A look can paint the space around the list with them.
    if (auto* frame = list_->parent()) { frame->invalidate(); }
}
float Picker::popup_height() const noexcept {
    auto limit = maxHeight_.value_or(defaultPopupHeight);
    if (!maxHeight_ && !list_->items().height && list_->rowHeight_ > rowHeight_) {
        limit = std::max(limit, 6 * list_->rowHeight_);
    }
    return static_cast<float>(std::min(double(limit), list_->top(list_->items().count)));
}
float Picker::prepare_list(layout::Size size, bool align) {
    auto offset = list_->scroll_offset();
    double center{};
    if (align) {
        const auto i = list_->current().value_or(0);
        center = list_->top(i) + std::min<double>(list_->top(i + 1) - list_->top(i), size.height) / 2;
        offset = std::clamp(center - size.height / 2, 0., std::max(0., list_->top(list_->items().count) - size.height));
    }
    list_->set_layout({ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, size.height});
    list_->set_scroll_offset(offset);
    list_->set_preferred_size(size);
    return static_cast<float>(center - offset);
}
void Picker::set_name(std::wstring name) {
    const auto alive = alive_;
    auto list = list_;
    Control::set_name(std::move(name));
    if (*alive) { list->set_name(std::wstring{this->name()}); }
    if (*alive && window_ && window_->hwnd()) {
        const std::wstring title{this->name()};
        THROW_IF_WIN32_BOOL_FALSE(SetWindowTextW(window_->hwnd(), title.c_str()));
    }
}
Picker::~Picker() {
    *alive_ = false;
    list_->ownerGone_ = true;
    release_window();
}
void Picker::release_window() noexcept {
    if (!window_) { return; }
    try {
        windowClosed_.disconnect();
        if (window_->is_open()) { window_->close(); }
        if (scope_ && list_->parent() == scope_.get()) { scope_->remove(*list_); }
        // A choice in the popup may be destroying this picker from the popup's own message.
        auto& application = window_->application();
        application.retire(std::move(window_));
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    window_.reset();
    scope_.reset();
    list_->cueWindow_ = nullptr;
    list_->popupFocus_ = false;
}
ContextMenu::ContextMenu(std::wstring name, Items items, float rowHeight, float maxHeight, float width)
    : list_(std::make_shared<List>(std::move(name), std::move(items), rowHeight, maxHeight, ListRole::menu)),
      rowHeight_(rowHeight), maxHeight_(maxHeight) {
    if (!std::isfinite(maxHeight) || maxHeight <= 0) { throw std::invalid_argument("Expected a positive menu height"); }
    set_width(width);
    activation_ = list_->on_activate([this](std::size_t index) {
        const auto alive = alive_;
        const auto list = list_;
        const auto current = list->selection_guard();
        if (!list->selectable(index) || !*alive || !current()) {
            if (!*alive) { list->retire_generation(); }
            return;
        }
        const auto staysOpen = list->items().staysOpen;
        const bool stay = staysOpen && staysOpen(index);
        if (!*alive) { list->retire_generation(); return; }
        if (!current()) { return; }
        // The menu is gone before anything the choice does, as Windows' menus are, unless this row toggles in place.
        if (!stay) { close(); }
        if (*alive && current()) { activated_.emit(index); }
    });
}
ContextMenu::~ContextMenu() {
    *alive_ = false;
    list_->ownerGone_ = true;
    release();
}
void ContextMenu::release() noexcept {
    if (!window_) { return; }
    // Closing runs handlers of the owner, which can show this menu again or release it.
    const auto list = list_;
    const auto scope = std::exchange(scope_, nullptr);
    auto window = std::exchange(window_, nullptr);
    try {
        windowClosed_.disconnect();
        if (window->is_open()) { window->close(); }
        if (scope && list->parent() == scope.get()) { scope->remove(*list); }
        auto& application = window->application();
        application.retire(std::move(window));
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void ContextMenu::set_width(float width) {
    if (!std::isfinite(width) || width <= 0) { throw std::invalid_argument("Expected a positive menu width"); }
    width_ = width;
}
void ContextMenu::set_vertical_padding(float padding) { padding_ = checked_padding(padding); }
void ContextMenu::set_tokens(std::optional<StyleTokens> tokens) {
    tokens_ = std::move(tokens);
    const auto palette = tokens_.value_or(StyleTokens{});
    if (scope_) { scope_->set_tokens(palette); }
    if (is_open()) { style_popup(*window_, palette); }
}
bool ContextMenu::show(ElementWindow& owner, layout::Point viewport) { return show_at(owner, viewport, false); }
bool ContextMenu::show(ElementWindow& owner, const Element& source, const ContextMenuEvent& request) {
    const auto box = source.viewport_bounds();
    return show_at(owner, {box.x + request.position.x, box.y + request.position.y}, request.keyboard);
}
bool ContextMenu::show_at(ElementWindow& owner, layout::Point viewport, bool keyboard) {
    return present(owner, keyboard, [&](PopupWindow& popup, layout::Size size) {
        const float scale = owner.scale();
        POINT at{std::lround(viewport.x * scale), std::lround(viewport.y * scale)};
        ClientToScreen(owner.hwnd(), &at);
        popup.show_at(at, size);
        return true;
    });
}
bool ContextMenu::show_below(ElementWindow& owner, const Element& anchor) {
    const auto bounds = owner.screen_bounds(anchor, true);
    if (IsRectEmpty(&bounds)) { return false; }
    // A handler can remove the button before the popup is placed.
    std::shared_ptr<const Element> keep;
    if (const auto* parent = anchor.parent()) {
        keep = *std::ranges::find_if(parent->children(), [&](const auto& child) { return child.get() == &anchor; });
    }
    return present(owner, owner.focus_visible(), [&](PopupWindow& popup, layout::Size size) {
        return popup.show_below(owner, anchor, size, PopupWindow::Below::leading_or_beside);
    });
}
bool ContextMenu::present(ElementWindow& owner, bool keyboard, const std::function<bool(PopupWindow&, layout::Size)>& place) {
    if (!list_->items().count || !owner.hwnd()) { return false; }
    // Handlers and the contents of rows can close this menu, show it again or release it meanwhile.
    const auto list = list_;
    const auto alive = alive_;
    const auto showing = ++showing_;
    const auto superseded = [&] { return !*alive || showing != showing_; };
    const auto shown = [&] { return *alive && is_open(); };
    if (window_ && (!window_->hwnd() || window_->owner_hwnd() != GetAncestor(owner.hwnd(), GA_ROOT))) { release(); }
    if (superseded()) { return shown(); }
    layout::Size least{};
    if (const auto measure = measure_) {
        const auto generation = list->generation_;
        const auto window = owner.hwnd();
        least = measure(*list);
        // Reading the labels can also close the owner.
        if (superseded() || !IsWindow(window)) { return shown(); }
        if (generation != list->generation_) { throw std::logic_error("Cannot replace menu items while measuring them"); }
        if (!std::isfinite(least.width) || !std::isfinite(least.height)) { throw std::invalid_argument("Expected a finite menu size"); }
    }
    const float width = std::max(width_, least.width);
    list_->set_default_row_height(std::max(rowHeight_, least.height));
    const auto palette = tokens_.value_or(StyleTokens{});
    if (!window_) {
        scope_ = std::make_shared<PopupFrame>(palette);
        if (auto* parent = list_->parent()) { parent->remove(*list_); }
        scope_->add(list_);
        PopupWindow::Options options;
        options.background = palette.background;
        options.menu = true;
        window_ = std::make_unique<PopupWindow>(owner, scope_, list_->name(), options);
        windowClosed_ = window_->on_closed([this, alive = alive_](PopupWindow::CloseReason reason) {
            if (*alive) { closed_.emit(reason); }
        });
    }
    scope_->set_tokens(palette);
    style_popup(*window_, palette);
    const float height = static_cast<float>(std::min(double(maxHeight_), list_->top(list_->items().count)));
    list_->set_layout({ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, height});
    list_->set_preferred_size({width, height});
    static_cast<PopupFrame&>(*scope_).fit(0, padding_, height);
    // A fresh start: no row hovered or current, at the top.
    window_->elements().pointer_leave();
    if (superseded() || !window_ || !window_->hwnd()) { return shown(); }
    list_->replace_items(list_->items(), std::nullopt);
    if (superseded()) { return shown(); }
    list_->set_scroll_offset(0);
    if (!place(*window_, {width, height + 2 * padding_})) { close(); return false; }
    if (superseded() || !is_open()) { return shown(); }
    window_->focus_element(*list_);
    if (superseded() || !is_open()) { return shown(); }
    if (keyboard) { list_->navigate({VK_HOME, true}); }
    return true;
}
void ContextMenu::close() {
    ++showing_;   // Also one that is still preparing its popup.
    if (window_) { window_->close(); }
}
PopupHost* Picker::host() const noexcept {
    for (auto* p = parent(); p; p = p->parent()) {
        if (auto* host = dynamic_cast<PopupHost*>(p)) { return host; }
    }
    return nullptr;
}
bool Picker::expanded() const noexcept { return accessibility()->expansion->on; }
void Picker::set_expanded(bool value) {
    if (value == expanded()) { return; }
    auto a = *accessibility();
    a.expansion->on = value;
    a.controllerFor.clear();
    if (value) { a.controllerFor.push_back(list_); set_pressed(false); }
    list_->popupFocus_ = value;
    if (!value) { list_->clear_prefix(); }
    set_accessibility(std::move(a));
}
bool Picker::open() {
    if (expanded()) { return true; }
    auto* target = host();
    auto* window = target ? nullptr : host_window();
    const auto alive = alive_;
    auto* const list = list_.get();
    const auto generation = list->generation_;
    // Focus and command queries can replace the rows, move the trigger or release it.
    const auto ready = [&] {
        return *alive && list->generation_ == generation && focused() && interactive() &&
            host() == target && (target || host_window() == window);
    };
    if ((!target && !window) || !list->items().count || !interactive() || !request_focus() || !ready()) { return false; }
    list->set_default_row_height(presentation_ ? std::max(rowHeight_, presentation_->minimumRowHeight) : rowHeight_);
    {
        const auto listAlive = list->alive_;
        const bool prevOpening = std::exchange(list->openingPopup_, true);
        const auto restore = wil::scope_exit([list, listAlive, prevOpening] noexcept {
            if (*listAlive) { list->openingPopup_ = prevOpening; }
        });
        list->clear_prefix();
        list->select(menu_ ? List::Index{} : selected_);
        if (!ready()) { return false; }
        if (!list->selected()) { list->navigate({VK_HOME, true}); }
    }
    if (!ready()) { return false; }
    if (!target) { return open_window(*window); }
    target->present(*this);
    if (!*alive || !expanded()) { return false; }
    update_host_layout();
    if (!*alive || !expanded()) { return false; }
    if (auto i = list->selected()) { list->reveal(*i); }
    if (*alive) { update_host_layout(); }
    return *alive && expanded();
}
bool Picker::open_window(ElementWindow& owner) {
    const auto alive = alive_;
    const auto style = presentation_;
    const auto box = viewport_bounds(true);
    if (box.width <= 0 || box.height <= 0) { return false; }
    if (window_ && (!window_->hwnd() || window_->owner_hwnd() != GetAncestor(owner.hwnd(), GA_ROOT))) { release_window(); }
    const auto palette = list_->own_tokens().value_or(tokens());
    if (!window_) {
        scope_ = std::make_shared<PopupFrame>(palette);
        PopupWindow::Options options;
        // The trigger keeps the keyboard and drives the list, as it does in a PopupHost.
        options.activation = PopupWindow::Activation::keep_owner_focus;
        options.background = palette.background;
        options.menu = menu_;
        window_ = std::make_unique<PopupWindow>(owner, scope_, name(), options);
        windowClosed_ = window_->on_closed([this, alive = alive_](PopupWindow::CloseReason) {
            if (*alive) { window_closed(); }
        });
    }
    scope_->set_tokens(palette);
    style_popup(*window_, palette);
    if (style && style->prepareWindow) {
        const auto generation = list_->generation_;
        auto* window = window_.get();
        style->prepareWindow(*window);
        if (!*alive || window != window_.get() || style != presentation_ || generation != list_->generation_ ||
            !interactive() || !focused() || host_window() != &owner || host() || expanded()) { return false; }
    }
    if (auto* parent = list_->parent()) { parent->remove(*list_); }
    const float height = popup_height();
    const float pad = style ? style->padding : 0, edge = pad + (style ? style->verticalPadding : 0);
    const bool align = style && style->alignSelection;
    static_cast<PopupFrame&>(*scope_).fit(pad, edge, height);
    const float center = prepare_list({box.width, height}, align);
    list_->set_offset({});
    scope_->add(list_);
    // Showing the window draws the rows, before the trigger counts as expanded.
    list_->cueWindow_ = &owner;
    list_->popupFocus_ = true;
    // If that fails, the popup window goes again, unless a handler has opened the picker meanwhile.
    auto undo = wil::scope_exit([this, alive] {
        if (!*alive || expanded()) { return; }
        if (window_ && window_->is_open()) { window_->close(); } else { window_closed(); }
    });
    anchor_ = owner.screen_bounds(*this, true);
    const layout::Size size{box.width + 2 * pad, height + 2 * edge};
    const bool shown = align
        ? window_->show_aligned(owner, *this, size, edge + center)
        : window_->show_below(owner, *this, size, pad ? PopupWindow::Below::leading : PopupWindow::Below::match_width);
    if (!shown || !*alive || !window_ || !window_->is_open()) { return false; }
    set_expanded(true);
    undo.release();
    if (auto i = list_->selected()) { list_->reveal(*i); }
    return *alive && expanded();
}
void Picker::window_closed() noexcept {
    try {
        list_->clear_prefix();
        list_->cueWindow_ = nullptr;
        list_->popupFocus_ = false;
        set_expanded(false);
        if (scope_ && list_->parent() == scope_.get()) { scope_->remove(*list_); }
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void Picker::on_layout_updated() {
    if (!window_ || !window_->is_open()) { return; }
    auto* owner = host_window();
    const auto box = viewport_bounds(true);
    if (!owner || !interactive() || box.width <= 0 || box.height <= 0) { close(); return; }
    const auto anchor = owner->screen_bounds(*this, true);
    if (!EqualRect(&anchor, &anchor_)) { close(); }
}
void Picker::close() {
    if (!expanded()) { return; }
    list_->clear_prefix();
    if (window_ && window_->is_open()) {
        window_->close();
        return;
    }
    if (auto* target = host(); target && target->anchor_.lock().get() == this) { target->dismiss(); }
    else { set_expanded(false); }
}
void Picker::on_focus_changed(bool gained) {
    Pressable::on_focus_changed(gained);
    if (!gained) {
        list_->clear_prefix();
        close();
    }
}
void Picker::on_detaching() noexcept {
    // The host may be walking its children during teardown. Its next layout removes the layer. A
    // popup window never had the keyboard, so hiding it moves nothing.
    try {
        list_->cueWindow_ = nullptr;
        if (window_ && window_->is_open()) { window_->close(); }
        set_expanded(false);
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void Picker::commit(List::Index index, bool always) {
    if (index == selected_ && !always) { return; }
    const auto alive = alive_;
    const auto current = list_->selection_guard();
    std::wstring text;
    if (index) {
        if (!list_->selectable(*index) || !*alive || !current()) { return; }
        const auto label = list_->items().label;
        text = label(*index);
        if (!*alive || !current()) { return; }
    }
    selected_ = index;
    selectedText_ = std::move(text);
    if (!menu_) { set_accessible_value(selectedText_); }
    if (!*alive || !current()) { return; }
    invalidate();
    changed_.emit(index);
}
void Picker::set_selected(List::Index index) {
    const auto alive = alive_;
    if (list_->select(index) && *alive && list_->selected() == index) { commit(index); }
}
void Picker::set_items(Items items) {
    const auto alive = alive_;
    const auto current = list_->selection_guard();
    close();
    if (!*alive || !current()) { return; }
    list_->set_items(std::move(items));
    if (*alive && !list_->selected()) { commit({}); }
}
void Picker::activate() {
    if (ignoreActivation_) { return; }
    if (expanded()) { close(); } else { open(); }
}
bool Picker::on_pointer(const PointerEvent& e) {
    // The press that closed the popup window over the trigger does not open it again on release.
    ignoreActivation_ = e.kind == PointerEvent::Kind::up && window_ && window_->closed_by_anchor_press();
    const auto reset = wil::scope_exit([&] { ignoreActivation_ = false; });
    return Pressable::on_pointer(e);
}
bool Picker::on_text_input(std::wstring_view text) {
    if (!expanded() && menu_) { return false; }
    {
        const auto reset = preview_selection(preview_);
        if (expanded()) { return list_->type_ahead(text); }
        // The popup can still have a cancelled preview selected. Search from the committed value.
        if (list_->prefix_.empty()) { list_->set_current(selected_); }
        if (!list_->type_ahead(text)) { return false; }
    }
    // A search callback can open and dismiss the popup, clearing the prefix.
    if (!expanded() && !list_->prefix_.empty() && list_->current() == list_->selected()) {
        commit(list_->selected());
    }
    return true;
}
bool Picker::on_key(const KeyEvent& e) {
    if (!focused()) { return false; }
    const bool toggle = e.key == VK_F4 && !e.alt && !e.control && !e.shift;
    if (e.down && (toggle || (e.alt && (e.key == VK_UP || e.key == VK_DOWN)))) {
        if (!(e.keyData & (1L << 30))) { activate(); }
        return true;
    }
    if (expanded()) {
        if (e.down && (e.key == VK_ESCAPE || e.key == VK_TAB)) { close(); return e.key == VK_ESCAPE; }
        if (e.key == VK_RETURN || e.key == VK_SPACE) {
            if (e.control || e.alt) { return false; }
            if (e.key == VK_SPACE && !e.shift && list_->typing_ahead()) { return true; }
            if (e.down && !(e.keyData & (1L << 30))) {
                list_->clear_prefix();
                list_->activate_selected();
            }
            return true;
        }
        const auto reset = preview_selection(preview_);
        // An open popup has the keyboard to itself, as a menu does. What it does not use, it may type.
        // The function keys are the application's, those for media, volume and the browser Windows'.
        const bool others = (e.key >= VK_F1 && e.key <= VK_F24) || (e.key >= VK_BROWSER_BACK && e.key <= VK_LAUNCH_APP2);
        return list_->navigate(e) || (e.down && !e.control && !e.alt && !others);
    }
    if (!menu_ && !state().pressed && e.key == VK_SPACE && !e.alt && !e.control && !e.shift && list_->typing_ahead()) { return true; }
    if (e.down && !e.alt && (e.key == VK_DOWN || e.key == VK_UP)) { return open(); }
    return Pressable::on_key(e);
}

AutoSuggest::AutoSuggest(ElementWindow& owner, std::shared_ptr<TextBox> editor, Query query, float rowHeight, float maxHeight)
    : owner_(owner), editor_(std::move(editor)), query_(std::move(query)),
      list_(std::make_shared<List>(editor_ ? editor_->options().name : L"", Items{}, rowHeight, maxHeight)), maxHeight_(maxHeight) {
    if (!editor_ || editor_->options().multiline || editor_->options().passwordChar || !query_ ||
        !std::isfinite(maxHeight) || maxHeight <= 0) {
        throw std::invalid_argument("Expected a single-line editor, a query and a positive popup height");
    }
    list_->set_focusable(false);
    list_->popupFocus_ = true;
    list_->cueWindow_ = &owner_;
    text_ = editor_->text();
    frame_ = std::make_shared<PopupFrame>();
    frame_->add(list_);
    textChanged_ = editor_->on_text_changed([this] { changed(); });
    focus_ = editor_->on_focus([this](bool focused) {
        if (focused) { text_ = editor_->text(); } else { close(); }
    });
    keys_ = owner_.on_key_preview([this](const KeyEvent& e) { return key(e); });
    activation_ = list_->on_activate([this](std::size_t index) { accept(index); });
}
AutoSuggest::~AutoSuggest() {
    lifetime_.end();
    keys_.disconnect();
    textChanged_.disconnect();
    focus_.disconnect();
    activation_.disconnect();
    list_->cueWindow_ = nullptr;
    if (!window_) { return; }
    try {
        closed_.disconnect();
        link_popup(false);
        window_->close();
        owner_.application().retire(std::move(window_));
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void AutoSuggest::set_vertical_padding(float padding) { padding_ = checked_padding(padding); }
void AutoSuggest::set_tokens(std::optional<StyleTokens> tokens) {
    list_->set_tokens(tokens);
    if (window_) { style_popup(*window_, list_->tokens()); }
}
bool AutoSuggest::editing() const {
    return owner_.hwnd() && owner_.focused() && owner_.elements().focused() == editor_.get() &&
        editor_->interactive() && !editor_->options().readOnly;
}
void AutoSuggest::link_popup(bool open) {
    const auto* info = editor_->accessibility();
    const auto linked = [this](const auto& target) { return target.lock() == list_; };
    if (open == (info && std::ranges::any_of(info->controllerFor, linked))) { return; }
    auto a = info ? *info : ElementAccessibility{.controlType = UIA_EditControlTypeId};
    if (open) { a.controllerFor.push_back(list_); }
    else { std::erase_if(a.controllerFor, linked); }
    editor_->set_accessibility(std::move(a));
}
void AutoSuggest::close() {
    ++generation_;
    if (expanded()) { window_->close(); }
}
void AutoSuggest::changed() {
    if (!editing()) { text_ = editor_->text(); close(); return; }
    if (editor_->composing()) { close(); return; }
    const auto alive = lifetime_.watch();
    auto text = editor_->text();
    if (text == text_) { return; }
    text_ = text;
    close();
    if (!alive() || text.empty() || text_ != text) { return; }
    // A query may answer synchronously or keep the reply. The editor can already
    // contain another edit when its coalesced change notification is still queued.
    auto reply = lifetime_.guard([this, generation = generation_](std::vector<std::wstring> labels) {
        if (generation != generation_ || !editing() || text_ != editor_->text()) { return; }
        ++generation_;
        if (!labels.empty()) { present(std::move(labels)); }
    });
    auto query = query_;
    query(std::move(text), std::move(reply));
}
void AutoSuggest::present(std::vector<std::wstring> labels) {
    const auto alive = lifetime_.watch();
    const auto generation = generation_;
    owner_.elements().update_layout();
    if (!alive() || generation_ != generation || !editing() || editor_->composing() || text_ != editor_->text()) { return; }
    const auto anchor = owner_.screen_bounds(*editor_, true);
    if (IsRectEmpty(&anchor)) { return; }
    if (window_ && (!window_->hwnd() || window_->owner_hwnd() != GetAncestor(owner_.hwnd(), GA_ROOT))) {
        closed_.disconnect();
        window_->set_content({});
        owner_.application().retire(std::move(window_));
    }
    list_->set_items(Items::strings(std::move(labels)));
    const auto height = static_cast<float>(std::min(double(maxHeight_), list_->top(list_->items().count)));
    list_->set_layout({ElementLayout::Kind::scroll, layout::Axis::vertical, 0, 1, height});
    static_cast<PopupFrame&>(*frame_).fit(0, padding_, height);
    if (!window_) {
        PopupWindow::Options options;
        options.activation = PopupWindow::Activation::keep_owner_focus;
        options.consumeAnchorPress = false;
        window_ = std::make_unique<PopupWindow>(owner_, frame_, list_->name(), options);
        closed_ = window_->on_closed(lifetime_.guard([this](PopupWindow::CloseReason) {
            if (!expanded()) { link_popup(false); }
        }));
        style_popup(*window_, list_->tokens());
    }
    window_->show_below(anchor, {editor_->bounds().width, height + 2 * padding_}, PopupWindow::Below::match_width);
    if (alive() && expanded()) { link_popup(true); }
}
bool AutoSuggest::key(const KeyEvent& e) {
    if (!e.down || e.alt || e.control || e.shift || (!expanded() && e.key != VK_ESCAPE)) { return false; }
    switch (e.key) {
    case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_RETURN: case VK_TAB: case VK_ESCAPE: break;
    default: return false;
    }
    if (!editing() || editor_->composing()) { close(); return false; }
    if (e.key == VK_ESCAPE) {
        const bool open = expanded();
        close();
        return open;
    }
    // Rich Edit can already have the next edit before it posts the change.
    if (editor_->text() != text_) { close(); return false; }
    if (e.key != VK_RETURN && e.key != VK_TAB) { return list_->navigate(e); }
    if (!list_->current()) { close(); return false; }
    return (e.keyData & (1L << 30)) || list_->activate_selected();
}
void AutoSuggest::accept(std::size_t index) {
    if (!expanded() || !editing() || editor_->composing() || editor_->text() != text_) { close(); return; }
    const auto alive = lifetime_.watch();
    const auto editor = editor_;
    auto label = list_->items().label(index);
    close();
    if (!alive() || !editing() || editor->text() != text_) { return; }
    // Rich Edit lets a replacement exceed the typing limit and can stop at a line break.
    const auto limit = editor->options().maxLength;
    const auto invalid = [](wchar_t c) {
        return c == L'\0' || c == L'\r' || c == L'\n' || c == L'\v' || c == L'\f' ||
            c == L'\x85' || c == L'\u2028' || c == L'\u2029';
    };
    if ((limit > 0 && label.size() > static_cast<std::size_t>(limit)) || label.size() >= LONG_MAX ||
        std::ranges::any_of(label, invalid)) { return; }
    editor->select(0, -1);
    editor->replace_selection(label);
    if (!alive()) { return; }
    text_ = editor->text();
    if (text_ == label) { accepted_.emit(index); }
}

}
