#include <composia/Element.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <stdexcept>

namespace composia {
namespace {
using layout::Size;
constexpr float unbounded = std::numeric_limits<float>::infinity();

// The room left for children inside the padding.
Size inside(Size outer, const layout::Insets& p) {
    return {std::max(0.0f, outer.width - p.left - p.right), std::max(0.0f, outer.height - p.top - p.bottom)};
}
}

layout::Rect Element::content_viewport() const noexcept {
    const auto room = inside({bounds_.width, bounds_.height}, layout_.padding);
    return {layout_.padding.left, layout_.padding.top, room.width, room.height};
}

float Element::scroll_viewport() const noexcept {
    const auto room = content_viewport();
    return layout_.axis == layout::Axis::vertical ? room.height : room.width;
}

void Element::validate_layout(ElementLayout value) {
    if (!std::isfinite(value.gap) || value.gap < 0 || !value.columns ||
        (value.viewportLength && (!std::isfinite(*value.viewportLength) || *value.viewportLength < 0))) {
        throw std::invalid_argument("Element layout needs a nonnegative finite gap and at least one column");
    }
    const auto& p = value.padding;
    for (const float edge : {p.left, p.top, p.right, p.bottom}) {
        if (!std::isfinite(edge) || edge < 0) { throw std::invalid_argument("Element padding must be finite and nonnegative"); }
    }
}

void Element::set_layout(ElementLayout value) {
    check_mutation();
    validate_layout(value);
    if (value.kind == ElementLayout::Kind::scroll && children_.size() > 1) {
        throw std::invalid_argument("A scroll element accepts one child");
    }
    if (layout_ == value) { return; }
    auto aligned = layout_;
    aligned.crossAlign = value.crossAlign;
    aligned.mainAlign = value.mainAlign;
    if (aligned == value) {
        // Alignment changes where children are arranged, not how they measure.
        layout_ = value;
        mark_layout(false);
        return;
    }
    if (layout_.kind != value.kind || layout_.axis != value.axis) { basisCross_ = -1; }
    layout_ = value;
    orderDirty_ = true;
    scrollOffset_ = scrollLimit_ = arrangedScrollOffset_ = 0;
    invalidate_measure();
}

Size Element::measure_content(Size) const { return preferred_; }

Size Element::measure(Size available) {
    if (collapsed_) { return {}; }
    if (!measureDirty_ && constraint_.width == available.width && constraint_.height == available.height) {
        return desired_;
    }
    measureDirty_ = true;
    const auto own = measure_content(available);
    if (!std::isfinite(own.width) || !std::isfinite(own.height) || own.width < 0 || own.height < 0) {
        throw std::invalid_argument("Element measurements must be finite and nonnegative");
    }
    // Padding surrounds the children's extent; an element without children is at least its padding.
    const auto& p = layout_.padding;
    const auto content = layout_children(inside(available, p), false);
    desired_ = {std::min(available.width, std::max(own.width, content.width + p.left + p.right)),
                std::min(available.height, std::max(own.height, content.height + p.top + p.bottom))};
    if (!std::isfinite(desired_.width) || !std::isfinite(desired_.height)) {
        throw std::overflow_error("Element layout exceeds the DIP coordinate range");
    }
    constraint_ = available;
    measureDirty_ = false;
    arrangeDirty_ = true;
    return desired_;
}

void Element::arrange(layout::Rect box) {
    if (collapsed_) { arrangeDirty_ = measureDirty_ = false; return; }
    box.x += offset_.x;
    box.y += offset_.y;
    const bool resized = bounds_.width != box.width || bounds_.height != box.height;
    const bool notify = observeLayout_ && (arrangeDirty_ || resized || bounds_.x != box.x || bounds_.y != box.y);
    // A child can throw after this element has accepted its new bounds. Keep arrangement
    // pending until every child has received its slot, including on a same-size retry.
    if (resized) { arrangeDirty_ = true; }
    if (resized || bounds_.x != box.x || bounds_.y != box.y) {
        invalidate();
        bounds_ = box;
        invalidate();
    }
    if (arrangeDirty_) {
        layout_children(inside({box.width, box.height}, layout_.padding), true, {layout_.padding.left, layout_.padding.top});
        arrangeDirty_ = false;
    }
    if (notify) { tree_->layoutCallbacks_.push_back(tree_->reference(this)); }
}

Size Element::layout_children(Size available, bool arranging, layout::Point origin) try {
    auto children = children_ | std::views::filter([](const auto& child) { return !child->collapsed_; });
    if (children.empty()) {
        scrollLimit_ = 0;
        if (arranging) { scrollOffset_ = arrangedScrollOffset_ = 0; }
        return {};
    }
    using enum ElementLayout::Kind;
    const auto kind = layout_.kind;
    const float gap = layout_.gap;
    if (kind == overlay || kind == canvas) {
        Size result{};
        if (kind == canvas && !arranging) { return result; } // The canvas supplies its own extent.
        for (auto& child : children) {
            const auto size = child->measure(available);
            result.width = std::max(result.width, size.width);
            result.height = std::max(result.height, size.height);
            if (arranging) {
                const auto slot = kind == canvas ? size : available;
                child->arrange({origin.x, origin.y, slot.width, slot.height});
            }
        }
        return result;
    }

    if (kind == grid) {
        const auto columns = layout_.columns;
        float cellWidth{};
        if (std::isfinite(available.width)) {
            cellWidth = std::max(0.0f, available.width - static_cast<float>(columns - 1) * gap) / static_cast<float>(columns);
        } else {
            for (auto& child : children) {
                cellWidth = std::max(cellWidth, child->measure({unbounded, unbounded}).width);
            }
        }
        float y{}, preferredWidth{};
        for (auto first = children.begin(); first != children.end();) {
            auto end = first;
            float height{};
            for (std::size_t i = 0; i < columns && end != children.end(); ++i, ++end) {
                const auto size = (*end)->measure({cellWidth, unbounded});
                height = std::max(height, size.height);
                preferredWidth = std::max(preferredWidth, size.width);
            }
            if (arranging) {
                std::size_t column{};
                for (auto i = first; i != end; ++i, ++column) {
                    (*i)->arrange({origin.x + static_cast<float>(column) * (cellWidth + gap), origin.y + y, cellWidth, height});
                }
            }
            y += height;
            if (end != children.end()) { y += gap; }
            first = end;
        }
        return {static_cast<float>(columns) * preferredWidth + static_cast<float>(columns - 1) * gap, y};
    }

    const bool vertical = layout_.axis == layout::Axis::vertical;
    const auto main = [vertical](Size s) { return vertical ? s.height : s.width; };
    const auto cross = [vertical](Size s) { return vertical ? s.width : s.height; };
    const auto size = [vertical](float length, float breadth) {
        return vertical ? Size{breadth, length} : Size{length, breadth};
    };
    const auto place = [&](Element& child, float start, float length) {
        // A scroll child fills the viewport across; a stack or flex child follows its alignment.
        const float room = cross(available);
        float breadth = room, across = 0;
        const auto align = kind == scroll ? layout::Align::stretch : child.align_.value_or(layout_.crossAlign);
        if (align != layout::Align::stretch) {
            breadth = std::min(room, cross(child.desired_));
            across = align == layout::Align::start ? 0.0f : align == layout::Align::center ? (room - breadth) / 2 : room - breadth;
        }
        const auto s = size(length, breadth);
        child.arrange({origin.x + (vertical ? across : start), origin.y + (vertical ? start : across), s.width, s.height});
    };
    const auto intrinsic = size(unbounded, cross(available));
    if (kind == scroll) {
        auto& child = *children_.front();
        const auto extent = child.measure(intrinsic);
        if (arranging) {
            const auto range = scroll_layout(main(extent));
            scrollLimit_ = std::max(0.0, range.extent - main(available));
            scrollOffset_ = std::min(scrollOffset_, scrollLimit_);
            arrangedScrollOffset_ = scrollOffset_;
            place(child, static_cast<float>(range.origin - scrollOffset_), std::max(main(extent), main(available)));
        }
        return layout_.viewportLength ? size(*layout_.viewportLength, cross(extent)) : extent;
    }

    const bool allocate = arranging || (kind == flex && std::isfinite(main(available)));
    // A bounded flex measures at the allocated length below. Reuse the intrinsic length
    // of a clean child so that an unchanged allocation keeps its whole subtree measured.
    // Without an allocation we need the intrinsic breadth too.
    const bool reuse = kind == flex && allocate && cross(available) == basisCross_;
    double bases{}, weights{}, reserved{};
    std::size_t count{};
    float breadth{};
    for (auto& child : children) {
        ++count;
        if (!reuse || child->measureDirty_ || child->basis_ < 0) {
            child->basis_ = main(child->measure(intrinsic));
        }
        bases += child->basis_;
        if (!child->shrink_) { reserved += child->basis_; }
        weights += child->grow_;
        if (!allocate) { breadth = std::max(breadth, cross(child->desired_)); }
    }
    basisCross_ = cross(available);
    const double gaps = static_cast<double>(count - 1) * gap;
    const double room = std::max(0.0, static_cast<double>(main(available)) - gaps);
    const double free = room - bases;
    float start{};
    // Room the children leave (no flex weight takes it) goes before them, around them, or after them.
    if (arranging && free > 0 && std::isfinite(free) && !(kind == flex && weights > 0)) {
        if (layout_.mainAlign == layout::Align::center) { start = static_cast<float>(free / 2); }
        else if (layout_.mainAlign == layout::Align::end) { start = static_cast<float>(free); }
    }
    if (allocate) {
        for (auto& child : children) {
            double length = child->basis_;
            if (kind == flex) {
                if (free < 0) {
                    // If even the reserved children cannot fit, share the room among those alone.
                    if (room < reserved) { length *= child->shrink_ ? 0 : room / reserved; }
                    else if (child->shrink_) { length *= (room - reserved) / (bases - reserved); }
                }
                else if (weights > 0) { length += free * child->grow_ / weights; }
            }
            const float allocated = std::min(static_cast<float>(length), std::max(0.0f, main(available) - start));
            if (kind == flex) { child->measure(size(allocated, cross(available))); }
            breadth = std::max(breadth, cross(child->desired_));
            if (arranging) { place(*child, start, allocated); }
            start += allocated + gap;
        }
    }
    return size(static_cast<float>(bases + gaps), breadth);
} catch (...) {
    // A child can fail even during arrangement. Retry the measure up the whole path:
    // some bases may be from the old cross size and others from the new one.
    measureDirty_ = true;
    basisCross_ = -1;
    throw;
}

}
