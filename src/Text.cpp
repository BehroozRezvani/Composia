#include <composia/Text.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace composia {
namespace {
TextLayout shape(std::wstring_view text, const Text::Style& style) {
    wil::com_ptr<IDWriteFactory7> factory;
    THROW_IF_FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory7),
        reinterpret_cast<IUnknown**>(factory.put())));
    TextLayout result(factory.get(), text, style.fontSize, style.weight, style.family, style.locale);
    auto* layout = result.layout().get();
    THROW_IF_FAILED(layout->SetTextAlignment(style.alignment));
    THROW_IF_FAILED(layout->SetParagraphAlignment(style.vertical));
    THROW_IF_FAILED(layout->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP));
    if (style.ellipsis) {
        wil::com_ptr<IDWriteInlineObject> mark;
        THROW_IF_FAILED(factory->CreateEllipsisTrimmingSign(layout, mark.put()));
        const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        THROW_IF_FAILED(layout->SetTrimming(&trim, mark.get()));
    }
    return result;
}
}

Text::Text(std::wstring text) : Text(std::move(text), {}) {}

Text::Text(std::wstring text, Style style)
    : text_(std::move(text)), style_(std::move(style)), layout_(shape(text_, style_)) {
    set_accessibility({.name = text_, .controlType = UIA_TextControlTypeId});
}

void Text::set_text(std::wstring text) {
    if (text == text_) { return; }
    auto next = shape(text, style_);
    invalidate_measure();
    text_ = std::move(text);
    layout_ = std::move(next);
    measured_ = {};
    measuredWidth_ = -1;
    if (accessibility()) {
        auto info = *accessibility();
        info.name = text_;
        set_accessibility(std::move(info));
    }
}

void Text::set_style(Style style) {
    if (style == style_) { return; }
    const auto color = style.foreground;
    style.foreground = style_.foreground;
    if (style == style_) {
        style_.foreground = color;
        invalidate();
        return;
    }
    style.foreground = color;
    auto next = shape(text_, style);
    invalidate_measure();
    style_ = std::move(style);
    layout_ = std::move(next);
    measured_ = {};
    measuredWidth_ = -1;
}

layout::Size Text::measure_content(layout::Size available) const {
    auto size = Element::measure_content(available);
    if (text_.empty() || available.width <= 0 || available.height <= 0) { return size; }
    // Painting resizes the layout to the slot. Cache the last measured width so same-width
    // relayouts skip DirectWrite re-shaping and leave paint alignment untouched.
    constexpr float limit = std::numeric_limits<float>::max();
    const float width = style_.wrap ? std::min(available.width, limit) : limit;
    if (measuredWidth_ < 0 || (style_.wrap && width != measuredWidth_)) {
        // Centering in an unbounded slot can round away small advances.
        auto* text = layout_.layout().get();
        if (text->GetTextAlignment() != DWRITE_TEXT_ALIGNMENT_LEADING) {
            THROW_IF_FAILED(text->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING));
        }
        if (text->GetParagraphAlignment() != DWRITE_PARAGRAPH_ALIGNMENT_NEAR) {
            THROW_IF_FAILED(text->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR));
        }
        layout_.resize(width, limit);
        const auto metrics = layout_.metrics();
        measured_ = {std::ceil(metrics.widthIncludingTrailingWhitespace), std::ceil(metrics.height)};
        measuredWidth_ = width;
    }
    return {std::max(size.width, measured_.width), std::max(size.height, measured_.height)};
}

void Text::paint(ScopedSurfaceDraw& draw) {
    if (text_.empty()) { return; }
    const auto b = bounds();
    if (b.width <= 0 || b.height <= 0) { return; }
    auto* text = layout_.layout().get();
    if (text->GetTextAlignment() != style_.alignment) { THROW_IF_FAILED(text->SetTextAlignment(style_.alignment)); }
    if (text->GetParagraphAlignment() != style_.vertical) { THROW_IF_FAILED(text->SetParagraphAlignment(style_.vertical)); }
    layout_.resize(b.width, b.height);
    draw.context()->DrawTextLayout({0, 0}, layout_.layout().get(), draw.solid_brush(style_.foreground),
                                   D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
}

}
