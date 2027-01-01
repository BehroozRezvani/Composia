#include <composia/CompositionWindowTarget.hpp>
#include <composia/Element.hpp>
#include <composia/HostedVisual.hpp>
#include <composia/HostedWindow.hpp>
#include <composia/Native.hpp>
#include "ElementAutomation.hpp"
#include <algorithm>

namespace composia {
template<class Handler>
bool ElementTree::bubble(Element& target, Handler&& handle) {
    // A nested dispatch gets independent storage. Ordinary pointer moves reuse the buffer.
    auto path = std::move(route_);
    const auto recycle = wil::scope_exit([&] { path.clear(); route_.swap(path); });
    for (auto* p = &target; p; p = p->parent_) {
        path.push_back({reference(p), {}});
    }
    layout::Point origin{};
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        const auto b = it->element->bounds();
        origin.x += b.x;
        origin.y += b.y;
        it->origin = origin;
    }
    for (const auto& [element, position] : path) {
        if (windowReleased_) { return false; }
        if (element->tree_ == this && handle(*element, position)) { return true; }
    }
    return false;
}

Cursor ElementTree::cursor_at(layout::Point position) {
    const Window::DispatchScope dispatch{ownerWindow_};
    if (windowReleased_) { return Cursor::arrow; }
    auto* hit = captured_ ? captured_ : hit_test(position);
    if (windowReleased_) { return Cursor::arrow; }
    for (auto* p = hit; p;) {
        const auto keep = reference(p);
        if (!p->enabled()) { p = p->parent_; continue; }
        const auto box = p->viewport_bounds();
        if (const auto cursor = p->cursor_at({position.x - box.x, position.y - box.y})) { return *cursor; }
        if (windowReleased_ || p->tree_ != this) { return Cursor::arrow; }
        p = p->parent_;
    }
    return Cursor::arrow;
}

bool ElementTree::press_keeps_focus(layout::Point position) {
    const Window::DispatchScope dispatch{ownerWindow_};
    for (auto* p = captured_ ? captured_ : hit_test(position); p; p = p->parent_) {
        if (p->focusable_) { return !p->focusOnPress_; }
    }
    return false;
}

bool ElementTree::pointer(PointerEvent event) {
    // A nested pointer dispatch or leave supersedes this event; layout-driven hover updates do not.
    // A captured release still completes if only non-gesture or other-button input intervened on the same capture.
    const Window::DispatchScope dispatch{ownerWindow_};
    if (windowReleased_) { return false; }
    const auto revision = ++pointerRevision_;
    const auto button = static_cast<std::size_t>(event.button);
    const bool buttonEdge = (event.kind == PointerEvent::Kind::down || event.kind == PointerEvent::Kind::up) &&
        button < std::size(buttonRevisions_);
    const auto buttonRevision = buttonEdge ? ++buttonRevisions_[button] : 0;
    const auto capture = captureRevision_;
    const auto sameGesture = [&] {
        return capture == captureRevision_ && (!buttonEdge || buttonRevision == buttonRevisions_[button]);
    };
    const auto keepRelease = [&] {
        return event.kind == PointerEvent::Kind::up && captured_ && sameGesture();
    };
    const auto previousPointer = std::exchange(pointerAt_, std::nullopt);
    const bool previousMoved = std::exchange(pointerMoved_, false);
    const auto previousActive = std::exchange(activePointerRevision_, revision);
    const auto restorePointer = wil::scope_exit([this, previousMoved, previousActive] noexcept {
        pointerMoved_ = previousMoved;
        activePointerRevision_ = previousActive;
    });
    repeats_ = 0;
    auto* hit = hit_test(event.position);
    if (windowReleased_) { return false; }
    if (revision != pointerRevision_) {
        if (!keepRelease()) { return false; }
    } else {
        pointerAt_ = event.position;
        pointerMoved_ = event.kind == PointerEvent::Kind::move && previousPointer &&
            (previousPointer->x != event.position.x || previousPointer->y != event.position.y);
        const bool stillHit = update_hover(hit);
        if (windowReleased_) { return false; }
        if (revision != pointerRevision_) {
            if (!keepRelease()) { return false; }
        } else if (event.kind == PointerEvent::Kind::up && !sameGesture()) {
            return false;
        } else if (!captured_ || event.kind == PointerEvent::Kind::wheel) {
            hit = stillHit ? hovered_ : nullptr;
        }
    }
    auto* target = captured_ && event.kind != PointerEvent::Kind::wheel ? captured_ : hit;
    if (event.kind == PointerEvent::Kind::wheel) {
        while (target && !target->enabled()) { target = target->parent_; }
    }
    if (!target || !target->enabled()) { return false; }
    if (event.kind == PointerEvent::Kind::down && event.button == PointerEvent::Button::left && pressFocus_) {
        const auto keepTarget = reference(target);
        for (auto* p = target; p; p = p->parent_) {
            if (!p->focusable_) { continue; }
            if (p->focusOnPress_) { focus_impl(p, false); }
            break;
        }
        if (windowReleased_ || revision != pointerRevision_ || target->tree_ != this || !target->enabled()) { return false; }
    }
    const auto viewportPosition = event.position;
    const auto wheelAxis = (event.wheelAxis == layout::Axis::vertical &&
        (event.modifiers & MK_SHIFT) && !(event.modifiers & MK_CONTROL))
        ? layout::Axis::horizontal : event.wheelAxis;
    return bubble(*target, [&](Element& element, layout::Point origin) {
        event.position = {viewportPosition.x - origin.x, viewportPosition.y - origin.y};
        if (element.on_pointer(event)) { return true; }
        if (!windowReleased_ && element.tree_ == this && event.kind == PointerEvent::Kind::wheel &&
            element.layout_.kind == ElementLayout::Kind::scroll && element.layout_.axis == wheelAxis) {
            // As far per detent as the system asks: lines of 16 DIPs, or the viewport's length.
            constexpr float line = 16;
            const float step = event.wheelPages ? std::max(line, element.scroll_viewport()) : event.wheelLines * line;
            const auto offset = std::clamp(element.scrollOffset_ - double(event.wheelDelta) * step, 0.0, element.scrollLimit_);
            if (offset != element.scrollOffset_) {
                element.set_scroll_offset(offset);
                return true;
            }
        }
        return false;
    });
}

