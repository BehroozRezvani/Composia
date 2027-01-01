#include <composia/Element.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/HostedVisual.hpp>
#include <composia/HostedWindow.hpp>
#include "ElementAutomation.hpp"
#include "Logging.hpp"
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <cmath>
#include <ranges>
#include <stdexcept>

namespace composia {
namespace {
using layout::Point;
using layout::Rect;
using layout::Size;

bool empty(Rect r) { return r.width <= 0 || r.height <= 0; }
Rect intersection(Rect a, Rect b) {
    const float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::min(a.x + a.width, b.x + b.width) - x,
                  std::min(a.y + a.height, b.y + b.height) - y};
}
Rect own_clip(Rect bounds, const std::optional<Rect>& clip) {
    const Rect box{0, 0, bounds.width, bounds.height};
    return clip ? intersection(box, *clip) : box;
}
void validate_size(Size s) {
    if (!std::isfinite(s.width) || !std::isfinite(s.height) || s.width < 0 || s.height < 0) {
        throw std::invalid_argument("Element dimensions must be finite and nonnegative");
    }
}
}

// Construct beside the destructor so only the host-facing code needs the complete
// accessibility descriptor. Measurement and arrangement use just the element API.
Element::Element(ElementLayout value) : layout_(value) { validate_layout(value); }

Element::~Element() {
    for (auto& child : children_) { child->parent_ = nullptr; }
}

void Element::check_mutation() const {
    if (tree_ && tree_->traversing_) { throw std::logic_error("Cannot edit the tree during layout or painting"); }
}

void Element::attach(ElementTree* tree) noexcept {
    if (tree_ && !tree) {
        if (tree_->captured_ == this) { tree_->release_capture(); }
        if (tree_->hovered_ == this) { tree_->hovered_ = nullptr; }
        hover_ = false;
        ElementAutomation::detach(*this);
        on_detaching();
    }
    if (hostsWindow_ && tree_ != tree) {
        auto* self = static_cast<HostedWindow*>(this);
        if (tree_) { std::erase(tree_->hosted_, self); }
        if (tree) {
            try { tree->hosted_.push_back(self); }
            catch (...) { LOG_CAUGHT_EXCEPTION(); }
        }
    }
    if (hostsVisual_ && tree_ != tree) {
        auto* self = static_cast<HostedVisual*>(this);
        if (tree_) { std::erase(tree_->visuals_, self); }
        if (tree) {
            try { tree->visuals_.push_back(self); }
            catch (...) { LOG_CAUGHT_EXCEPTION(); }
        }
    }
    tree_ = tree;
    for (auto& child : children_) { child->attach(tree); }
}

void Element::notify_graphics_recreated() noexcept {
    on_graphics_recreated();
    for (auto& child : children_) { child->notify_graphics_recreated(); }
}

void Element::add(std::shared_ptr<Element> child) {
    insert(children_.size(), std::move(child));
}

void Element::validate_child(const Element* child) const {
    if (!child || child->parent_ || child->tree_) { throw std::invalid_argument("Expected an unattached child"); }
    for (auto* p = this; p; p = p->parent_) {
        if (p == child) { throw std::invalid_argument("An element cannot contain an ancestor"); }
    }
}

void Element::insert(std::size_t index, std::shared_ptr<Element> child) {
    check_mutation();
    if (index > children_.size()) { throw std::out_of_range("Invalid child index"); }
    validate_child(child.get());
    if (layout_.kind == ElementLayout::Kind::scroll && !children_.empty()) {
        throw std::invalid_argument("A scroll element accepts one child");
    }
    children_.insert(children_.begin() + index, child);
    for (auto i = index; i < children_.size(); ++i) { children_[i]->siblingIndex_ = i; }
    child->parent_ = this;
    child->basis_ = -1; // A previous parent may have measured along the other axis.
    child->attach(tree_);
    orderDirty_ = true;
    // A reattached subtree can already have the exact box it will receive in this parent.
    child->invalidate();
    mark_layout(layout_.kind != ElementLayout::Kind::canvas);
    ElementAutomation::reconcile_selection(*this, child.get());
    ElementAutomation::structure(*this);
}

