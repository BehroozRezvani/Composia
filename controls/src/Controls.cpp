#include <composia/Control.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace composia::controls {
namespace {
bool light(std::uint32_t rgb) {
    const auto r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
    return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.5 * 255;
}
}

StyleTokens StyleTokens::from(const Appearance& appearance) {
    StyleTokens t;
    t.fontSize = 14 * appearance.textScale;
    if (appearance.highContrast) {
        const auto& c = appearance.colors;
        t.foreground = c.buttonText;
        t.background = t.hover = t.pressed = c.buttonFace;
        t.accent = c.highlight;
        t.accentForeground = c.highlightText;
        t.border = c.buttonText;
        t.focus = c.windowText;
        t.disabled = c.grayText;
        return t;
    }
    t.accent = appearance.accent;
    t.accentForeground = light(appearance.accent) ? 0x000000 : 0xffffff;
    if (appearance.dark) {
        t.foreground = t.focus = 0xffffff;
        t.background = 0x2b2b2b;
        t.hover = 0x363636;
        t.pressed = 0x262626;
        t.border = 0x5a5a5a;
        t.disabled = 0x787878;
    } else {
        t.foreground = 0x1b1b1b;
        t.focus = 0x000000;
        t.background = 0xfbfbfb;
        t.hover = 0xf0f0f0;
        t.pressed = 0xe6e6e6;
        t.border = 0x8a8a8a;
        t.disabled = 0xa0a0a0;
    }
    return t;
}

StyleScope::StyleScope(std::optional<StyleTokens> tokens, ElementLayout layout)
    : Element(layout), tokens_(std::move(tokens)) {}