bool Element::hovered() const noexcept { return hover_; }

void ElementTree::leave_hover(Element* ancestor) {
    const auto revision = hoverRevision_;
    while (revision == hoverRevision_ && hovered_ != ancestor && (!ancestor || ancestor->hover_)) {
        const auto previous = reference(hovered_);
        hovered_ = previous->parent_;
        previous->hover_ = false;
        previous->on_hover_changed(false);
    }
}

bool ElementTree::update_hover(Element* next) {
    const auto revision = ++hoverRevision_;
    if (hovered_ == next) { return true; }
    // Pin the incoming path before any leave handler can detach it. Publish one edge at
    // a time so removal and nested input always see a complete chain of hovered ancestors.
    auto path = std::move(route_);
    const auto recycle = wil::scope_exit([&] { path.clear(); route_.swap(path); });
    auto* common = next;
    while (common && !common->hover_) {
        path.push_back({reference(common), {}});
        common = common->parent_;
    }
    const auto keepCommon = reference(common);
    leave_hover(common);
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        auto& element = *it->element;
        if (revision != hoverRevision_ || element.tree_ != this || element.collapsed_ || element.parent_ != hovered_) { break; }
        hovered_ = &element;
        element.hover_ = true;
        element.on_hover_changed(true);
    }
    // A layout refresh from an enter handler may already have reached the intended hit.
    return hovered_ == next;
}
void ElementTree::pointer_leave() {
    const Window::DispatchScope dispatch{ownerWindow_};
    ++pointerRevision_;
    pointerAt_.reset();
    update_hover(nullptr);
}

bool Element::request_focus() {
    return host_window() ? host_window()->focus_element(*this) : tree_ && tree_->focus(this);
}
bool Element::capture_pointer() {
    if (!tree_ || !interactive()) { return false; }
    if (tree_->captured_ == this) { return true; }
    auto* const tree = tree_;
    auto* const window = host_window();
    const Window::DispatchScope dispatch{tree->ownerWindow_};
    const auto keep = tree->reference(this);
    if (tree->captured_) {
        tree->release_capture();
        if (tree_ != tree || host_window() != window || !interactive()) { return false; }
        if (tree->captured_) { return tree->captured_ == this; }
    }
    if (window) {
        // SetCapture calls the old window synchronously. A handler can even close this host.
        const auto root = tree->root_;
        window->capture_pointer();
        if (root->tree_ != tree || tree->window_ != window) { return false; }
        if (tree->captured_) { return tree->captured_ == this; }
        if (tree_ != tree || !interactive() || !window->pointer_captured()) {
            window->release_pointer();
            return false;
        }
    }
    tree->captured_ = this;
    ++tree->captureRevision_;
    return true;
}
void ElementTree::release_capture() noexcept {
    if (auto* previous = std::exchange(captured_, nullptr)) {
        const Window::DispatchScope dispatch{ownerWindow_};
        const auto keep = reference(previous);
        ++captureRevision_;
        if (window_) { window_->release_pointer(); }
        previous->on_capture_lost();
    }
}
void Element::release_pointer() noexcept {
    if (tree_ && tree_->captured_ == this) { tree_->release_capture(); }
}