void ElementTree::remove_child(Element& parent, Element& child) {
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto keepParent = reference(&parent);
    const auto keepChild = parent.children_[child.siblingIndex_];
    child.detaching_ = true;
    const auto reset = wil::scope_exit([&] { child.detaching_ = false; });
    child.invalidate();
    for (auto* p = focused_; p; p = p->parent_) {
        if (p == &child) { lose_focus(); break; }
    }
    if (parent.tree_ == this && child.hover_) { leave_hover(&parent); }
    child.attach(nullptr);
    if (parent.tree_ == this) {
        // The place where the focus was lost goes with the child. What comes before it stays. A hosted window
        // records its own while it detaches.
        const auto at = lostFocus_.at.lock();
        for (auto* p = at.get(); p; p = p->parent_) {
            if (p == &child) { lostFocus_ = {reference(child.adjacent(true)), true}; break; }
        }
    }
    child.parent_ = nullptr;
    const auto index = child.siblingIndex_; // A leave handler may have edited earlier siblings.
    parent.children_.erase(parent.children_.begin() + index);
    for (auto i = index; i < parent.children_.size(); ++i) { parent.children_[i]->siblingIndex_ = i; }
    parent.orderDirty_ = true;
    parent.mark_layout(parent.layout_.kind != ElementLayout::Kind::canvas);
    ElementAutomation::reconcile_selection(parent);
    ElementAutomation::structure(parent);
}

void Element::remove(Element& child) {
    check_mutation();
    if (child.parent_ != this) { throw std::invalid_argument("Element is not a direct child"); }
    if (child.detaching_) { return; }
    if (tree_) { tree_->remove_child(*this, child); return; }
    const auto keepChild = children_[child.siblingIndex_];
    child.detaching_ = true;
    const auto reset = wil::scope_exit([&] { child.detaching_ = false; });
    child.parent_ = nullptr;
    const auto index = child.siblingIndex_;
    children_.erase(children_.begin() + index);
    for (auto i = index; i < children_.size(); ++i) { children_[i]->siblingIndex_ = i; }
    orderDirty_ = true;
    mark_layout(layout_.kind != ElementLayout::Kind::canvas);
    ElementAutomation::reconcile_selection(*this);
}

void Element::set_preferred_size(Size value) {
    check_mutation();
    validate_size(value);
    if (preferred_.width == value.width && preferred_.height == value.height) { return; }
    preferred_ = value;
    invalidate_measure();
}

void Element::set_flex_grow(float value) {
    check_mutation();
    validate_size({value, 0});
    if (grow_ == value) { return; }
    grow_ = value;
    if (parent_) { parent_->mark_layout(true); }
}

void Element::set_flex_shrink(bool value) {
    check_mutation();
    if (shrink_ == value) { return; }
    shrink_ = value;
    if (parent_) { parent_->mark_layout(true); }
}

void Element::set_align(std::optional<layout::Align> value) {
    check_mutation();
    if (align_ == value) { return; }
    align_ = value;
    // Alignment changes where the parent arranges the element, not how the element measures.
    if (parent_) { parent_->mark_layout(false); }
}

void Element::set_offset(Point value) {
    check_mutation();
    if (!std::isfinite(value.x) || !std::isfinite(value.y)) { throw std::invalid_argument("Expected a finite offset"); }
    if (offset_.x == value.x && offset_.y == value.y) { return; }
    offset_ = value;
    if (parent_) { parent_->orderDirty_ = true; }
    mark_layout(false);
}

void Element::set_z_index(int value) {
    check_mutation();
    if (z_ == value) { return; }
    z_ = value;
    if (parent_) { parent_->orderDirty_ = true; invalidate(); }
}

