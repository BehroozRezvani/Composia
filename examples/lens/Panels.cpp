#include "Panels.hpp"
#include <composia/ElementAccessibility.hpp>
#include <algorithm>
#include <array>
#include <format>

using namespace composia;

namespace lens {
namespace {
constexpr auto center = DWRITE_TEXT_ALIGNMENT_CENTER, right = DWRITE_TEXT_ALIGNMENT_TRAILING;
constexpr auto semibold = DWRITE_FONT_WEIGHT_SEMI_BOLD;

D2D1_ROUNDED_RECT rounded(float width, float height, float radius) { return {{.5f, .5f, width - .5f, height - .5f}, radius, radius}; }
std::uint32_t ink_on(RgbColor color) { return prefers_dark_ink(color) ? 0x111111 : 0xFFFFFF; }
void fill_card(ScopedSurfaceDraw& draw, const D2D1_ROUNDED_RECT& box, std::uint32_t fill, std::uint32_t line, float width = 1) {
    draw.context()->FillRoundedRectangle(box, draw.solid_brush(fill));
    draw.context()->DrawRoundedRectangle(box, draw.solid_brush(line), width);
}
}

std::wstring_view contrast_grade(double ratio) noexcept { return ratio >= 7 ? L"AAA" : ratio >= 4.5 ? L"AA" : ratio >= 3 ? L"AA large" : L"fails AA"; }

std::shared_ptr<Panel> make_panel(const LensTheme& theme, ElementLayout layout, bool lineBelow) {
    return std::make_shared<Panel>([&theme, lineBelow](ScopedSurfaceDraw& draw, layout::Size b) {
        draw.context()->FillRectangle({0, 0, b.width, b.height}, draw.solid_brush(theme.surface));
        draw.context()->FillRectangle(lineBelow ? D2D1_RECT_F{0, b.height - 1, b.width, b.height} : D2D1_RECT_F{0, 0, 1, b.height}, draw.solid_brush(theme.line));
    }, layout);
}

void Heading::set_text(std::wstring text) {
    if (text == text_) { return; }
    text_ = std::move(text);
    invalidate();
}
void Heading::paint(ScopedSurfaceDraw& draw) {
    auto style = style_;
    style.size *= theme_.textScale;
    label_.draw(draw, text_, {0, 0, bounds().width, bounds().height}, muted_ ? theme_.muted : theme_.text, style);
}

Launch::Launch(const LensTheme& theme, bool supported, std::shared_ptr<ui::Button> choose, std::shared_ptr<ui::Button> follow)
    : Element({.kind = ElementLayout::Kind::stack, .gap = 8, .padding = {24, 96, 24, 0}, .crossAlign = layout::Align::center, .mainAlign = layout::Align::center}),
      theme_(theme), supported_(supported) {
    add(std::move(choose));
    add(std::move(follow));
}

void Launch::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    auto* dc = draw.context().get();
    const float width = std::min(480.f, b.width - 40), height = std::min(350.f, b.height - 28);
    const float left = (b.width - width) / 2, top = (b.height - height) / 2, x = b.width / 2, y = top + 42;
    if (!theme_.highContrast) {
        auto* dot = draw.solid_brush(theme_.border, .35f);
        for (float row = 20; row < b.height - 16; row += 24) {
            for (float column = 20; column < b.width - 16; column += 24) { dc->FillRectangle({column, row, column + 1.5f, row + 1.5f}, dot); }
        }
    }
    const D2D1_ROUNDED_RECT card{{left, top, left + width, top + height}, 12, 12};
    fill_card(draw, card, theme_.surface, theme_.border);
    auto* accent = draw.solid_brush(theme_.controls.accent);
    dc->DrawEllipse({{x, y}, 16, 16}, accent, 2);
    for (const float side : {-1.f, 1.f}) {
        dc->DrawLine({x + side * 9, y}, {x + side * 22, y}, accent, 2);
        dc->DrawLine({x, y + side * 9}, {x, y + side * 22}, accent, 2);
    }
    dc->FillRectangle({x - 3, y - 3, x + 3, y + 3}, accent);
    title_.draw(draw, L"Composia Lens", {left + 24, top + 70, left + width - 24, top + 100}, theme_.text, {.size = 20 * theme_.textScale, .weight = semibold, .align = center});
    detail_.draw(draw, supported_ ? L"Magnify, measure and pick colors from a window or the screen.\nNothing is captured until you choose." :
        L"This Windows session does not support screen capture.",
        {left + 28, top + 106, left + width - 28, top + 150}, theme_.muted, {.size = 12.5f * theme_.textScale, .align = center, .wrap = true});
    hints_.draw(draw, L"Drag to pan  \u00B7  Shift-drag to measure  \u00B7  Wheel to zoom\nSpace freezes  \u00B7  A and B store frames  \u00B7  C copies the color",
        {left + 20, top + height - 58, left + width - 20, top + height - 12}, theme_.muted, {.size = 11.5f * theme_.textScale, .align = center, .wrap = true});
}

