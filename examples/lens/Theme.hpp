#pragma once

#include <composia/Appearance.hpp>
#include <composia/Control.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextLayout.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace lens {
namespace ui = composia::controls;

struct LensTheme {
    ui::StyleTokens controls{};
    std::uint32_t window{}, surface{}, card{}, border{}, line{}, text{}, muted{};
    std::uint32_t live{}, frozen{}, compare{};   // The badges.
    float textScale{1};
    bool dark{}, highContrast{};
    [[nodiscard]] static LensTheme from(const composia::Appearance&) noexcept;
};

// Text shaped once and kept until the words, font or alignment change.
class Text {
public:
    struct Style {
        float size{12};
        DWRITE_FONT_WEIGHT weight{DWRITE_FONT_WEIGHT_NORMAL};
        DWRITE_TEXT_ALIGNMENT align{DWRITE_TEXT_ALIGNMENT_LEADING};
        bool mono{}, wrap{};
        bool operator==(const Style&) const = default;
    };
    void draw(composia::ScopedSurfaceDraw&, std::wstring_view, D2D1_RECT_F box, std::uint32_t rgb, const Style&);
private:
    std::wstring text_;
    Style style_;
    std::optional<composia::TextLayout> layout_;
};

void draw_focus(composia::ScopedSurfaceDraw&, D2D1_ROUNDED_RECT, const ui::StyleTokens&);
// A button or toggle. The theme must outlive the control, as the window's does.
[[nodiscard]] ui::Control::Renderer button_renderer(const LensTheme*, bool primary = false);
}