void Element::set_focusable(bool value) {
    check_mutation();
    if (focusable_ == value) { return; }
    const Window::DispatchScope dispatch{tree_ ? tree_->ownerWindow_ : nullptr};
    const auto keep = tree_ ? tree_->reference(this) : nullptr;
    focusable_ = value;
    ElementAutomation::geometry_changed(*this);
    if (tree_) { tree_->schedule(); }
    if (!value && focused()) { tree_->lose_focus(); }
}

void Element::set_hit_testable(bool value) {
    check_mutation();
    if (hitTestable_ == value) { return; }
    hitTestable_ = value;
    mark_layout(false);   // The hover of a still pointer follows with the next layout.
}

void Element::update_ime() noexcept {
    if (!tree_ || tree_->focused_ != this || !tree_->window_) { return; }
    const Window::DispatchScope dispatch{tree_->ownerWindow_};
    const auto keep = tree_->reference(this);
    tree_->window_->sync_ime();
}

bool Element::enabled() const noexcept {
    for (auto* p = this; p; p = p->parent_) {
        if (!p->enabled_ || !p->available_ || p->collapsed_) { return false; }
    }
    return true;
}

void Element::set_collapsed(bool value) {
    check_mutation();
    if (collapsed_ == value) { return; }
    const Window::DispatchScope dispatch{tree_ ? tree_->ownerWindow_ : nullptr};
    const auto keep = tree_ ? tree_->reference(this) : nullptr;
    invalidate();
    collapsed_ = value;
    if (value) { bounds_ = {}; desired_ = {}; }
    // Hidden children can stay dirty through a complete layout of their parent.
    // Propagate explicitly when showing, even if the old and new slots coincide.
    if (parent_) { parent_->orderDirty_ = true; }
    measureDirty_ = arrangeDirty_ = false;
    mark_layout(true);
    enabled_changed();
    if (tree_ && collapsed_ && hover_) { tree_->update_hover(parent_); }
    ElementAutomation::structure(parent_ ? *parent_ : *this, !parent_);
}

void Element::set_enabled(bool value) {
    check_mutation();
    if (enabled_ == value) { return; }
    const Window::DispatchScope dispatch{tree_ ? tree_->ownerWindow_ : nullptr};
    const auto keep = tree_ ? tree_->reference(this) : nullptr;
    enabled_ = value;
    enabled_changed();
    on_enabled_changed(value);
}
void Element::set_available(bool value) {
    check_mutation();
    if (available_ == value) { return; }
    const Window::DispatchScope dispatch{tree_ ? tree_->ownerWindow_ : nullptr};
    const auto keep = tree_ ? tree_->reference(this) : nullptr;
    available_ = value;
    enabled_changed();
}
void Element::enabled_changed() {
    invalidate();
    if (tree_ && tree_->captured_ && !tree_->captured_->enabled()) { tree_->release_capture(); }
    ElementAutomation::geometry_changed(*this);
    if (tree_) { tree_->schedule(); }
    if (tree_ && tree_->focused_ && !tree_->focused_->enabled()) { tree_->lose_focus(); }
}
bool Element::enabled_when_shown() const noexcept {
    for (auto* p = this; p; p = p->parent_) {
        if (!p->enabled_ || !p->available_) { return false; }
    }
    return true;
}
bool Element::interactive() const noexcept {
    auto* w = host_window();
    return enabled() && (!w || w->enabled());
}

void Element::set_scroll_offset(double value) {
    check_mutation();
    if (layout_.kind != ElementLayout::Kind::scroll || !std::isfinite(value)) {
        throw std::invalid_argument("Expected a scroll container and a finite offset");
    }
    value = std::max(0.0, value);
    if (scrollOffset_ == value) { return; }
    scrollOffset_ = value;
    mark_layout(false);
}

bool Element::focused() const noexcept { return tree_ && tree_->focused_ == this; }

bool Element::contains_focus() const noexcept {
    if (!tree_) { return false; }
    for (const Element* p = tree_->focused_; p; p = p->parent_) {
        if (p == this) { return true; }
    }
    return false;
}