void StyleScope::set_tokens(std::optional<StyleTokens> tokens) {
    if (tokens == tokens_) { return; }
    tokens_ = std::move(tokens);
    invalidate();
}
Command::Command(std::function<void()> action) {
    if (!action) { throw std::invalid_argument("A command needs an action"); }
    execute_ = std::make_shared<std::function<void()>>(std::move(action));
}
bool Command::execute() const {
    if (!enabled.get()) { return false; }
    const auto action = execute_;   // The action can release the last owner of the command.
    (*action)();
    return true;
}
State state_of(const TextBox& box) {
    auto s = box.selection();
    return {box.hovered(), box.pointer_pressed(), box.focused(), !box.interactive(), s.start != s.end, box.focus_visible()};
}
Control::Control(std::wstring name, long role, ElementLayout layout) : Element(layout) {
    set_accessibility({.name = std::move(name), .controlType = role});
    set_focusable(true);
    set_preferred_size({96, 32});
}
State Control::state() const {
    const auto* a = accessibility();
    const bool selected = a && (a->toggle ? a->toggle->on : a->selected.value_or(false));
    return {hovered(), pressed_, focused(), !interactive(), selected, focus_visible(), a && a->toggle && a->toggle->on};
}
std::wstring_view Control::name() const noexcept {
    return accessibility() ? std::wstring_view(accessibility()->name) : std::wstring_view{};
}
void Control::set_name(std::wstring name) {
    if (name == this->name()) { return; }
    if (!accessibility()) { throw std::logic_error("Control has no accessibility description"); }
    auto info = *accessibility();
    info.name = std::move(name);
    if (measure_) { invalidate_measure(); }
    set_accessibility(std::move(info));
}
void Control::set_label_measure(LabelMeasure measure) {
    if (!measure && !measure_) { return; }
    auto next = measure ? std::make_unique<LabelMeasure>(std::move(measure)) : nullptr;
    invalidate_measure();
    measure_ = std::move(next);
}
layout::Size Control::measure_content(layout::Size available) const {
    auto size = Element::measure_content(available);
    if (!measure_) { return size; }
    const auto label = (*measure_)(name());
    if (!std::isfinite(label.width) || !std::isfinite(label.height) || label.width < 0 || label.height < 0) {
        throw std::invalid_argument("Invalid label size");
    }
    return {std::max(size.width, label.width), std::max(size.height, label.height)};
}
void Control::set_renderer(Renderer fn) { renderer_ = std::move(fn); invalidate(); }
void Control::set_tokens(std::optional<StyleTokens> tokens) {
    if (tokens == tokens_) { return; }
    tokens_ = std::move(tokens);
    invalidate();
}
StyleTokens Control::tokens() const {
    if (tokens_) { return *tokens_; }
    for (auto* p = parent(); p; p = p->parent()) {
        if (auto* control = dynamic_cast<const Control*>(p); control && control->tokens_) { return *control->tokens_; }
        if (auto* scope = dynamic_cast<const StyleScope*>(p); scope && scope->tokens()) { return *scope->tokens(); }
    }
    return {};
}
bool Control::on_context_menu(const ContextMenuEvent& e) {
    if (!contextMenu_.connected()) { return false; }
    contextMenu_.emit(e);
    return true;
}
void Control::paint(ScopedSurfaceDraw& draw) {
    if (renderer_) { renderer_(draw, *this, state(), tokens()); }
}
void Control::set_pressed(bool value) {
    if (pressed_ != value) { pressed_ = value; invalidate(); }
}
void Control::on_focus_changed(bool gained) {
    if (!gained) { release_pointer(); set_pressed(false); }
}
void Control::on_capture_lost() noexcept {
    try { set_pressed(false); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
bool Pressable::on_pointer(const PointerEvent& e) {
    if (e.button != PointerEvent::Button::left) { return false; }
    if (e.kind == PointerEvent::Kind::down) {
        pointerArmed_ = capture_pointer();
        set_pressed(pointerArmed_);
        return true;
    }
    if (e.kind == PointerEvent::Kind::up && pointerArmed_) {
        const bool fire = hovered() && interactive();
        release_pointer();
        set_pressed(false);
        if (fire) { activate(); }
        return true;
    }
    return false;
}
void Pressable::on_capture_lost() noexcept { pointerArmed_ = false; Control::on_capture_lost(); }
void Pressable::on_hover_changed(bool inside) {
    if (pointerArmed_) { set_pressed(inside); }
    Control::on_hover_changed(inside);
}
bool Pressable::on_key(const KeyEvent& e) {
    if (!focused() || (e.key != VK_SPACE && e.key != VK_RETURN)) { return false; }
    if (e.alt || e.control) {
        if (!pointerArmed_ && e.key == VK_SPACE && !e.down) { set_pressed(false); }
        return false;
    }
    if (pointerArmed_ || (e.down && (e.keyData & (1L << 30)))) { return true; }
    if (e.key == VK_RETURN) {
        if (e.down) { activate(); }
    } else if (e.down) {
        set_pressed(true);
    } else if (state().pressed) {
        set_pressed(false);
        activate();
    }
    return true;
}
Button::Button(std::wstring name, std::shared_ptr<Command> command)
    : Pressable(std::move(name), UIA_ButtonControlTypeId), command_(std::move(command)) {
    if (!command_) { throw std::invalid_argument("A button needs a command"); }
    set_available(command_->enabled.get());
    availability_ = command_->enabled.on_change([this](bool) { set_available(command_->enabled.get()); });
    auto a = *accessibility();
    a.invoke = [this] { activate(); };
    set_accessibility(std::move(a));
}
Button::Button(std::wstring name, std::function<void()> action)
    : Button(std::move(name), std::make_shared<Command>(std::move(action))) {}
void Button::activate() { auto command = command_; command->execute(); }

// Only toggles drawn as switches need the gesture state. Measure a flick
// over recent movement, independently of the renderer's animation clock.
struct Toggle::Drag {
    explicit Drag(float distance) : travel(distance) {}
    const float travel;
    float threshold{};
    std::optional<float> start, position;
    struct Sample { float x; std::uint32_t time; };
    static constexpr unsigned window = 80;
    // One sample per ten milliseconds bounds storage even on a fast mouse.
    std::array<Sample, window / 10 + 1> samples{};
    unsigned count{};

    void record(const PointerEvent& e, float progress) {
        if (count && e.timeMs - samples[count - 1].time < 10) { return; }
        if (count == samples.size()) {
            std::move(samples.begin() + 1, samples.end(), samples.begin());
            --count;
        }
        samples[count++] = {progress * travel, e.timeMs};
    }

    bool destination(const PointerEvent& e, float end) const {
        for (unsigned i = 0; i < count; ++i) {
            const auto elapsed = e.timeMs - samples[i].time;
            if (elapsed == 0 || elapsed > window) { continue; }
            // Motion beyond either end of the track cannot flick the thumb back.
            const float dx = end * travel - samples[i].x;
            if (std::abs(dx) >= .11f * elapsed) { return dx > 0; }
            break;
        }
        return end > .5f;
    }
};

Toggle::Toggle(std::wstring name, bool checked) : Pressable(std::move(name), UIA_CheckBoxControlTypeId) {
    auto a = *accessibility();
    a.toggle = ElementAccessibility::Switch{checked, [this](bool on) { set_checked(on); }};
    set_accessibility(std::move(a));
}
Toggle::~Toggle() = default;
void Toggle::set_drag_travel(float dips) {
    if (!std::isfinite(dips) || dips < 0) { throw std::invalid_argument("Expected nonnegative toggle travel"); }
    if (dips == (drag_ ? drag_->travel : 0)) { return; }
    release_pointer();
    drag_ = dips ? std::make_unique<Drag>(dips) : nullptr;
}
std::optional<float> Toggle::drag_position() const noexcept {
    return drag_ ? drag_->position : std::nullopt;
}
bool Toggle::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    const bool left = e.button == PointerEvent::Button::left;
    if (!drag_) { return Pressable::on_pointer(e); }
    if (left && e.kind == Kind::down) {
        if (!drag_->start && Pressable::on_pointer(e) && drag_ && state().pressed) {
            const auto* window = host_window();
            const auto dpi = window ? window->dpi() : USER_DEFAULT_SCREEN_DPI;
            const float scale = static_cast<float>(dpi) / USER_DEFAULT_SCREEN_DPI;
            drag_->threshold = std::min(std::abs(GetSystemMetricsForDpi(SM_CXDRAG, dpi)) / scale, drag_->travel / 2);
            drag_->start = e.position.x;
            drag_->count = 0;
            drag_->record(e, checked() ? 1.f : 0.f);
        }
        return true;
    }
    if (!drag_->start || (e.kind != Kind::move && !(left && e.kind == Kind::up))) {
        return Pressable::on_pointer(e);
    }
    const float delta = e.position.x - *drag_->start;
    const float next = std::clamp((checked() ? 1.f : 0.f) + delta / drag_->travel, 0.f, 1.f);
    if (e.kind == Kind::move) { drag_->record(e, next); }
    if (!drag_->position && std::abs(delta) <= drag_->threshold) { return Pressable::on_pointer(e); }
    if (e.kind == Kind::up) {
        const bool value = drag_->destination(e, next);
        // Capture loss clears the preview before a listener can reenter.
        release_pointer();
        set_checked(value);
    } else if (drag_->position != next) {
        drag_->position = next;
        set_pressed(true);
        invalidate();
    }
    return true;
}
void Toggle::on_hover_changed(bool inside) {
    if (drag_position()) { Control::on_hover_changed(inside); }
    else { Pressable::on_hover_changed(inside); }
}
bool Toggle::on_key(const KeyEvent& e) {
    if (drag_ && drag_->start && e.down && e.key == VK_ESCAPE) {
        release_pointer();
        return true;
    }
    return Pressable::on_key(e);
}
void Toggle::on_capture_lost() noexcept {
    if (drag_) {
        drag_->start.reset();
        drag_->position.reset();
    }
    Pressable::on_capture_lost();
}
bool Toggle::checked() const noexcept { return accessibility()->toggle->on; }
void Toggle::set_checked(bool on) {
    if (checked() == on) { return; }
    if (drag_ && drag_->start) { release_pointer(); }
    auto a = *accessibility();
    a.toggle->on = on;
    set_accessibility(std::move(a));
    changed_.emit(on);
}
void Toggle::activate() { set_checked(!checked()); }

class RadioGroup::Radio final : public Pressable {
public:
    Radio(std::wstring label, bool selected, int position, int count)
        : Pressable(std::move(label), UIA_RadioButtonControlTypeId) {
        set_focusable(false);
        auto a = *accessibility();
        a.selected = selected;
        a.positionInSet = position;
        a.sizeOfSet = count;
        set_accessibility(std::move(a));
    }
    State state() const override {
        auto s = Pressable::state();
        if (s.selected && !s.disabled && parent()) {
            s.focused = parent()->focused();
            s.focusVisible = parent()->focus_visible();
        }
        return s;
    }
private:
    friend class RadioGroup;
    bool requesting_{};
    void activate() override { select_item(SelectionAction::select); }
    void on_enabled_changed(bool enabled) override {
        if (auto* group = dynamic_cast<RadioGroup*>(parent())) {
            if (enabled) { --group->disabled_; } else { ++group->disabled_; }
            group->set_available(group->disabled_ != group->children().size());
            if (accessibility()->selected == true) { group->notify_current_changed(); }
        }
    }
    bool automation_focusable() const noexcept override { return parent() && parent()->focusable(); }
    bool request_automation_focus() override {
        auto* group = parent();
        // Taking focus can ask for the current item before the selection changes.
        const auto previous = std::exchange(requesting_, true);
        const auto reset = wil::scope_exit([&] { requesting_ = previous; });
        return group && group->request_focus() && parent() == group && enabled() && select_item(SelectionAction::select);
    }
};

RadioGroup::RadioGroup(std::wstring name, std::vector<std::wstring> labels, std::size_t selected, layout::Axis axis)
    : Control(std::move(name), UIA_GroupControlTypeId, {ElementLayout::Kind::flex, axis}) {
    if (selected >= labels.size()) { throw std::invalid_argument("A radio group needs a selected option"); }
    if (labels.size() > INT_MAX) { throw std::length_error("Too many radio options"); }
    set_preferred_size({});
    for (std::size_t i = 0; i < labels.size(); ++i) {
        add(std::make_shared<Radio>(std::move(labels[i]), i == selected, static_cast<int>(i + 1), static_cast<int>(labels.size())));
    }
    auto a = *accessibility();
    a.selection = ElementAccessibility::Selection{false, true};
    a.selection->changed = [this] {
        notify_current_changed();
        changed_.emit(this->selected());
    };
    a.selection->current = [this]() -> wil::com_ptr<IRawElementProviderSimple> {
        Element* chosen{};
        for (const auto& item : children()) {
            const auto* radio = dynamic_cast<Radio*>(item.get());
            if (!radio || !radio->enabled()) { continue; }
            if (radio->requesting_) { return automation_peer(*item); }
            if (radio->accessibility()->selected == true) { chosen = item.get(); }
        }
        return chosen ? automation_peer(*chosen) : nullptr;
    };
    set_accessibility(std::move(a));
}
Control& RadioGroup::option(std::size_t index) const {
    if (index >= children().size()) { throw std::out_of_range("Invalid radio option"); }
    return dynamic_cast<Control&>(*children()[index]);
}
std::size_t RadioGroup::selected() const {
    const auto options = children();
    const auto chosen = std::ranges::find_if(options, [](const auto& item) { return item->accessibility()->selected == true; });
    return static_cast<std::size_t>(chosen - options.begin());
}
bool RadioGroup::select(std::size_t index) {
    return option(index).select_item(SelectionAction::select);
}
bool RadioGroup::on_key(const KeyEvent& e) {
    if (!focused() || !e.down || e.alt || e.control || e.shift) { return false; }
    const auto count = children().size();
    const bool back = e.key == VK_LEFT || e.key == VK_UP || e.key == VK_END;
    if (!back && e.key != VK_RIGHT && e.key != VK_DOWN && e.key != VK_HOME) { return e.key == VK_SPACE; }
    auto i = e.key == VK_HOME ? count - 1 : e.key == VK_END ? 0 : selected();
    for (std::size_t n = 0; n < count; ++n) {
        i = back ? (i ? i - 1 : count - 1) : (i + 1) % count;
        const auto chosen = children()[i];
        const auto focusRev = focus_revision();
        if (chosen->enabled() && option(i).select_item(SelectionAction::select)) { // Code can choose a collapsed option, keys pass it.
            if (focus_revision() == focusRev && chosen->parent() == this &&
                chosen->accessibility() && chosen->accessibility()->selected == true) {
                chosen->scroll_into_view();
            }
            break;
        }
    }
    return true;
}

Slider::Slider(std::wstring name, double minimum, double maximum, double value,
               double smallChange, double largeChange, layout::Axis axis)
    : Control(std::move(name), UIA_SliderControlTypeId), axis_(axis) {
    auto a = *accessibility();
    a.value = ElementAccessibility::RangeValue{value, minimum, maximum, smallChange, largeChange,
                                               [this](double v) { edit(v); }};
    set_accessibility(std::move(a));
    if (axis == layout::Axis::vertical) { set_preferred_size({32, 96}); }
}
double Slider::value() const noexcept { return std::get<ElementAccessibility::RangeValue>(accessibility()->value).value; }
void Slider::set_track_inset(float inset) {
    if (!std::isfinite(inset) || inset < 0) { throw std::invalid_argument("Expected a finite, nonnegative track inset"); }
    if (inset == trackInset_) { return; }
    trackInset_ = inset;
    invalidate();
}
void Slider::set_value(double v) {
    if (v == value()) { return; }
    set_accessible_value(v);
    changed_.emit(v);
}
void Slider::edit(double v) {
    if (v == value()) { return; }
    const bool dragging = state().pressed;
    if (dragging) { moved_ = true; }   // The drag goes on, and ends with one value.
    set_value(v);
    if (!dragging) { committed_.emit(value()); }
}
void Slider::on_capture_lost() noexcept {
    Control::on_capture_lost();
    if (!std::exchange(moved_, false)) { return; }
    // Not from here: the slider can be on its way out of the tree, or its window closing.
    lost_ = Lost{value(), layout_updates()};
    observe_layout();
    try { invalidate_measure(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}
void Slider::on_layout_updated() {
    observe_layout(false);
    const auto lost = std::exchange(lost_, std::nullopt);
    // Another callback of this update can have hidden it.
    for (const Element* p = this; p; p = p->parent()) { if (p->collapsed()) { return; } }
    // It was hidden during an update since then, or the application has gone on from there.
    if (!lost || lost->updates != layout_updates() || lost->value != value()) { return; }
    committed_.emit(value());
}
bool Slider::on_pointer(const PointerEvent& e) {
    if (e.kind == PointerEvent::Kind::down && e.button == PointerEvent::Button::left) {
        moved_ = false;
        set_pressed(capture_pointer());
    }
    if (!state().pressed || (e.kind != PointerEvent::Kind::move && e.button != PointerEvent::Button::left)) { return false; }
    const auto b = bounds();
    const bool vertical = axis_ == layout::Axis::vertical;
    const auto length = vertical ? b.height : b.width;
    const bool up = e.kind == PointerEvent::Kind::up;
    bool moved{};
    {
        // The last position is a step of the drag as well. A handler can throw there, or have ended the drag.
        const auto ended = wil::scope_exit([&] { if (up) { release_pointer(); } });
        if (length > 0) {
            const double span = double(length) - 2.0 * trackInset_;
            const double position = vertical ? double(length) - e.position.y : double(e.position.x);
            const auto fraction = span > 0 ? std::clamp((position - trackInset_) / span, 0., 1.)
                                           : std::clamp(position / length, 0., 1.);
            const auto& r = std::get<ElementAccessibility::RangeValue>(accessibility()->value);
            const auto next = std::lerp(r.minimum, r.maximum, fraction);
            moved_ = moved_ || next != value();
            set_value(next);
        }
        if (up && state().pressed) { moved = std::exchange(moved_, false); }
    }
    if (moved) { committed_.emit(value()); }
    return true;
}

Splitter::Splitter(std::wstring name, double minimum, double maximum, double value, layout::Axis axis, double step)
    : Control(std::move(name), UIA_ThumbControlTypeId), axis_(axis) {
    if (step <= 0) { throw std::invalid_argument("A splitter needs a positive step"); }
    const bool across = axis == layout::Axis::horizontal;
    set_preferred_size(across ? layout::Size{9, 0} : layout::Size{0, 9});
    set_cursor(across ? Cursor::resize_horizontal : Cursor::resize_vertical);
    set_focus_on_press(false);
    auto a = *accessibility();
    a.value = ElementAccessibility::RangeValue{value, minimum, maximum, step, step * 4,
                                              [this](double v) { resize(v); }};
    set_accessibility(std::move(a));
}
double Splitter::value() const noexcept { return std::get<ElementAccessibility::RangeValue>(accessibility()->value).value; }
void Splitter::set_range(double minimum, double maximum, double value) {
    const auto& range = std::get<ElementAccessibility::RangeValue>(accessibility()->value);
    if (minimum == range.minimum && maximum == range.maximum) {
        if (range.value != value) { set_accessible_value(value); }
        return;
    }
    auto a = *accessibility();
    auto& r = std::get<ElementAccessibility::RangeValue>(a.value);
    r.minimum = minimum;
    r.maximum = maximum;
    r.value = value;
    set_accessibility(std::move(a));
}
void Splitter::resize(double next) {
    const bool dragging = state().pressed;
    if (dragging) { release_pointer(); }
    if (value() == next && !(dragging && moved_)) { return; }
    set_accessible_value(next);
    resized_.emit(next, true);
}
bool Splitter::on_key(const KeyEvent& e) {
    // RangeValue increases upwards. A splitter follows the pointer down the page.
    if (!focused() || !e.down || e.alt || e.control || e.shift) { return false; }
    const auto& r = std::get<ElementAccessibility::RangeValue>(accessibility()->value);
    double next = r.value;
    switch (e.key) {
    case VK_UP: next -= r.smallChange; break;
    case VK_DOWN: next += r.smallChange; break;
    case VK_PRIOR: next -= r.largeChange; break;
    case VK_NEXT: next += r.largeChange; break;
    default: return false;
    }
    resize(std::clamp(next, r.minimum, r.maximum));
    return true;
}
bool Splitter::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    if (e.kind != Kind::move && e.button != PointerEvent::Button::left) { return false; }
    if (e.kind == Kind::down ? state().pressed : !state().pressed) { return false; }
    if (e.kind != Kind::down && e.kind != Kind::move && e.kind != Kind::up) { return false; }
    // The splitter itself moves during the drag. Keep the grab point in the viewport.
    const auto box = viewport_bounds();
    const double at = axis_ == layout::Axis::horizontal ? box.x + e.position.x : box.y + e.position.y;
    if (e.kind == Kind::down) {
        if (!capture_pointer()) { return false; }
        offset_ = value() - at;
        last_ = at;
        moved_ = false;
        set_pressed(true);
        return true;
    }
    const auto& r = std::get<ElementAccessibility::RangeValue>(accessibility()->value);
    // Layout may have rounded or clamped the size since the last move.
    const auto next = at == last_ ? r.value : std::clamp(offset_ + at, r.minimum, r.maximum);
    last_ = at;
    const bool changed = next != r.value;
    if (changed) {
        moved_ = true;
        set_accessible_value(next);
        if (!state().pressed) { return true; }
    }
    if (e.kind == Kind::up) {
        release_pointer();
        if (moved_) { resized_.emit(value(), true); }
    } else if (changed) { resized_.emit(value(), false); }
    return true;
}

ScrollView::ScrollView(std::wstring name, layout::Axis axis, float viewportLength)
    : Control(std::move(name), UIA_PaneControlTypeId, {ElementLayout::Kind::scroll, axis, 0, 1, viewportLength}), axis_(axis) {
    set_preferred_size(axis == layout::Axis::vertical ? layout::Size{96, viewportLength} : layout::Size{viewportLength, 32});
    observe_layout();
}
void ScrollView::on_layout_updated() {
    if ((dragging_ || barHovered_) && !thumb()) {
        barHovered_ = false;
        if (dragging_) { release_pointer(); }
    }
    const auto box = content_viewport();
    const ScrollPosition now{scroll_offset(), scroll_limit(), axis_ == layout::Axis::vertical ? box.height : box.width};
    if (now == last_) { return; }
    last_ = now;
    scrolled_.emit(now);
}
void ScrollView::set_content(std::shared_ptr<Element> content) {
    if (!children().empty()) {
        if (children().front() == content) { return; }
        if (content) { validate_child(content.get()); }
        auto old = children().front();
        remove(*old);
        try { if (content) { add(std::move(content)); } }
        catch (...) { add(std::move(old)); throw; }
    } else if (content) { add(std::move(content)); }
}
namespace {
constexpr float barInset = 2, barThin = 2, barWide = 6, barReach = 12, thumbMinimum = 24;
}
std::optional<ScrollView::Thumb> ScrollView::thumb() const {
    const auto limit = scroll_limit();
    const auto view = content_viewport();
    const auto viewport = axis_ == layout::Axis::vertical ? view.height : view.width;
    const float track = viewport - 2 * barInset;
    if (!scrollbar_ || limit <= 0 || track <= 0) { return std::nullopt; }
    const auto scaled = static_cast<float>(track * viewport / (viewport + limit));
    const float length = std::min(track, std::max(thumbMinimum, scaled));
    const float fraction = static_cast<float>(std::clamp(scroll_offset() / limit, 0.0, 1.0));
    return Thumb{barInset + (track - length) * fraction, length, track};
}
bool ScrollView::claims_pointer(layout::Point p) const {
    if (!thumb()) { return false; }
    const auto view = content_viewport();
    // The track follows the viewport along the scrolling axis and the outer edge across it.
    return axis_ == layout::Axis::vertical
        ? p.y >= view.y && p.y < view.y + view.height && p.x >= bounds().width - barReach
        : p.x >= view.x && p.x < view.x + view.width && p.y >= bounds().height - barReach;
}
float ScrollView::scrollbar_gutter() const {
    return thumb() ? barReach : 0;
}
void ScrollView::set_scrollbar(bool visible) {
    if (scrollbar_ == visible) { return; }
    scrollbar_ = visible;
    if (!visible) { dragging_ = false; barHovered_ = false; release_pointer(); }
    invalidate_measure();
}
void ScrollView::set_scrollbar_renderer(ScrollbarRenderer renderer) {
    scrollbarRenderer_ = std::move(renderer);
    invalidate();
}
void ScrollView::set_overlay_renderer(Renderer renderer) {
    overlayRenderer_ = renderer ? std::make_unique<Renderer>(std::move(renderer)) : nullptr;
    invalidate();
}
layout::Rect ScrollView::scrollbar_rect() const noexcept {
    const auto view = content_viewport();
    if (axis_ == layout::Axis::vertical) {
        const float x = std::max(0.f, bounds().width - barReach);
        return {x, view.y, bounds().width - x, view.height};
    }
    const float y = std::max(0.f, bounds().height - barReach);
    return {view.x, y, view.width, bounds().height - y};
}
void ScrollView::invalidate_scrollbar() {
    if (scrollbarRenderer_) { invalidate(); }
    else { invalidate(scrollbar_rect()); }
}
void ScrollView::set_bar_hovered(bool value) {
    if (barHovered_ != value) { barHovered_ = value; invalidate_scrollbar(); }
}
bool ScrollView::on_pointer(const PointerEvent& e) {
    const bool vertical = axis_ == layout::Axis::vertical;
    const auto view = content_viewport();
    const float along = vertical ? e.position.y - view.y : e.position.x - view.x;
    const auto t = thumb();
    if (e.kind == PointerEvent::Kind::move) { set_bar_hovered(hovered() && claims_pointer(e.position)); }
    if (dragging_ && t) {
        if (e.kind == PointerEvent::Kind::move) {
            const float room = t->track - t->length;
            if (room > 0) {
                const auto fraction = std::clamp((double(along) - grab_ - barInset) / room, 0.0, 1.0);
                set_scroll_offset(fraction * scroll_limit());
            }
            return true;
        }
        if (e.kind == PointerEvent::Kind::up && e.button == PointerEvent::Button::left) {
            barHovered_ = hovered() && claims_pointer(e.position);
            release_pointer();
            return true;
        }
    }
    if (!t || e.kind != PointerEvent::Kind::down || e.button != PointerEvent::Button::left || !claims_pointer(e.position)) {
        return false;
    }
    if (along >= t->start && along < t->start + t->length) {
        grab_ = along - t->start;
        dragging_ = capture_pointer();
        if (dragging_) { invalidate_scrollbar(); }
    } else {
        const auto page = vertical ? view.height : view.width;
        const auto next = scroll_offset() + (along < t->start ? -page : page);
        set_scroll_offset(std::clamp(next, 0.0, scroll_limit()));
    }
    return true;
}
void ScrollView::on_hover_changed(bool inside) {
    const bool wasBar = barHovered_;
    if (!inside) { barHovered_ = false; }
    if (has_renderer() || overlayRenderer_ || scrollbarRenderer_) { Control::on_hover_changed(inside); }
    else if (wasBar) { invalidate(scrollbar_rect()); }
}
void ScrollView::on_capture_lost() noexcept {
    if (dragging_) {
        dragging_ = false;
        try { invalidate_scrollbar(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    }
    Control::on_capture_lost();
}
void ScrollView::paint_over(ScopedSurfaceDraw& draw) {
    paint_scrollbar(draw);
    if (overlayRenderer_) { (*overlayRenderer_)(draw, *this, state(), tokens()); }
}
void ScrollView::paint_scrollbar(ScopedSurfaceDraw& draw) {
    const auto t = thumb();
    if (!t) { return; }
    const auto tokens = this->tokens();
    const bool wide = barHovered_ || dragging_;
    const float thickness = wide ? barWide : barThin;
    const bool vertical = axis_ == layout::Axis::vertical;
    const auto b = content_viewport();
    const float edge = (vertical ? bounds().width : bounds().height) - barInset - thickness;
    const auto rect = [&](float start, float length) {
        return vertical ? layout::Rect{edge, b.y + start, thickness, length}
                        : layout::Rect{b.x + start, edge, length, thickness};
    };
    const Scrollbar bar{rect(barInset, t->track), rect(t->start, t->length), barHovered_, dragging_};
    if (scrollbarRenderer_) {
        scrollbarRenderer_(draw, *this, bar, tokens);
        return;
    }
    const auto fill = [&](layout::Rect r, float alpha) {
        draw.context()->FillRoundedRectangle({{r.x, r.y, r.x + r.width, r.y + r.height}, thickness / 2, thickness / 2},
            draw.solid_brush(tokens.foreground, alpha));
    };
    if (wide) { fill(bar.track, 0.08f); }
    fill(bar.thumb, wide ? 0.6f : 0.4f);
}
bool ScrollView::on_key(const KeyEvent& e) {
    if (!e.down || e.control || e.alt || e.shift) { return false; }
    const bool vertical = axis_ == layout::Axis::vertical;
    const auto view = content_viewport();
    const auto page = vertical ? view.height : view.width;
    auto next = scroll_offset();
    if (e.key == VK_HOME) { next = 0; }
    else if (e.key == VK_END) { next = scroll_limit(); }
    else if (e.key == VK_PRIOR) { next -= page; }
    else if (e.key == VK_NEXT) { next += page; }
    else if (e.key == (vertical ? VK_UP : VK_LEFT)) { next -= 16; }
    else if (e.key == (vertical ? VK_DOWN : VK_RIGHT)) { next += 16; }
    else { return false; }
    next = std::clamp(next, 0.0, scroll_limit());
    if (next == scroll_offset()) { return false; }
    set_scroll_offset(next);
    return true;
}
}
