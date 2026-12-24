#include "Theme.hpp"
#include "Text.hpp"
#include <composia/ElementAccessibility.hpp>
#include <algorithm>
#include <cmath>

using namespace composia;

namespace editor {
namespace {
const std::wstring& icon_family(IDWriteFactory7* factory) {
    static const std::wstring family = [&] {
        wil::com_ptr<IDWriteFontCollection> fonts;
        UINT32 index{};
        BOOL found{};
        const bool fluent = SUCCEEDED(factory->GetSystemFontCollection(fonts.put(), FALSE)) &&
            SUCCEEDED(fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &found)) && found;
        return std::wstring{fluent ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets"};
    }();
    return family;
}
}

namespace {
std::uint32_t mix(std::uint32_t from, std::uint32_t to, float share) {
    std::uint32_t result{};
    for (const int shift : {0, 8, 16}) {
        const auto a = static_cast<float>(from >> shift & 0xFF), b = static_cast<float>(to >> shift & 0xFF);
        result |= static_cast<std::uint32_t>(a + (b - a) * share) << shift;
    }
    return result;
}
}

Theme Theme::from(const Appearance& system, ThemeChoice choice) {
    auto look = system;
    // A contrast theme always wins over the application's own choice.
    if (!look.highContrast && choice != ThemeChoice::system) { look.dark = choice == ThemeChoice::dark; }
    Theme t;
    t.tokens = ui::StyleTokens::from(look);
    t.dark = look.dark && !look.highContrast;
    t.contrast = look.highContrast;
    t.scale = look.textScale;
    if (look.highContrast) {
        t.base = t.layer = look.colors.buttonFace;
        t.page = look.colors.window;
        t.muted = t.tokens.foreground;
        t.line = look.colors.windowText;
        t.link = look.colors.hotlight;
    } else if (look.dark) {
        t.base = 0x202020;
        t.layer = 0x2B2B2B;
        t.page = 0x272727;
        t.muted = 0xC5C5C5;
        t.line = 0x3A3A3A;
        t.link = mix(look.accent, 0xFFFFFF, .5f);
    } else {
        t.base = 0xEEF1F6;
        t.layer = 0xFBFCFD;
        t.page = 0xFFFFFF;
        t.muted = 0x5D5D5D;
        t.line = 0xE3E5E8;
        t.link = mix(look.accent, 0, .2f);
    }
    t.tokens.border = t.contrast ? t.tokens.border : look.dark ? 0x4A4A4A : 0xD0D3D8;
    return t;
}

void Label::draw(ScopedSurfaceDraw& draw, std::wstring_view text, layout::Rect box, std::uint32_t rgb, const Font& font) {
    if (text.empty() || box.width <= 0 || box.height <= 0) { return; }
    if (!layout_ || text_ != text || font_ != font) {
        auto* factory = draw.text_factory().get();
        layout_.emplace(factory, text, font.size, font.weight, font.icon ? std::wstring_view{icon_family(factory)} : L"Segoe UI");
        auto* layout = layout_->layout().get();
        THROW_IF_FAILED(layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        THROW_IF_FAILED(layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        THROW_IF_FAILED(layout->SetTextAlignment(font.align == Align::center ? DWRITE_TEXT_ALIGNMENT_CENTER :
            font.align == Align::right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING));
        if (!font.icon) {
            wil::com_ptr<IDWriteInlineObject> ellipsis;
            THROW_IF_FAILED(factory->CreateEllipsisTrimmingSign(layout_->format().get(), ellipsis.put()));
            constexpr DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            THROW_IF_FAILED(layout->SetTrimming(&trimming, ellipsis.get()));
        }
        text_ = text;
        font_ = font;
    }
    layout_->resize(box.width, box.height);
    draw.context()->DrawTextLayout({box.x, box.y}, layout_->layout().get(), draw.solid_brush(rgb), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

float text_width(IDWriteFactory7* factory, std::wstring_view text, float size, DWRITE_FONT_WEIGHT weight) {
    if (text.empty()) { return 0; }
    TextLayout layout{factory, text, size, weight};
    THROW_IF_FAILED(layout.layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
    return std::ceil(layout.metrics().widthIncludingTrailingWhitespace);
}

void draw_focus(ScopedSurfaceDraw& draw, layout::Rect r, float radius, const Theme& theme) {
    draw.context()->DrawRoundedRectangle({{r.x + 1, r.y + 1, r.x + r.width - 1, r.y + r.height - 1}, radius, radius},
        draw.solid_brush(theme.tokens.focus), 2);
}

ui::Control::Renderer button_renderer(const Theme* theme, ButtonLook look) {
    return [theme, look, label = Label{}](ScopedSurfaceDraw& draw, const ui::Control& control, ui::State s, const ui::StyleTokens& t) mutable {
        const auto b = control.bounds();
        const D2D1_ROUNDED_RECT face{{look.outline ? .5f : 0, look.outline ? .5f : 0, b.width - (look.outline ? .5f : 0),
            b.height - (look.outline ? .5f : 0)}, look.radius, look.radius};
        const bool hot = !s.disabled && (s.hovered || s.pressed);
        // Contrast themes have a single surface color, so a hot or checked control takes the accent.
        const bool accent = !s.disabled && (look.accent || (theme->contrast && hot) || (s.selected && !look.icon));
        auto ink = s.disabled ? t.disabled : accent ? t.accentForeground : t.foreground;
        auto* dc = draw.context().get();
        if (look.danger && hot && !theme->contrast) {
            dc->FillRoundedRectangle(face, draw.solid_brush(0xC42B1C, s.pressed ? .9f : 1));
            ink = 0xFFFFFF;
        } else if (accent) {
            dc->FillRoundedRectangle(face, draw.solid_brush(t.accent, s.pressed ? .8f : hot ? .9f : 1));
        } else if (hot || s.selected) {
            // Translucent, to work over Mica, the layer and a card alike.
            dc->FillRoundedRectangle(face, draw.solid_brush(t.foreground, s.pressed ? .05f : .08f));
        }
        if (look.outline && !accent) { dc->DrawRoundedRectangle(face, draw.solid_brush(s.disabled ? theme->line : t.border)); }
        const wchar_t icon[]{look.icon, 0};
        label.draw(draw, look.icon ? std::wstring_view{icon} : control.name(), {0, 0, b.width, b.height}, ink,
            {.size = look.icon ? look.size : look.size * theme->scale, .icon = look.icon != 0, .align = Label::Align::center});
        if (s.focusVisible) { draw_focus(draw, {0, 0, b.width, b.height}, look.radius, *theme); }
    };
}

std::shared_ptr<TextBox> make_field(const Theme& theme, std::wstring name, std::wstring hint) {
    auto field = std::make_shared<TextBox>(TextBox::Options{.name = std::move(name), .fontSize = 14, .padding = 6});
    field->set_painter([&theme, hint = std::move(hint), label = Label{}](ScopedSurfaceDraw& draw, TextBox& box) mutable {
        const auto b = box.bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT face{{.5f, .5f, b.width - .5f, b.height - .5f}, 4, 4};
        dc->FillRoundedRectangle(face, draw.solid_brush(theme.page));
        if (!length_of(box)) { label.draw(draw, hint, {8, 0, b.width - 12, b.height}, theme.muted, {.size = 14 * theme.scale}); }
        box.draw_text(draw);
        box.draw_caret(draw);
        dc->DrawRoundedRectangle(face, draw.solid_brush(theme.tokens.border));
        if (box.focused()) { dc->FillRectangle({2, b.height - 2, b.width - 2, b.height}, draw.solid_brush(theme.tokens.accent)); }
    });
    style_field(*field, theme);
    return field;
}

void style_field(TextBox& field, const Theme& theme) {
    auto style = field.options();
    style.fontSize = 14 * theme.scale;
    style.foreground = colorref(theme.tokens.foreground);
    style.background = colorref(theme.page);
    style.selectionColor = colorref(theme.tokens.accent);
    style.selectedTextColor = colorref(theme.tokens.accentForeground);
    field.set_style(style);
}

void Panel::paint(ScopedSurfaceDraw& draw) {
    const auto b = bounds();
    auto* dc = draw.context().get();
    if (edges_ & card) {
        const D2D1_ROUNDED_RECT box{{.5f, .5f, b.width - .5f, b.height - .5f}, 7, 7};
        dc->FillRoundedRectangle(box, draw.solid_brush(theme_.layer));
        dc->DrawRoundedRectangle(box, draw.solid_brush(theme_.contrast ? theme_.line : theme_.tokens.border));
        return;
    }
    dc->FillRectangle({0, 0, b.width, b.height}, draw.solid_brush(theme_.layer));
    if (edges_ & top) { dc->FillRectangle({0, 0, b.width, 1}, draw.solid_brush(theme_.line)); }
    if (edges_ & bottom) { dc->FillRectangle({0, b.height - 1, b.width, b.height}, draw.solid_brush(theme_.line)); }
}

Caption::Caption(const Theme& theme, IDWriteFactory7* factory, std::wstring text, float size, bool muted,
                 DWRITE_FONT_WEIGHT weight, std::wstring automationId)
    : theme_(theme), factory_(factory), text_(std::move(text)), automationId_(std::move(automationId)), size_(size),
      muted_(muted), weight_(weight) { describe(); }

void Caption::set_text(std::wstring text) {
    if (text == text_) { return; }
    text_ = std::move(text);
    describe();
    invalidate();
}

void Caption::describe() {
    const float size = size_ * theme_.scale;
    set_preferred_size({text_width(factory_, text_, size, weight_) + (text_.empty() ? 0 : 1), std::ceil(size * 1.6f)});
    if (text_.empty()) { clear_accessibility(); }
    else { set_accessibility({.name = text_, .automationId = automationId_, .controlType = UIA_TextControlTypeId}); }
}

void Caption::paint(ScopedSurfaceDraw& draw) {
    label_.draw(draw, text_, {0, 0, bounds().width, bounds().height}, muted_ ? theme_.muted : theme_.tokens.foreground,
        {.size = size_ * theme_.scale, .weight = weight_});
}

void place(Element& element, layout::Rect r) {
    element.set_preferred_size({std::max(0.f, r.width), std::max(0.f, r.height)});
    element.set_offset({r.x, r.y});
}
}