std::uint64_t Element::focus_revision() const noexcept { return tree_ ? tree_->focusRevision_ : 0; }
bool Element::pointer_moved() const noexcept { return tree_ && tree_->pointerMoved_; }
bool Element::pointer_superseded() const noexcept {
    return tree_ && tree_->activePointerRevision_ && tree_->activePointerRevision_ != tree_->pointerRevision_;
}

void Element::set_tooltip(std::wstring value) {
    if (tooltip_ == value) { return; }
    tooltip_ = std::move(value);
    // The hosting window shows the new text, or hides a tooltip that became empty.
    if (tree_) { tree_->schedule(); }
}

ElementWindow* Element::host_window() const noexcept { return tree_ ? tree_->window_ : nullptr; }
std::uint64_t Element::layout_updates() const noexcept { return tree_ ? tree_->layoutUpdates_ : 0; }
bool Element::focus_visible() const noexcept {
    const auto* window = host_window();
    return focused() && window && window->focus_visible();
}
void Element::update_host_layout() { if (tree_) { tree_->update_layout(); } }

Rect Element::local_clip() const noexcept {
    if (collapsed_) { return {}; }
    auto box = own_clip(bounds_, clip_);
    if (parent_ && parent_->layout_.kind == ElementLayout::Kind::scroll && parent_->layout_.padding != layout::Insets{}) {
        auto view = parent_->content_viewport();
        view.x -= bounds_.x;
        view.y -= bounds_.y;
        box = intersection(box, view);
    }
    return box;
}

void Element::set_clip(std::optional<Rect> clip) {
    check_mutation();
    if (clip) {
        validate_size({clip->width, clip->height});
        if (!std::isfinite(clip->x) || !std::isfinite(clip->y)) { throw std::invalid_argument("Expected a finite clip"); }
    }
    if (clip == clip_) { return; }
    invalidate();
    // Clipping takes effect before the next arrangement can see the old anchor.
    auto* focus = tree_ ? tree_->focused_ : nullptr;
    const auto before = focus && focus->observeLayout_ ? focus->viewport_bounds(true) : Rect{};
    clip_ = clip;
    if (focus && focus->observeLayout_ && focus->viewport_bounds(true) != before) { focus->mark_layout(false); }
    invalidate();
    mark_layout(false);
}

Rect Element::viewport_bounds(bool clipped) const noexcept {
    auto box = clipped ? local_clip() : Rect{0, 0, bounds_.width, bounds_.height};
    box.x += bounds_.x;
    box.y += bounds_.y;
    for (auto* p = parent_; p; p = p->parent_) {
        if (clipped) { box = intersection(box, p->local_clip()); }
        box.x += p->bounds_.x;
        box.y += p->bounds_.y;
    }
    if (clipped && tree_) { box = intersection(box, {0, 0, tree_->viewport_.width, tree_->viewport_.height}); }
    box.width = std::max(0.f, box.width);
    box.height = std::max(0.f, box.height);
    return box;
}

void Element::invalidate() { invalidate({0, 0, bounds_.width, bounds_.height}); }

void Element::invalidate(Rect r) {
    if (!tree_) { return; }
    validate_size({r.width, r.height});
    if (!std::isfinite(r.x) || !std::isfinite(r.y)) { throw std::invalid_argument("Expected a finite rectangle"); }
    for (auto* p = this; p; p = p->parent_) {
        const auto box = p->bounds_;
        r = intersection(r, p->local_clip());
        if (empty(r)) { return; }
        r.x += box.x;
        r.y += box.y;
    }
    tree_->damage(r);
}

void Element::mark_layout(bool measure) {
    ElementAutomation::geometry_changed(*this);
    for (auto* p = this; p; p = p->parent_) {
        // A canvas supplies its own extent; child changes only need re-arrangement.
        if (p != this && p->layout_.kind == ElementLayout::Kind::canvas) { measure = false; }
        if (p->arrangeDirty_ && (!measure || p->measureDirty_)) { break; }
        p->arrangeDirty_ = true;
        if (measure) { p->measureDirty_ = true; }
    }
    if (tree_) { tree_->schedule(); }
}

