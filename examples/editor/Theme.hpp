#pragma once

#include <composia/Appearance.hpp>
#include <composia/Control.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextBox.hpp>
#include <composia/TextLayout.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace editor {
namespace ui = composia::controls;

enum class ThemeChoice { system, light, dark };

// The colors of one window. Elements keep a pointer to it and repaint after a change.
struct Theme {
    ui::StyleTokens tokens;     // For the controls and menus.
    std::uint32_t base{};       // Behind the tabs where Windows draws no Mica.
    std::uint32_t layer{};      // The active tab, the menu row and the status bar.
    std::uint32_t page{};       // The document.
    std::uint32_t muted{}, line{};
    std::uint32_t link{};       // The accent, moved away from the page until it reads as text.
    float scale{1};             // Windows' text size setting.
    bool dark{}, contrast{};
    [[nodiscard]] static Theme from(const composia::Appearance&, ThemeChoice);
};

[[nodiscard]] constexpr COLORREF colorref(std::uint32_t rgb) noexcept {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

// One line of text, shaped again only when the text, font or width changes.
class Label {
public:
    enum class Align { left, center, right };
    struct Font {
        float size{14};
        DWRITE_FONT_WEIGHT weight{DWRITE_FONT_WEIGHT_NORMAL};
        bool icon{};
        Align align{Align::left};
        bool operator==(const Font&) const = default;
    };
    // Centers the line in the box vertically and trims it with an ellipsis.
    void draw(composia::ScopedSurfaceDraw&, std::wstring_view, composia::layout::Rect box, std::uint32_t rgb, const Font&);

private:
    std::wstring text_;
    Font font_;
    std::optional<composia::TextLayout> layout_;
};
[[nodiscard]] float text_width(IDWriteFactory7*, std::wstring_view, float size, DWRITE_FONT_WEIGHT = DWRITE_FONT_WEIGHT_NORMAL);

// Segoe Fluent Icons on Windows 11 and Segoe MDL2 Assets before it share these code points.
namespace glyph {
inline constexpr wchar_t add = 0xE710, more = 0xE712, settings = 0xE713, up = 0xE70E, down = 0xE70D, left = 0xE76B, right = 0xE76C,
    check = 0xE73E, back = 0xE72B, close = 0xE8BB, minimize = 0xE921, maximize = 0xE922, restore = 0xE923, search = 0xE721,
    dot = 0x25CF, bold = 0xE8DD, italic = 0xE8DB, struck = 0xEDE0, link = 0xE71B, list = 0xE8FD, table = 0xE80A, heading = 0xE8E9, eraser = 0xE75C,
    reading = 0xE736, box = 0xE739, ticked = 0xE73A;
}

struct ButtonLook {
    wchar_t icon{};         // Drawn instead of the control's name.
    float size{14};
    bool accent{};          // The default action.
    bool outline{};
    bool danger{};          // The caption's close button.
    float radius{4};
};
// Draws a button or toggle. The pointer must outlive the control, as the window's theme does.
[[nodiscard]] ui::Control::Renderer button_renderer(const Theme*, ButtonLook);
void draw_focus(composia::ScopedSurfaceDraw&, composia::layout::Rect, float radius, const Theme&);

// A single-line field with a hint, and its colors and font again after the theme changes.
[[nodiscard]] std::shared_ptr<composia::TextBox> make_field(const Theme&, std::wstring name, std::wstring hint);
void style_field(composia::TextBox&, const Theme&);

// A filled area with optional hairlines, for the menu row and the status bar.
class Panel : public composia::Element {
public:
    enum Edge : unsigned { none = 0, top = 1, bottom = 2, card = 4 };
    Panel(const Theme& theme, composia::ElementLayout layout, unsigned edges = none) : Element(layout), theme_(theme), edges_(edges) {}
protected:
    void paint(composia::ScopedSurfaceDraw&) override;
    const Theme& theme_;
private:
    unsigned edges_;
};

// Static text that sizes itself. UI Automation reads it as Text.
class Caption final : public composia::Element {
public:
    Caption(const Theme&, IDWriteFactory7*, std::wstring text, float size = 14, bool muted = false,
            DWRITE_FONT_WEIGHT = DWRITE_FONT_WEIGHT_NORMAL, std::wstring automationId = {});
    void set_text(std::wstring);
    void remeasure() { describe(); } // After the theme's text scale changes.
    [[nodiscard]] const std::wstring& text() const noexcept { return text_; }
private:
    void describe();
    void paint(composia::ScopedSurfaceDraw&) override;
    const Theme& theme_;
    IDWriteFactory7* factory_;
    std::wstring text_, automationId_;
    float size_;
    bool muted_;
    DWRITE_FONT_WEIGHT weight_;
    Label label_;
};

// Gives a canvas child its size and place in DIPs.
void place(composia::Element&, composia::layout::Rect);
}
