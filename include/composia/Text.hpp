#pragma once

#include <composia/Element.hpp>
#include <composia/TextLayout.hpp>

namespace composia {

// Non-editable text in a retained tree. The caller supplies the final font size in DIPs,
// including any desired text scaling. All calls belong on the UI thread.
class Text final : public Element {
public:
    struct Style {
        float fontSize{14};
        std::uint32_t foreground{}; // 0xRRGGBB
        DWRITE_FONT_WEIGHT weight{DWRITE_FONT_WEIGHT_NORMAL};
        DWRITE_TEXT_ALIGNMENT alignment{DWRITE_TEXT_ALIGNMENT_LEADING};
        DWRITE_PARAGRAPH_ALIGNMENT vertical{DWRITE_PARAGRAPH_ALIGNMENT_NEAR};
        bool wrap{};
        bool ellipsis{true};
        std::wstring family{L"Segoe UI"}, locale{L"en-US"};
        bool operator==(const Style&) const = default;
    };

    explicit Text(std::wstring text);
    Text(std::wstring text, Style);
    [[nodiscard]] std::wstring_view text() const noexcept { return text_; }
    [[nodiscard]] const Style& style() const noexcept { return style_; }
    // Also changes the UI Automation name. An empty string has no intrinsic size.
    void set_text(std::wstring);
    void set_style(Style);

private:
    layout::Size measure_content(layout::Size) const override;
    void paint(ScopedSurfaceDraw&) override;
    std::wstring text_;
    Style style_;
    mutable TextLayout layout_;
    mutable layout::Size measured_{};   // Cached measurement for measuredWidth_.
    mutable float measuredWidth_{-1};
};

}