void Element::invalidate_measure() {
    check_mutation();
    invalidate();
    mark_layout(true);
}

std::span<Element* const> Element::visible_children(Rect local, bool point) {
    const bool vertical = layout_.kind == ElementLayout::Kind::grid || layout_.axis == layout::Axis::vertical;
    if (orderDirty_) {
        using enum ElementLayout::Kind;
        orderedBands_ = layout_.kind == stack || layout_.kind == flex || layout_.kind == grid;
        order_.clear();
        order_.reserve(children_.size());
        for (auto& child : children_) {
            if (child->collapsed_) { continue; }
            order_.push_back(child.get());
            if (child->z_ || (vertical ? child->offset_.y : child->offset_.x) != 0) { orderedBands_ = false; }
        }
        if (!std::ranges::is_sorted(order_, {}, &Element::z_)) {
            std::stable_sort(order_.begin(), order_.end(), [](auto a, auto b) { return a->z_ < b->z_; });
        }
        orderDirty_ = false;
        ++orderRevision_;
    }
    std::span<Element* const> all = order_;
    if (!orderedBands_ || all.size() < 8) { return all; }
    // Ordinary rows and columns have monotone edges. Skip offscreen siblings without walking
    // the document; translated and z-ordered siblings retain the general traversal.
    const float start = vertical ? local.y : local.x;
    const float end = start + (vertical ? local.height : local.width);
    const auto first = std::ranges::partition_point(all, [&](auto* e) {
        const auto b = e->bounds_;
        return (vertical ? b.y + b.height : b.x + b.width) <= start;
    });
    const auto last = std::partition_point(first, all.end(), [&](auto* e) {
        const float edge = vertical ? e->bounds_.y : e->bounds_.x;
        return point ? edge <= start : edge < end;
    });
    return {first, last};
}

Element* Element::hit(Point local) {
    auto* const tree = tree_;
    if (!tree || tree->windowReleased_) { return nullptr; }
    const auto keep = tree->reference(this);
    const bool claimed = claims_pointer(local);
    if (tree_ != tree || tree->windowReleased_) { return nullptr; }
    if (claimed) { return this; }
    const auto children = visible_children({local.x, local.y, 0, 0}, true);
    const auto orderRevision = orderRevision_;
    for (auto* child : children | std::views::reverse) {
        if (child->hostsVisual_ || child->detaching_) { continue; }
        const auto box = child->bounds_;
        if (!child->local_clip().contains(local.x - box.x, local.y - box.y)) { continue; }
        if (auto* found = child->hit({local.x - box.x, local.y - box.y})) { return found; }
        if (tree_ != tree || tree->windowReleased_ || orderDirty_ || orderRevision_ != orderRevision) { return nullptr; }
    }
    return hitTestable_ ? this : nullptr;
}

struct Element::PaintContext {
    D2D1::Matrix3x2F base;
    Rect activeClip;
};

void Element::draw(ScopedSurfaceDraw& surface, Point origin, Rect clip, const PaintContext& context) {
    origin.x += bounds_.x;
    origin.y += bounds_.y;
    const auto local = local_clip();
    clip = intersection(clip, {origin.x + local.x, origin.y + local.y, local.width, local.height});
    if (empty(clip)) { return; }
    const auto dc = surface.context().get();
    const bool clipped = clip != context.activeClip;
    if (clipped) {
        dc->PushAxisAlignedClip({clip.x, clip.y, clip.x + clip.width, clip.y + clip.height}, D2D1_ANTIALIAS_MODE_ALIASED);
    }
    const auto restore = wil::scope_exit([&] {
        dc->SetTransform(context.base);
        if (clipped) { dc->PopAxisAlignedClip(); }
    });
    const auto localTransform = D2D1::Matrix3x2F::Translation(origin.x, origin.y) * context.base;
    dc->SetTransform(localTransform);
    paint(surface);
    const auto children = visible_children({clip.x - origin.x, clip.y - origin.y, clip.width, clip.height});
    if (!children.empty()) {
        dc->SetTransform(context.base);
        const PaintContext childContext{context.base, clip};
        for (auto* child : children) {
            child->draw(surface, origin, clip, childContext);
        }
    }
    dc->SetTransform(localTransform);
    paint_over(surface);
}