void StatusBar::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    fill_card(draw, rounded(b.width, b.height, 6), theme_.surface, theme_.line);
    const auto [name, color] = [&]() -> std::pair<const wchar_t*, std::uint32_t> {
        switch (model_.mode()) {
        case ViewMode::live: return {L"LIVE", theme_.live};
        case ViewMode::frozen_a: return {L"SLOT A", theme_.frozen};
        case ViewMode::frozen_b: return {L"SLOT B", theme_.frozen};
        case ViewMode::compare_ab: return {L"A / B", theme_.compare};
        case ViewMode::empty: break;
        }
        return {L"READY", theme_.muted};
    }();
    const D2D1_ROUNDED_RECT badge{{6, 5, 64, b.height - 5}, 4, 4};
    draw.context()->FillRoundedRectangle(badge, draw.solid_brush(color, theme_.highContrast ? 1 : .18f));
    badge_.draw(draw, name, badge.rect, theme_.highContrast ? theme_.controls.accentForeground : color,
        {.size = 10.5f * theme_.textScale, .weight = semibold, .align = center});
    std::wstring text;
    if (model_.mode() == ViewMode::empty) { text = notice_.empty() ? L"Choose a window or monitor to begin" : notice_; }
    else {
        const auto size = model_.active_frame_size();
        const auto pixel = model_.inspected_pixel();
        text = model_.mode() == ViewMode::compare_ab ? std::format(L"A {:.0f}% of the width", model_.split_ratio() * 100)
                                                     : std::format(L"{}  {} × {}", model_.active_source_label(), size.width, size.height);
        text += std::format(L"  \u00B7  {}, {}", pixel.x, pixel.y);
        if (const auto measured = model_.measurement()) {
            const auto box = measured->size();
            text += std::format(L"  \u00B7  {} × {} px, diagonal {:.1f}", box.width, box.height, std::hypot(box.width, box.height));
        }
    }
    const auto& other = !feedback_.empty() ? feedback_ : model_.mode() == ViewMode::empty ? std::wstring{} : notice_;
    const float room = other.empty() ? 0 : std::min(260.f, b.width * .42f);
    left_.draw(draw, text, {72, 0, b.width - room - 12, b.height}, theme_.text, {.size = 11.5f * theme_.textScale});
    right_.draw(draw, other, {b.width - room - 10, 0, b.width - 10, b.height}, theme_.highContrast ? theme_.text : theme_.controls.accent,
        {.size = 11.5f * theme_.textScale, .weight = semibold, .align = right});
}

