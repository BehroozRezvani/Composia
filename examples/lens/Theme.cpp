#include "Theme.hpp"
#include <algorithm>

using namespace composia;

namespace lens {
LensTheme LensTheme::from(const Appearance& look) noexcept {
    LensTheme t;
    t.controls = ui::StyleTokens::from(look);
    t.controls.radius = 6;
    t.textScale = std::clamp(look.textScale, 1.f, 1.5f);
    t.dark = look.dark && !look.highContrast;
    t.highContrast = look.highContrast;
    if (look.highContrast) {
        const auto& c = look.colors;
        t.window = t.surface = c.window;
        t.card = c.buttonFace;
        t.border = t.line = t.text = t.muted = c.windowText;
        t.live = t.frozen = t.compare = c.highlight;
        return t;
    }
    if (look.dark) {
        t.window = 0x10141A; t.surface = 0x171C24; t.card = 0x1E2530; t.border = 0x2F3947; t.line = 0x252D39;
        t.text = 0xEEF3F8; t.muted = 0x93A3B8;
        t.live = 0x22C55E; t.frozen = 0xF59E0B; t.compare = 0x38BDF8;
        t.controls.background = 0x222935; t.controls.hover = 0x2B3444; t.controls.pressed = 0x1B212B;
        t.controls.border = 0x394556; t.controls.disabled = 0x5E6B7E;
    } else {
        t.window = 0xF1F4F8; t.surface = 0xFFFFFF; t.card = 0xF6F8FB; t.border = 0xD2DBE5; t.line = 0xE2E8F0;
        t.text = 0x161B22; t.muted = 0x576577;
        t.live = 0x15803D; t.frozen = 0xB45309; t.compare = 0x0369A1;
        t.controls.background = 0xF4F6F9; t.controls.hover = 0xE8EEF5; t.controls.pressed = 0xDCE4EE;
        t.controls.border = 0xC6D1DE; t.controls.disabled = 0x94A3B8;
    }
    return t;
}

void Text::draw(ScopedSurfaceDraw& draw, std::wstring_view text, D2D1_RECT_F box, std::uint32_t rgb, const Style& style) {
    const float width = box.right - box.left, height = box.bottom - box.top;
    if (text.empty() || width <= 0 || height <= 0) { return; }
    if (!layout_ || text_ != text || style_ != style) {
        auto* factory = draw.text_factory().get();
        layout_.emplace(factory, text, style.size, style.weight, style.mono ? L"Consolas" : L"Segoe UI");
        auto* layout = layout_->layout().get();
        THROW_IF_FAILED(layout->SetTextAlignment(style.align));
        THROW_IF_FAILED(layout->SetParagraphAlignment(style.wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        if (!style.wrap) {
            THROW_IF_FAILED(layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            wil::com_ptr<IDWriteInlineObject> ellipsis;
            THROW_IF_FAILED(factory->CreateEllipsisTrimmingSign(layout_->format().get(), ellipsis.put()));
            constexpr DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            THROW_IF_FAILED(layout->SetTrimming(&trimming, ellipsis.get()));
        }
        text_ = text;
        style_ = style;
    }
    layout_->resize(width, height);
    draw.context()->DrawTextLayout({box.left, box.top}, layout_->layout().get(), draw.solid_brush(rgb), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void draw_focus(ScopedSurfaceDraw& draw, D2D1_ROUNDED_RECT r, const ui::StyleTokens& tokens) {
    draw.context()->DrawRoundedRectangle({{r.rect.left + 1, r.rect.top + 1, r.rect.right - 1, r.rect.bottom - 1}, r.radiusX, r.radiusY},
        draw.solid_brush(tokens.focus), 2);
}

ui::Control::Renderer button_renderer(const LensTheme* theme, bool primary) {
    return [theme, primary, label = Text{}](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = c.bounds();
        const D2D1_ROUNDED_RECT face{{.5f, .5f, b.width - .5f, b.height - .5f}, t.radius, t.radius};
        const bool accent = !s.disabled && (primary || s.selected);
        auto* dc = draw.context().get();
        if (accent) { dc->FillRoundedRectangle(face, draw.solid_brush(t.accent, theme->highContrast ? 1 : s.pressed ? .8f : s.hovered ? .9f : 1)); }
        else {
            dc->FillRoundedRectangle(face, draw.solid_brush(s.disabled ? theme->card : s.pressed ? t.pressed : s.hovered ? t.hover : t.background));
            dc->DrawRoundedRectangle(face, draw.solid_brush(s.disabled ? theme->line : t.border));
        }
        if (s.focusVisible) { draw_focus(draw, face, t); }
        label.draw(draw, c.name(), {5, 0, b.width - 5, b.height}, s.disabled ? t.disabled : accent ? t.accentForeground : t.foreground,
            {.size = 12.5f * theme->textScale, .weight = accent ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM, .align = DWRITE_TEXT_ALIGNMENT_CENTER});
    };
}
}