bool ElementTree::key(const KeyEvent& event) {
    const Window::DispatchScope dispatch{ownerWindow_};
    if (windowReleased_) { return false; }
    update_layout();
    if (windowReleased_) { return false; }
    if (focused_ && bubble(*focused_, [&](Element& element, layout::Point) {
        return element.on_key(event) || (!windowReleased_ && element.tree_ == this && element.accessibility_ && element.accessibility_key(event));
    })) {
        return true;
    }
    if (windowReleased_) { return false; }
    constexpr unsigned tab = 0x09;
    return event.down && event.key == tab && !event.alt && !event.control && move_focus(event.shift);
}
bool ElementTree::context_menu(std::optional<layout::Point> position) {
    const Window::DispatchScope dispatch{ownerWindow_};
    if (windowReleased_) { return false; }
    update_layout();
    if (windowReleased_) { return false; }
    Element* target{};
    layout::Point at{};
    if (position) {
        target = hit_test(*position);
        if (windowReleased_) { return false; }
        at = *position;
    } else if (focused_) {
        target = focused_;
        const auto visible = focused_->viewport_bounds(true);
        at = {visible.x, visible.y + visible.height};
    }
    if (!target || !target->enabled()) { return false; }
    return bubble(*target, [&](Element& element, layout::Point origin) {
        return element.on_context_menu({{at.x - origin.x, at.y - origin.y}, !position});
    });
}

bool ElementTree::text_input(std::wstring_view text) {
    const Window::DispatchScope dispatch{ownerWindow_};
    return !windowReleased_ && focused_ && focused_->enabled() && bubble(*focused_, [&](Element& e, layout::Point) {
        return e.on_text_input(text);
    });
}

bool ElementTree::focus(Element* element) { return focus_impl(element, true); }

bool ElementTree::focus_impl(Element* element, bool scroll) {
    root_->check_mutation();
    if (element && (element->tree_ != this || windowReleased_)) { return false; }
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto next = reference(element);
    // Moved from a layout hook, the focus would reveal bounds still settling: it moves after.
    if (updatingLayout_ && element) {
        pendingFocus_ = next;
        pendingFocusWindow_ = false;
        pendingFocusScroll_ = scroll;
        return true;
    }
    pendingFocus_.reset();
    pendingFocusWindow_ = false;
    pendingFocusScroll_ = true;
    if (element) {
        update_layout(); // A hover callback may remove or disable the prospective focus.
        if (windowReleased_ || element->tree_ != this || !element->focusable_ ||
            !element->enabled() || (window_ && !window_->enabled())) { return false; }
        for (auto* p = element; p; p = p->parent_) {
            if (p->detaching_) { return false; }
        }
        if (!element->reveal(false)) { return false; }
        if (windowReleased_ || element->tree_ != this) { return false; }
        if (scroll) {
            element->reveal(true);
            if (windowReleased_ || element->tree_ != this) { return false; }
        }
    }
    lostFocus_ = {};
    change_focus(element);
    return focused_ == element;
}

void ElementTree::change_focus(Element* element) {
    if (focused_ == element) { return; }
    const Window::DispatchScope dispatch{ownerWindow_};
    ++focusRevision_;
    const auto previous = reference(focused_), next = reference(element);
    focused_ = element;
    if (previous) {
        previous->invalidate();
        if (!windowReleased_) {
            for (auto* p = previous.get(); p; p = p->parent_) {
                if (p->relayoutOnFocusExit_ && !p->detaching_ && !p->contains_focus()) {
                    p->relayoutOnFocusExit_ = false;
                    p->mark_layout(false);
                }
            }
        }
        previous->on_focus_changed(false);
    }
    if (windowReleased_ && element) {
        if (focused_ == element) { focused_ = nullptr; }
        return;
    }
    if (window_ && focused_ == element) {
        window_->sync_ime();
        if (windowReleased_ || focused_ != element) { return; }
    }
    if (next && focused_ == element) { next->invalidate(); next->on_focus_changed(true); }
    if (window_ && window_->focused()) { ElementAutomation::focus_changed(*window_); }
}

