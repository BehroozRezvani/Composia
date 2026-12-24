#include "Viewport.hpp"
#include <composia/ElementAccessibility.hpp>
#include <algorithm>
#include <cmath>
#include <format>

using namespace composia;

namespace lens {
Viewport::Viewport(const LensTheme& theme, LensModel& model, const composition::Compositor& compositor, const SwapChainSurface& swapChain, Events events)
    : Element({.kind = ElementLayout::Kind::overlay, .padding = layout::Insets::all(frame)}), theme_(theme), model_(model), events_(std::move(events)),
      stage_(compositor.CreateContainerVisual()), picture_(compositor.CreateSpriteVisual()), measure_(compositor.CreateShapeVisual()),
      box_(compositor.CreateRectangleGeometry()), clip_(compositor.CreateRoundedRectangleGeometry()),
      ink_(compositor.CreateColorBrush()), casing_(compositor.CreateColorBrush({200, 0, 0, 0})) {
    set_focusable(true);
    set_flex_grow(1);
    observe_layout();
    set_accessibility({.name = L"Magnifier viewport", .automationId = L"LensViewport",
        .helpText = L"Drag to pan, click a pixel to inspect it, Shift-drag to measure, and turn the wheel or press plus and minus to zoom. Arrows step a pixel.",
        .controlType = UIA_PaneControlTypeId, .value = ElementAccessibility::Value{L"No source selected"}});
    stage_.RelativeSizeAdjustment({1, 1});
    clip_.CornerRadius({cornerRadius, cornerRadius});
    stage_.Clip(compositor.CreateGeometricClip(clip_));
    picture_.Brush(swapChain.brush());
    picture_.RelativeSizeAdjustment({1, 1});
    measure_.RelativeSizeAdjustment({1, 1});
    // A dark casing keeps the outline visible on any picture.
    for (const auto& [brush, thickness] : {std::pair{casing_, 4.f}, std::pair{ink_, 2.f}}) {
        const auto outline = compositor.CreateSpriteShape(box_);
        outline.StrokeBrush(brush);
        outline.StrokeThickness(thickness);
        measure_.Shapes().Append(outline);
    }
    stage_.Children().InsertAtTop(picture_);
    stage_.Children().InsertAtTop(measure_);
    show_picture(false);
    host_ = std::make_shared<HostedVisual>(stage_);
    add(host_);
}

void Viewport::release() noexcept {
    try {
        picture_.Brush(nullptr);
        stage_.Clip(nullptr);
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

layout::Size Viewport::picture_size() const noexcept { return {host_->bounds().width, host_->bounds().height}; }
FloatSize Viewport::inner_size() const noexcept { return {std::max(0.f, bounds().width - 2 * frame), std::max(0.f, bounds().height - 2 * frame)}; }

void Viewport::show_picture(bool visible) {
    picture_.IsVisible(visible);
    place_measurement();
}

void Viewport::sync() {
    place_measurement();
    if (model_.mode() == ViewMode::empty) { set_accessible_value(std::wstring{L"No source selected"}); return; }
    const auto pixel = model_.inspected_pixel();
    set_accessible_value(std::format(L"{}, pixel {}, {}, {}, {:.0f}×", model_.active_source_label(), pixel.x, pixel.y,
        model_.primary_color() ? format_hex(*model_.primary_color()) : L"no color", model_.zoom()));
}

void Viewport::place_measurement() {
    const auto measured = model_.measurement();
    const bool visible = measured && picture_.IsVisible();
    measure_.IsVisible(visible);
    if (!visible) { return; }
    const auto size = inner_size();
    const auto first = model_.source_to_dip({static_cast<float>(std::min(measured->from.x, measured->to.x)), static_cast<float>(std::min(measured->from.y, measured->to.y))}, size);
    const auto pixels = measured->size();
    box_.Offset({first.x, first.y});
    box_.Size({static_cast<float>(pixels.width) * model_.zoom(), static_cast<float>(pixels.height) * model_.zoom()});
    const auto rgb = theme_.controls.accent;
    ink_.Color({255, static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8), static_cast<std::uint8_t>(rgb)});
}

void Viewport::on_layout_updated() {
    const auto size = picture_size();
    if (size.width > 0 && size.height > 0) { clip_.Size({size.width, size.height}); }
    place_measurement();
    events_.resized();
}

void Viewport::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    const D2D1_ROUNDED_RECT box{{.5f, .5f, b.width - .5f, b.height - .5f}, cornerRadius, cornerRadius};
    draw.context()->FillRoundedRectangle(box, draw.solid_brush(theme_.card));
    draw.context()->DrawRoundedRectangle(box, draw.solid_brush(focus_visible() ? theme_.controls.focus : theme_.border), focus_visible() ? 2.f : 1.f);
}

std::optional<Cursor> Viewport::cursor_at(layout::Point p) const {
    if (model_.mode() == ViewMode::empty) { return Cursor::arrow; }
    if (drag_ == Drag::split || (drag_ == Drag::none && model_.hit_split_handle(inner(p), inner_size()))) { return Cursor::resize_horizontal; }
    return drag_ == Drag::pan ? Cursor::resize_all : Cursor::crosshair;
}

void Viewport::on_hover_changed(bool inside) {
    if (inside || !model_.hover_pixel()) { return; }
    model_.set_hover_pixel({});
    events_.hoverChanged();
}

bool Viewport::on_pointer(const PointerEvent& e) {
    using Kind = PointerEvent::Kind;
    using Button = PointerEvent::Button;
    if (model_.mode() == ViewMode::empty) { return false; }
    const auto size = inner_size();
    const auto p = inner(e.position);
    if (e.kind == Kind::wheel) {
        if (e.wheelAxis != layout::Axis::vertical) { return false; }
        model_.zoom_by_wheel(e.wheelDelta);
        events_.viewChanged();
        return true;
    }
    if (e.button == Button::right) {
        if (e.kind == Kind::up) { events_.copy(ColorFormat::hex); }
        return true;
    }
    if (e.kind == Kind::down) {
        if (e.button != Button::left) { return false; }
        const auto pixel = model_.hit_pixel(p, size);
        const auto wanted = model_.hit_split_handle(p, size) ? Drag::split : (measuring_ || (e.modifiers & MK_SHIFT)) && pixel ? Drag::measure : Drag::press;
        if (!capture_pointer()) { return true; }
        drag_ = wanted;
        press_ = last_ = p;
        if (drag_ == Drag::measure) { model_.measure(*pixel, *pixel); place_measurement(); events_.measured(); }
        return true;
    }
    if (e.kind == Kind::move) {
        switch (drag_) {
        case Drag::split:
            if (size.width > 1) { model_.set_split_ratio(p.x / size.width); events_.viewChanged(); }
            return true;
        case Drag::measure: {
            // The rectangle stops at the edge of the picture.
            const auto at = model_.dip_to_source(p, size);
            const auto bounds = model_.active_frame_size();
            model_.measure(model_.measurement()->from, {std::clamp(static_cast<int>(std::floor(at.x)), 0, bounds.width - 1),
                std::clamp(static_cast<int>(std::floor(at.y)), 0, bounds.height - 1)});
            place_measurement();
            events_.measured();
            return true;
        }
        case Drag::press:
            if (std::hypot(p.x - press_.x, p.y - press_.y) < 3) { return true; }
            drag_ = Drag::pan;
            model_.set_hover_pixel({});
            [[fallthrough]];
        case Drag::pan:
            model_.pan_by_dips(p.x - last_.x, p.y - last_.y);
            last_ = p;
            events_.viewChanged();
            return true;
        case Drag::none: break;
        }
        if (const auto over = model_.hit_pixel(p, size); over != model_.hover_pixel()) {
            model_.set_hover_pixel(over);
            events_.hoverChanged();
        }
        return true;
    }
    if (e.kind != Kind::up || e.button != Button::left || drag_ == Drag::none) { return false; }
    const auto finished = std::exchange(drag_, Drag::none);
    release_pointer();
    if (const auto pixel = model_.hit_pixel(p, size); finished == Drag::press && pixel) {
        model_.clear_measurement();
        model_.center_on_pixel(*pixel);
        events_.viewChanged();
    }
    return true;
}

bool Viewport::on_key(const KeyEvent& e) {
    if (!e.down || e.control || e.alt || model_.mode() == ViewMode::empty) { return false; }
    const int step = e.shift ? 10 : 1;
    switch (e.key) {
    case VK_LEFT: model_.step_pixel(-step, 0); break;
    case VK_RIGHT: model_.step_pixel(step, 0); break;
    case VK_UP: model_.step_pixel(0, -step); break;
    case VK_DOWN: model_.step_pixel(0, step); break;
    case VK_OEM_PLUS: case VK_ADD: model_.zoom_step(1); break;
    case VK_OEM_MINUS: case VK_SUBTRACT: model_.zoom_step(-1); break;
    case '0': case VK_NUMPAD0: model_.reset_view(); break;
    case VK_SPACE: events_.freeze(); return true;
    case VK_RETURN: events_.save(); return true;
    default: return false;
    }
    events_.viewChanged();
    return true;
}
}