void SwatchCard::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    const float s = theme_.textScale;
    fill_card(draw, rounded(b.width, b.height, 8), theme_.card, theme_.border);
    const auto color = model_.primary_color();
    if (!color) {
        first_.draw(draw, L"No pixel sampled", {12, 18, b.width - 12, 44}, theme_.text, {.size = 13 * s, .weight = semibold, .align = center});
        second_.draw(draw, L"Its HEX, RGB and HSL values\nwill appear here.", {16, 48, b.width - 16, b.height - 12}, theme_.muted, {.size = 11.5f * s, .align = center, .wrap = true});
        return;
    }
    const auto pixel = model_.inspected_pixel();
    const auto chip = [&](RgbColor c, float left, float to) {
        fill_card(draw, {{left, 10, to, 68}, 6, 6}, c.to_rgb24(), theme_.border);
    };
    if (const auto other = model_.secondary_color(); other && model_.mode() == ViewMode::compare_ab) {
        const float middle = b.width / 2, ratio = static_cast<float>(contrast_ratio(*color, *other));
        chip(*color, 10, middle - 2);
        chip(*other, middle + 2, b.width - 10);
        const Text::Style mono{.size = 12 * s, .weight = semibold, .align = center, .mono = true};
        first_.draw(draw, L"A " + format_hex(*color), {10, 10, middle - 2, 68}, ink_on(*color), mono);
        second_.draw(draw, L"B " + format_hex(*other), {middle + 2, 10, b.width - 10, 68}, ink_on(*other), mono);
        third_.draw(draw, std::format(L"Contrast {:.1f}:1  {}", ratio, contrast_grade(ratio)), {12, 72, b.width - 12, 92}, theme_.text, {.size = 11.5f * s, .weight = semibold});
        fourth_.draw(draw, format_delta(*color, *other), {12, 92, b.width - 12, b.height - 6}, theme_.muted, {.size = 11 * s, .mono = true});
        return;
    }
    chip(*color, 10, b.width - 10);
    first_.draw(draw, format_hex(*color), {22, 16, b.width - 22, 44}, ink_on(*color), {.size = 18 * s, .weight = DWRITE_FONT_WEIGHT_BOLD, .mono = true});
    second_.draw(draw, std::format(L"X {}  Y {}", pixel.x, pixel.y), {22, 44, b.width - 22, 62}, ink_on(*color), {.size = 11 * s, .mono = true});
    const double white = contrast_ratio(*color, {255, 255, 255}), black = contrast_ratio(*color, {0, 0, 0});
    third_.draw(draw, std::format(L"White text {:.1f}:1 {}   Black {:.1f}:1 {}", white, contrast_grade(white), black, contrast_grade(black)),
        {10, 73, b.width - 10, 93}, theme_.muted, {.size = 11 * s});
    fourth_.draw(draw, model_.active_source_label(), {10, 93, b.width - 10, b.height - 6}, theme_.text, {.size = 11 * s});
}

ui::Control::Renderer slider_renderer(const LensTheme* theme) {
    return [theme](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
        const auto b = c.bounds();
        const auto& slider = static_cast<const ui::Slider&>(c);
        const float left = 9, end = b.width - 9, y = b.height / 2;
        const float x = left + static_cast<float>((slider.value() - LensModel::minZoom) / (LensModel::maxZoom - LensModel::minZoom)) * (end - left);
        auto* ink = draw.solid_brush(s.disabled ? t.disabled : t.accent);
        auto* dc = draw.context().get();
        dc->DrawLine({left, y}, {end, y}, draw.solid_brush(theme->border), 3);
        dc->DrawLine({left, y}, {x, y}, ink, 3);
        dc->FillEllipse({{x, y}, s.hovered || s.pressed ? 7.f : 6.f, s.hovered || s.pressed ? 7.f : 6.f}, ink);
        if (s.focusVisible) { draw_focus(draw, rounded(b.width, b.height, 4), t); }
    };
}

ui::Control::Renderer copy_renderer(const LensTheme* theme, const LensModel* model, ColorFormat format, std::wstring tag) {
    return [theme, model, format, tag = std::move(tag), name = Text{}, value = Text{}, action = Text{}](ScopedSurfaceDraw& draw, const ui::Control& c,
            ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        const bool lit = !s.disabled && (s.hovered || s.focusVisible);
        fill_card(draw, rounded(b.width, b.height, t.radius), s.disabled ? theme->card : s.pressed ? t.pressed : s.hovered ? t.hover : t.background,
            lit ? t.accent : theme->line);
        if (s.focusVisible) { draw_focus(draw, rounded(b.width, b.height, t.radius), t); }
        name.draw(draw, tag, {10, 0, 44, b.height}, s.disabled ? t.disabled : theme->muted, {.size = 10.5f * theme->textScale, .weight = semibold});
        value.draw(draw, model->primary_color() ? format_color(*model->primary_color(), format) : L"\u2014", {46, 0, b.width - (lit ? 48.f : 10.f), b.height},
            s.disabled ? t.disabled : theme->text, {.size = 12 * theme->textScale, .weight = semibold, .mono = true});
        if (lit) { action.draw(draw, L"Copy", {b.width - 46, 0, b.width - 10, b.height}, theme->highContrast ? theme->text : t.accent, {.size = 11 * theme->textScale, .weight = semibold, .align = right}); }
    };
}