// The focused element can no longer have the focus. Its handler may already choose another.
void ElementTree::lose_focus() {
    lostFocus_ = {reference(focused_)};
    change_focus(nullptr);
}

Element* Element::last_descendant() noexcept {
    auto* p = this;
    while (!p->children_.empty()) { p = p->children_.back().get(); }
    return p;
}

std::shared_ptr<Element> ElementTree::reference(Element* element) const noexcept {
    if (!element) { return {}; }
    return element->parent_ ? element->parent_->children_[element->siblingIndex_] : root_;
}

Element* Element::adjacent(bool backwards) noexcept {
    if (backwards) {
        if (!parent_ || siblingIndex_ == 0) { return parent_; }
        return parent_->children_[siblingIndex_ - 1]->last_descendant();
    }
    if (!children_.empty()) { return children_.front().get(); }
    for (auto* p = this; p->parent_; p = p->parent_) {
        const auto& siblings = p->parent_->children_;
        if (p->siblingIndex_ + 1 < siblings.size()) { return siblings[p->siblingIndex_ + 1].get(); }
    }
    return nullptr;
}

Element* ElementTree::next_focus(bool backwards, bool wrap) {
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto invalid = [&] {
        return windowReleased_ || (ownerWindow_ && ownerWindow_->retiring_ && ownerWindow_->dispatchDepth_ == 1);
    };
    // Handlers of the layout can take away the element to start from, so it is chosen afterwards.
    update_layout();
    if (invalid()) { return nullptr; }
    Element* found{};
    if (const auto lost = focused_ ? nullptr : lostFocus_.at.lock(); lost && lost->tree_ == this) {
        found = find_focus(lost.get(), backwards, wrap, backwards && lostFocus_.after);
    } else {
        found = find_focus(focused_, backwards, wrap, false);
    }
    return invalid() ? nullptr : found;
}

Element* ElementTree::next_focus_from(Element* from, bool backwards, bool wrap) {
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto keepFrom = reference(from);
    const auto invalid = [&] {
        return windowReleased_ || (ownerWindow_ && ownerWindow_->retiring_ && ownerWindow_->dispatchDepth_ == 1);
    };
    update_layout();
    if (invalid() || (from && from->tree_ != this)) { return nullptr; }
    auto* found = find_focus(from, backwards, wrap, false);
    return invalid() ? nullptr : found;
}

Element* ElementTree::find_focus(Element* from, bool backwards, bool wrap, bool inclusive) {
    const auto first = [&] { return backwards ? root_->last_descendant() : root_.get(); };
    auto* candidate = !from ? first() : inclusive ? from : from->adjacent(backwards);
    for (;;) {
        if (windowReleased_) { return nullptr; }
        if (!candidate) {
            if (!wrap || !from) { return nullptr; }
            candidate = first();
            wrap = false;
        }
        if (candidate->focusable_ && candidate->enabled()) {
            const auto keepCandidate = reference(candidate);
            const bool revealed = candidate->reveal(false);
            if (windowReleased_ || candidate->tree_ != this) { return nullptr; }
            if (revealed) { return candidate; }
        }
        candidate = candidate->adjacent(backwards);
    }
}

bool ElementTree::move_focus(bool backwards, bool wrap) {
    const Window::DispatchScope dispatch{ownerWindow_};
    if (windowReleased_) { return false; }
    auto* next = next_focus(backwards, wrap);
    return !windowReleased_ && next && focus(next);
}

void ElementTree::place_windows() {
    if (!window_ || (hosted_.empty() && visuals_.empty())) { return; }
    const Window::DispatchScope dispatch{ownerWindow_};
    update_layout();
    if (!window_) { return; }   // Closed by a handler of the layout.
    for (auto* visual : visuals_) { visual->place(*window_); }
    if (hosted_.empty()) { return; }
    // A synchronized resize lays out first. Native windows move once their parent has its size,
    // and shared panes with the content.
    RECT client{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(window_->hwnd(), &client));
    const auto [width, height] = window_->client_pixels();
    const bool ahead = client.right != width || client.bottom != height;
    // Moving a window sends messages; a handler can detach other hosted elements meanwhile.
    const auto snapshot = hosted_;
    for (auto* hosted : snapshot) {
        if (!window_ || std::ranges::find(hosted_, hosted) == hosted_.end()) { continue; }
        if (ahead && !CompositionWindowTarget::hosts_children(hosted->hwnd())) { schedule(); }
        else { hosted->place(*window_); }
    }
}

}