ElementTree::ElementTree(std::shared_ptr<Element> root, std::function<void()> requestUpdate)
    : root_(std::move(root)), requestUpdate_(std::move(requestUpdate)) {
    if (!root_ || root_->parent_ || root_->tree_) { throw std::invalid_argument("Expected an unattached root element"); }
    root_->mark_layout(true);
    root_->attach(this);
}

ElementTree::~ElementTree() { root_->attach(nullptr); }

void ElementTree::notify_graphics_recreated() noexcept {
    const Window::DispatchScope dispatch{ownerWindow_};
    root_->notify_graphics_recreated();
}

void ElementTree::release_window() noexcept {
    if (!window_) { return; }
    windowReleased_ = true;
    if (std::exchange(focused_, nullptr)) { ++focusRevision_; }
    pendingFocus_.reset();
    pendingFocusWindow_ = false;
    pendingFocusScroll_ = true;
    // A hosted window that hides as it detaches gives the keyboard focus back to the window, whose
    // focus handling must then leave alone a tree that is coming apart.
    releasing_ = true;
    root_->attach(nullptr);
    window_ = nullptr;
    root_->attach(this);
    releasing_ = false;
}

void ElementTree::schedule() {
    if (scheduled_) { return; }
    scheduled_ = true;
    try { if (requestUpdate_) { requestUpdate_(); } }
    catch (...) { scheduled_ = false; throw; }
}

void ElementTree::damage(Rect r) {
    r = intersection(r, {0, 0, viewport_.width, viewport_.height});
    if (empty(r)) { return; }
    if (dirty_) {
        const auto a = *dirty_;
        const float x = std::min(a.x, r.x), y = std::min(a.y, r.y);
        dirty_ = Rect{x, y, std::max(a.x + a.width, r.x + r.width) - x, std::max(a.y + a.height, r.y + r.height) - y};
    } else { dirty_ = r; }
    schedule();
}

void ElementTree::set_viewport(Size value) {
    root_->check_mutation();
    validate_size(value);
    if (viewport_.width == value.width && viewport_.height == value.height) { return; }
    viewport_ = value;
    dirty_.reset();
    damage({0, 0, value.width, value.height});
    root_->mark_layout(true);
}

namespace {
// Layouts in a row that only handlers of the hover asked for.
constexpr unsigned maximumRepeats = 16;
}