ui::Control::Renderer slot_renderer(const LensTheme* theme, const LensModel* model, bool slotA) {
    return [theme, model, slotA, title = Text{}, detail = Text{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        const auto& slot = slotA ? model->slot_a() : model->slot_b();
        const bool shown = model->mode() == ViewMode::compare_ab || model->mode() == (slotA ? ViewMode::frozen_a : ViewMode::frozen_b);
        fill_card(draw, rounded(b.width, b.height, t.radius), s.disabled ? theme->card : s.pressed ? t.pressed : s.hovered ? t.hover : theme->card,
            shown ? t.accent : theme->border, shown ? 1.5f : 1);
        if (s.focusVisible) { draw_focus(draw, rounded(b.width, b.height, t.radius), t); }
        title.draw(draw, slotA ? L"Slot A" : L"Slot B", {10, 5, b.width - 10, 24}, slot.populated ? theme->text : theme->muted, {.size = 11.5f * theme->textScale, .weight = semibold});
        detail.draw(draw, slot.populated ? std::format(L"{} × {}", slot.size.width, slot.size.height) : L"Empty", {10, 24, b.width - 10, b.height - 4},
            theme->muted, {.size = 10.5f * theme->textScale, .mono = true});
    };
}

ui::Control::Renderer history_renderer(const LensTheme* theme, const LensModel* model) {
    return [theme, model, hint = Text{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        fill_card(draw, rounded(b.width, b.height, 6), theme->card, s.focusVisible ? t.focus : theme->line);
        if (model->history().empty()) {
            hint.draw(draw, L"Copied and saved colors appear here\nand stay for the next time.", {12, b.height / 2 - 18, b.width - 12, b.height},
                theme->muted, {.size = 11.5f * theme->textScale, .align = center, .wrap = true});
        }
    };
}

ui::List::RowRenderer history_row_renderer(const LensTheme* theme, const LensModel* model) {
    // The list realizes only the rows on screen, so a few labels in rotation are enough.
    return [theme, model, labels = std::array<std::array<Text, 3>, 24>{}](ScopedSurfaceDraw& draw, std::size_t row, std::wstring_view, layout::Size size,
            ui::State s, const ui::StyleTokens& t) mutable {
        if (row >= model->history().size()) { return; }
        const auto& [color, pixel, source] = model->history()[row];
        auto& [value, where, action] = labels[row % labels.size()];
        const D2D1_ROUNDED_RECT face{{4, 2, size.width - 4, size.height - 2}, 5, 5};
        const bool lit = s.selected || s.hovered;
        if (lit) { draw.context()->FillRoundedRectangle(face, draw.solid_brush(t.hover)); }
        if (s.focusVisible || (lit && theme->highContrast)) { draw_focus(draw, face, t); }
        fill_card(draw, {{14, 8, 36, size.height - 8}, 4, 4}, color.to_rgb24(), theme->border);
        const float to = size.width - (lit ? 48.f : 10.f);
        value.draw(draw, format_hex(color), {44, 3, to, 20}, theme->text, {.size = 12 * theme->textScale, .weight = semibold, .mono = true});
        where.draw(draw, std::format(L"{}, {}  {}", pixel.x, pixel.y, source), {44, 19, to, size.height - 3}, theme->muted, {.size = 10.5f * theme->textScale});
        if (lit) { action.draw(draw, L"Copy", {size.width - 46, 0, size.width - 12, size.height}, theme->highContrast ? theme->text : t.accent, {.size = 11 * theme->textScale, .weight = semibold, .align = right}); }
    };
}
}