void ElementTree::update_layout() {
    root_->check_mutation();
    if (updatingLayout_) { return; }
    if (!root_->arrangeDirty_ && layoutCallbacks_.empty()) { changedSince_ = false; return; }
    const Window::DispatchScope dispatch{ownerWindow_};
    {
        updatingLayout_ = true;
        const auto reset = wil::scope_exit([&] { updatingLayout_ = traversing_ = false; });
        // Layout hooks may change the layout again; a hook that always does would loop for ever.
        constexpr int maximumPasses = 16;
        for (int pass = 1;; ++pass) {
            // A focused control can anchor a popup. Moving an ancestor changes its viewport
            // bounds even when its own layout slot stays the same.
            const auto watch = focused_ && focused_->observeLayout_ && !focused_->arrangeDirty_ ? focused_ : nullptr;
            const auto before = watch ? watch->viewport_bounds(true) : Rect{};
            traversing_ = true;
            root_->measure(viewport_);
            root_->arrange({0, 0, viewport_.width, viewport_.height});
            traversing_ = false;
            if (watch && watch->viewport_bounds(true) != before &&
                std::ranges::none_of(layoutCallbacks_, [watch](const auto& e) { return e.get() == watch; })) {
                layoutCallbacks_.push_back(reference(watch));
            }
            while (!layoutCallbacks_.empty()) {
                const auto e = layoutCallbacks_.back();
                if (e->tree_ == this && e->observeLayout_ && !e->collapsed_) { e->on_layout_updated(); }
                layoutCallbacks_.pop_back();
            }
            if (!root_->arrangeDirty_) { ++layoutUpdates_; break; }
            if (pass == maximumPasses) {
                detail::log(LogLevel::warning, "event=layout_unsettled detail=layout_hooks_kept_changing_the_layout");
                break;
            }
        }
    }
    const bool settled = !root_->arrangeDirty_;
    // A focus move a layout hook asked for, now that the bounds it reveals are final.
    const bool focusWindow = std::exchange(pendingFocusWindow_, false);
    const bool focusScroll = std::exchange(pendingFocusScroll_, true);
    if (const auto pending = std::exchange(pendingFocus_, {}).lock(); pending && settled && !windowReleased_) {
        if (focusWindow) {
            if (window_) { (void)window_->focus_element(*pending); }
        } else {
            (void)focus_impl(pending.get(), focusScroll);
        }
    }
    // Content that appeared, went or moved under a still pointer (rows replaced, a scroll) takes
    // the hover where the pointer rests, as if it had moved there.
    // An element that moves away from the pointer when it is hovered, and back when it is not, would
    // do so for ever. The hover then waits for the pointer to move.
    const bool follows = pointerAt_ && settled && repeats_ < maximumRepeats;
    if (follows) { update_hover(hit_test(*pointerAt_)); }
    if (const auto current = windowReleased_ ? nullptr : reference(focused_)) {
        if (!current->reveal(false) && !windowReleased_ && focused_ == current.get()) { lose_focus(); }
    }
    changedSince_ = settled && root_->arrangeDirty_;
    if (!changedSince_) {
        if (follows || !pointerAt_) { repeats_ = 0; }
    } else if (++repeats_ == maximumRepeats) {
        detail::log(LogLevel::warning, "event=layout_unsettled detail=hover_handlers_kept_changing_the_layout");
    }
}

std::optional<Rect> ElementTree::take_dirty_bounds() {
    const Window::DispatchScope dispatch{ownerWindow_};
    update_layout();
    scheduled_ = false;
    // A handler of the hover or the focus changed the layout again, which this update no longer covers.
    if (std::exchange(changedSince_, false) && repeats_ <= maximumRepeats) { schedule(); }
    return std::exchange(dirty_, std::nullopt);
}

void ElementTree::set_background(std::optional<std::uint32_t> rgb) {
    if (background_ == rgb) { return; }
    background_ = rgb;
    damage({0, 0, viewport_.width, viewport_.height});
}

void ElementTree::draw_surface(ScopedSurfaceDraw& surface, bool clear) {
    root_->check_mutation();
    if (clear) {
        if (background_) { surface.clear_opaque(*background_); }
        else { surface.context()->Clear(D2D1::ColorF(0, 0.0f)); }
    }
    traversing_ = true;
    const auto reset = wil::scope_exit([&] { traversing_ = false; });
    const auto r = surface.update_bounds();
    D2D1::Matrix3x2F base;
    surface.context()->GetTransform(&base);
    root_->draw(surface, {}, {r.left, r.top, r.right - r.left, r.bottom - r.top}, {base, {}});
}

void ElementTree::paint(ScopedSurfaceDraw& surface) {
    const Window::DispatchScope dispatch{ownerWindow_};
    // The update's pixels start undefined: clear them before anything that can throw.
    if (background_) { surface.clear_opaque(*background_); }
    else { surface.context()->Clear(D2D1::ColorF(0, 0.0f)); }
    update_layout();
    draw_surface(surface, false);
}

void ElementTree::draw_area(ScopedSurfaceDraw& surface, Rect area, bool clear) {
    root_->check_mutation();
    if (clear) { surface.context()->Clear(D2D1::ColorF(0, 0.0f)); }
    traversing_ = true;
    const auto reset = wil::scope_exit([&] { traversing_ = false; });
    D2D1::Matrix3x2F base;
    surface.context()->GetTransform(&base);
    root_->draw(surface, {-area.x, -area.y}, {0, 0, area.width, area.height}, {base, {}});
}

void ElementTree::paint(ScopedSurfaceDraw& surface, Rect area) {
    const Window::DispatchScope dispatch{ownerWindow_};
    surface.context()->Clear(D2D1::ColorF(0, 0.0f));
    update_layout();
    draw_area(surface, area, false);
}

Element* ElementTree::hit_test(Point p) {
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto invalid = [&] {
        return windowReleased_ || (ownerWindow_ && ownerWindow_->retiring_ && ownerWindow_->dispatchDepth_ == 1);
    };
    update_layout();
    if (invalid()) { return nullptr; }
    const auto r = root_->bounds_;
    if (p.x < 0 || p.y < 0 || p.x >= viewport_.width || p.y >= viewport_.height || !root_->local_clip().contains(p.x - r.x, p.y - r.y)) { return nullptr; }
    auto* hit = root_->hit({p.x - r.x, p.y - r.y});
    return invalid() ? nullptr : hit;
}

bool Element::scroll_into_view() {
    return tree_ && tree_->scroll_into_view(*this);
}

bool ElementTree::scroll_into_view(Element& element) {
    if (element.tree_ != this || windowReleased_) { return false; }
    element.check_mutation();
    const Window::DispatchScope dispatch{ownerWindow_};
    const auto keep = reference(&element);
    if (!updatingLayout_) {
        update_layout();
        if (element.tree_ != this || windowReleased_) { return false; }
    }
    for (auto* p = &element; p; p = p->parent_) {
        if (p->detaching_) { return false; }
    }
    if (!element.reveal(false)) { return false; }
    if (element.tree_ != this || windowReleased_) { return false; }
    return element.reveal(true) && element.tree_ == this && !windowReleased_;
}

bool Element::reveal(bool scroll) {
    auto* const tree = tree_;
    if (!tree || tree->windowReleased_) { return false; }
    const auto keepSelf = tree->reference(this);
    Rect box{0, 0, bounds_.width, bounds_.height};
    std::optional<double> item;
    for (auto* p = this; p; p = p->parent_) {
        if (item && p->layout_.kind != ElementLayout::Kind::scroll) { continue; }
        if (p != this && p->layout_.kind == ElementLayout::Kind::scroll) {
            const bool vertical = p->layout_.axis == layout::Axis::vertical;
            auto& start = vertical ? box.y : box.x;
            const float length = vertical ? box.height : box.width;
            const auto inset = vertical ? p->layout_.padding.top : p->layout_.padding.left;
            // A virtual item already supplies its position in content coordinates; otherwise
            // convert from the last arranged offset so repeated calls in a layout hook agree.
            const auto position = item.value_or(p->arrangedScrollOffset_ - inset) + start;
            // Elements longer than the viewport keep the current offset while the viewport stays inside them.
            const double edge = position + double(length) - double(p->scroll_viewport());
            const auto target = std::clamp(p->scrollOffset_, std::min(position, edge), std::max(position, edge));
            const auto offset = std::clamp(target, 0.0, p->scrollLimit_);
            start = inset + static_cast<float>(position - offset);
            if (scroll) { p->set_scroll_offset(offset); }
            const auto view = p->content_viewport();
            // A virtual row bypassed its canvas, including the inset on the other axis.
            if (item) { (vertical ? box.x : box.y) += vertical ? view.x : view.y; }
            box = intersection(box, view);
        }
        // For focus the parent viewport only applies after projecting its new scroll offset.
        if (p->collapsed_) { return false; }
        box = intersection(box, own_clip(p->bounds_, p->clip_));
        if (empty(box)) { return false; }
        const auto keep = tree->reference(p);
        item = p->scroll_item_start();
        if (tree_ != tree || tree->windowReleased_ || p->tree_ != tree) { return false; }
        if (item) { continue; }
        box.x += p->bounds_.x;
        box.y += p->bounds_.y;
    }
    return !empty(intersection(box, {0, 0, tree->viewport_.width, tree->viewport_.height}));
}

}
