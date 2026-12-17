#include "Editor.hpp"
#include "Commands.h"
#include <composia/Application.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextLayout.hpp>
#include <commdlg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <limits>
#include <stdexcept>
#include <utility>

namespace editor {
namespace {
constexpr float baseFontSize = 16.0f, uiFontSize = 12.5f, statusFontSize = 12.0f, inputFontSize = 13.0f;
constexpr int minZoom = 50, maxZoom = 250, zoomStep = 10;
constexpr std::size_t maxRecentFiles = 8, wordCountLimit = 256 * 1024;
constexpr std::chrono::milliseconds wordCountDelay{300};

constexpr COLORREF to_colorref(std::uint32_t rgb) noexcept {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

std::wstring escape_menu_text(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (const wchar_t ch : text) {
        if (ch == L'&') { out.push_back(L'&'); }
        out.push_back(ch);
    }
    return out;
}

std::wstring plural(std::size_t count, std::wstring_view singular, std::wstring_view pluralWord) {
    return std::to_wstring(count) + L" " + std::wstring(count == 1 ? singular : pluralWord);
}

std::size_t text_length(composia::TextBox& box) {
    GETTEXTLENGTHEX info{GTL_DEFAULT, 1200};
    return static_cast<std::size_t>(std::max<LRESULT>(0, box.send(EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&info), 0)));
}

HMENU find_recent_submenu(HMENU menuBar) noexcept {
    HMENU fileMenu = GetSubMenu(menuBar, 0);
    if (!fileMenu) { return nullptr; }
    for (int i = 0, count = GetMenuItemCount(fileMenu); i < count; ++i) {
        if (HMENU sub = GetSubMenu(fileMenu, i); sub && GetMenuItemID(sub, 0) == FILE_RECENT_EMPTY) { return sub; }
    }
    return nullptr;
}
}

namespace detail {
struct Palette {
    std::uint32_t chromeBg{}, editorBg{}, text{}, mutedText{}, disabledText{}, border{};
    std::uint32_t hoverBg{}, pressedBg{}, activeBg{}, activeText{}, accent{}, selectionBg{}, selectionText{};
    bool highContrast{};
};

Palette make_palette(const composia::Appearance& look) noexcept {
    if (look.highContrast) {
        const auto& c = look.colors;
        return {c.buttonFace, c.window, c.windowText, c.buttonText, c.grayText, c.windowText,
                c.highlight, c.highlight, c.highlight, c.highlightText, c.highlight, c.highlight, c.highlightText, true};
    }
    if (look.dark) {
        return {0x202124, 0x18191B, 0xF1F3F5, 0x9AA0A6, 0x61666E, 0x34373D,
                0x2D3036, 0x383C44, look.accent, 0xFFFFFF, look.accent, look.accent, 0xFFFFFF, false};
    }
    return {0xF5F6F8, 0xFFFFFF, 0x1A1A1A, 0x5E646E, 0xA0A6B0, 0xE0E3E8,
            0xE8EBF0, 0xDCE1E8, look.accent, 0xFFFFFF, look.accent, look.accent, 0xFFFFFF, false};
}

class ChromePanel final : public composia::Element {
public:
    ChromePanel(composia::ElementLayout layout, std::shared_ptr<const Palette> palette, bool topBorder, bool bottomBorder)
        : Element(layout), palette_(std::move(palette)), topBorder_(topBorder), bottomBorder_(bottomBorder) {}

private:
    void paint(composia::ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        dc->FillRectangle({0.0f, 0.0f, b.width, b.height}, draw.solid_brush(palette_->chromeBg));
        auto* line = draw.solid_brush(palette_->border);
        if (topBorder_) { dc->DrawLine({0.0f, 0.5f}, {b.width, 0.5f}, line, 1.0f); }
        if (bottomBorder_ && b.height >= 1.0f) { dc->DrawLine({0.0f, b.height - 0.5f}, {b.width, b.height - 0.5f}, line, 1.0f); }
    }
    std::shared_ptr<const Palette> palette_;
    bool topBorder_{}, bottomBorder_{};
};

class ToolbarDivider final : public composia::Element {
public:
    explicit ToolbarDivider(std::shared_ptr<const Palette> palette) : palette_(std::move(palette)) { set_preferred_size({9.0f, 26.0f}); }

private:
    void paint(composia::ScopedSurfaceDraw& draw) override {
        draw.context()->DrawLine({4.5f, 4.0f}, {4.5f, std::max(4.0f, bounds().height - 4.0f)}, draw.solid_brush(palette_->border), 1.0f);
    }
    std::shared_ptr<const Palette> palette_;
};

class ActionButton final : public composia::Element {
public:
    struct Config {
        std::wstring label, accessibleName{}, automationId, tooltip, acceleratorKey{};
        float minWidth{}, height{26.0f};
        bool toggleable{};
        std::function<void()> onClick;
    };

    ActionButton(IDWriteFactory7* factory, std::shared_ptr<const Palette> palette, Config cfg)
        : factory_(factory), palette_(std::move(palette)), label_(std::move(cfg.label)),
          accessibleName_(std::move(cfg.accessibleName)), automationId_(std::move(cfg.automationId)),
          acceleratorKey_(std::move(cfg.acceleratorKey)), onClick_(std::move(cfg.onClick)),
          minWidth_(cfg.minWidth), height_(cfg.height), toggleable_(cfg.toggleable) {
        set_focusable(true);
        set_focus_on_press(false);
        set_cursor(composia::Cursor::hand);
        if (!cfg.tooltip.empty()) { set_tooltip(std::move(cfg.tooltip)); }
        rebuild_layout();
        sync_accessibility();
    }

    void set_label(std::wstring text) {
        if (text == label_) { return; }
        label_ = std::move(text);
        rebuild_layout();
        sync_accessibility();
        invalidate();
    }

    void set_checked(bool value) {
        if (value == checked_) { return; }
        checked_ = value;
        sync_accessibility();
        invalidate();
    }

private:
    void rebuild_layout() {
        layout_.emplace(factory_, label_, uiFontSize, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI");
        THROW_IF_FAILED(layout_->layout()->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
        THROW_IF_FAILED(layout_->layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
        THROW_IF_FAILED(layout_->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        layout_->resize(4096.0f, height_);
        set_preferred_size({std::max(minWidth_, std::ceil(layout_->metrics().widthIncludingTrailingWhitespace) + 16.0f), height_});
    }

    void sync_accessibility() {
        composia::ElementAccessibility a{};
        a.name = accessibleName_.empty() ? label_ : accessibleName_;
        a.automationId = automationId_;
        a.controlType = UIA_ButtonControlTypeId;
        if (toggleable_) {
            a.toggle = composia::ElementAccessibility::Switch{
                .on = checked_, .set = [this](bool v) { if (enabled() && v != checked_ && onClick_) { onClick_(); } }};
        } else {
            a.invoke = [this] { if (enabled() && onClick_) { onClick_(); } };
        }
        a.acceleratorKey = acceleratorKey_;
        set_accessibility(std::move(a));
    }

    void on_hover_changed(bool) override { invalidate(); }
    void on_enabled_changed(bool) override { invalidate(); }
    void on_capture_lost() noexcept override { pressed_ = false; try { invalidate(); } catch (...) {} }

    bool on_key(const composia::KeyEvent& e) override {
        if (toggleable_ && e.down && !e.alt && !e.control && !e.shift &&
            (e.key == VK_SPACE || e.key == VK_RETURN) && enabled()) {
            if (onClick_) { onClick_(); }
            return true;
        }
        return false;
    }

    bool on_pointer(const composia::PointerEvent& e) override {
        if (!enabled() || e.button != composia::PointerEvent::Button::left) { return false; }
        if (e.kind == composia::PointerEvent::Kind::down) {
            pressed_ = true;
            capture_pointer();
            invalidate();
            return true;
        }
        if (e.kind == composia::PointerEvent::Kind::up && pressed_) {
            pressed_ = false;
            release_pointer();
            invalidate();
            const auto b = bounds();
            if (e.position.x >= 0.0f && e.position.y >= 0.0f && e.position.x < b.width && e.position.y < b.height && onClick_) {
                onClick_();
            }
            return true;
        }
        return false;
    }

    void paint(composia::ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        if (b.width <= 0.0f || b.height <= 0.0f || !layout_) { return; }
        auto* dc = draw.context().get();
        const auto& p = *palette_;
        const bool isEnabled = enabled(), isHot = isEnabled && (pressed_ || hovered());
        const D2D1_ROUNDED_RECT box{{0.5f, 0.5f, std::max(1.0f, b.width - 0.5f), std::max(1.0f, b.height - 0.5f)}, 4.0f, 4.0f};
        if (isEnabled && checked_) { dc->FillRoundedRectangle(box, draw.solid_brush(p.activeBg)); }
        else if (isEnabled && pressed_) { dc->FillRoundedRectangle(box, draw.solid_brush(p.pressedBg)); }
        else if (isEnabled && hovered()) { dc->FillRoundedRectangle(box, draw.solid_brush(p.hoverBg)); }
        if (p.highContrast) { dc->DrawRoundedRectangle(box, draw.solid_brush(isEnabled ? p.border : p.disabledText), 1.0f); }
        else if (toggleable_ && !checked_ && isEnabled) { dc->DrawRoundedRectangle(box, draw.solid_brush(p.border), 1.0f); }
        if (focus_visible()) { dc->DrawRoundedRectangle(box, draw.solid_brush(p.accent), 1.5f); }
        const std::uint32_t textColor = !isEnabled ? p.disabledText : (checked_ || (p.highContrast && isHot)) ? p.activeText : p.text;
        layout_->resize(std::max(1.0f, b.width), std::max(1.0f, b.height));
        dc->DrawTextLayout({0, 0}, layout_->layout().get(), draw.solid_brush(textColor));
    }

    IDWriteFactory7* factory_{};
    std::shared_ptr<const Palette> palette_;
    std::wstring label_, accessibleName_, automationId_, acceleratorKey_;
    std::function<void()> onClick_;
    std::optional<composia::TextLayout> layout_;
    float minWidth_{}, height_{26.0f};
    bool toggleable_{}, checked_{}, pressed_{};
};

class StatusText final : public composia::Element {
public:
    StatusText(IDWriteFactory7* factory, std::shared_ptr<const Palette> palette, std::wstring automationId,
        float height = 26.0f, bool collapseWhenEmpty = false)
        : factory_(factory), palette_(std::move(palette)), automationId_(std::move(automationId)),
          height_(height), collapseWhenEmpty_(collapseWhenEmpty) { set_preferred_size({0.0f, height_}); }

    [[nodiscard]] bool empty() const noexcept { return text_.empty(); }

    void set_text(std::wstring text) {
        if (text == text_) { return; }
        text_ = std::move(text);
        if (text_.empty()) {
            layout_.reset();
            if (collapseWhenEmpty_) { set_preferred_size({0.0f, height_}); }
            clear_accessibility();
        } else {
            layout_.emplace(factory_, text_, statusFontSize, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI");
            THROW_IF_FAILED(layout_->layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
            THROW_IF_FAILED(layout_->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            THROW_IF_FAILED(layout_->layout()->SetTrimming(&trimming, nullptr));
            layout_->resize(4096.0f, height_);
            set_preferred_size({std::ceil(layout_->metrics().widthIncludingTrailingWhitespace) + 4.0f, height_});
            set_accessibility({.name = text_, .automationId = automationId_, .controlType = UIA_TextControlTypeId});
        }
        invalidate();
    }

private:
    void paint(composia::ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        if (!layout_ || b.width <= 0.0f || b.height <= 0.0f) { return; }
        layout_->resize(std::max(1.0f, b.width), std::max(1.0f, b.height));
        draw.context()->DrawTextLayout({2, 0}, layout_->layout().get(), draw.solid_brush(palette_->mutedText));
    }

    IDWriteFactory7* factory_{};
    std::shared_ptr<const Palette> palette_;
    std::wstring text_, automationId_;
    std::optional<composia::TextLayout> layout_;
    float height_{26.0f};
    bool collapseWhenEmpty_{};
};

composia::TextBox::Painter make_input_painter(IDWriteFactory7* factory, std::shared_ptr<const Palette> palette, std::wstring_view hint) {
    auto placeholder = std::make_shared<composia::TextLayout>(factory, hint, inputFontSize, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI");
    THROW_IF_FAILED(placeholder->layout()->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER));
    THROW_IF_FAILED(placeholder->layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
    return [palette = std::move(palette), placeholder = std::move(placeholder)](composia::ScopedSurfaceDraw& draw, composia::TextBox& box) {
        const auto b = box.bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT frame{{0.5f, 0.5f, std::max(1.0f, b.width - 0.5f), std::max(1.0f, b.height - 0.5f)}, 4.0f, 4.0f};
        dc->FillRoundedRectangle(frame, draw.solid_brush(palette->editorBg));
        if (text_length(box) == 0) {
            const float inset = box.options().padding;
            placeholder->resize(std::max(1.0f, b.width - 2.0f * inset), std::max(1.0f, b.height));
            dc->DrawTextLayout({inset, 0}, placeholder->layout().get(), draw.solid_brush(palette->mutedText));
        }
        box.draw_text(draw);
        box.draw_caret(draw);
        dc->DrawRoundedRectangle(frame, draw.solid_brush(box.focused() ? palette->accent : palette->border), box.focused() ? 1.5f : 1.0f);
    };
}
}

Editor::Editor(composia::Application& app)
    : Editor(app, std::make_shared<composia::Element>(composia::ElementLayout{
          .kind = composia::ElementLayout::Kind::flex, .axis = composia::layout::Axis::vertical})) {}

Editor::~Editor() = default;

Editor::Editor(composia::Application& app, std::shared_ptr<composia::Element> root)
    : ElementWindow(app, L"Untitled - Composia Editor", 880, 600, Content::native, root),
      palette_(std::make_shared<detail::Palette>(detail::make_palette(app.appearance()))),
      root_(std::move(root)),
      statsTimer_(app, [this] { refresh_word_count(); }) {
    auto* textFactory = app.graphics().text_factory().get();
    wil::unique_hmenu menu{LoadMenuW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(EDITOR_MENU))};
    THROW_LAST_ERROR_IF(!menu);
    recentMenu_ = find_recent_submenu(menu.get());
    THROW_IF_WIN32_BOOL_FALSE(SetMenu(hwnd(), menu.get()));
    menu.release();

    const auto make_btn = [&](detail::ActionButton::Config cfg) {
        return std::make_shared<detail::ActionButton>(textFactory, palette_, std::move(cfg));
    };
    const auto make_spacer = [] {
        auto s = std::make_shared<composia::Element>();
        s->set_flex_grow(1.0f);
        return s;
    };

    // Toolbar
    toolbar_ = std::make_shared<detail::ChromePanel>(
        composia::ElementLayout{.kind = composia::ElementLayout::Kind::flex, .axis = composia::layout::Axis::horizontal,
            .gap = 4.0f, .padding = {10.0f, 6.0f, 10.0f, 6.0f}, .crossAlign = composia::layout::Align::center},
        palette_, false, true);
    toolbar_->set_preferred_size({0.0f, 38.0f});
    toolbar_->set_accessibility({.name = L"Toolbar", .automationId = L"editor-toolbar", .controlType = UIA_ToolBarControlTypeId});
    toolbar_->add(make_btn({.label = L"New", .automationId = L"btn-new", .tooltip = L"New document (Ctrl+N)", .acceleratorKey = L"Ctrl+N", .onClick = [this] { run_command(FILE_NEW); }}));
    toolbar_->add(make_btn({.label = L"Open", .automationId = L"btn-open", .tooltip = L"Open file (Ctrl+O)", .acceleratorKey = L"Ctrl+O", .onClick = [this] { run_command(FILE_OPEN); }}));
    toolbar_->add(make_btn({.label = L"Save", .automationId = L"btn-save", .tooltip = L"Save file (Ctrl+S)", .acceleratorKey = L"Ctrl+S", .onClick = [this] { run_command(FILE_SAVE); }}));
    toolbar_->add(std::make_shared<detail::ToolbarDivider>(palette_));
    undoButton_ = make_btn({.label = L"Undo", .automationId = L"btn-undo", .tooltip = L"Undo (Ctrl+Z)", .acceleratorKey = L"Ctrl+Z", .onClick = [this] { field_->undo(); refresh_caret_and_actions(); }});
    redoButton_ = make_btn({.label = L"Redo", .automationId = L"btn-redo", .tooltip = L"Redo (Ctrl+Y)", .acceleratorKey = L"Ctrl+Y", .onClick = [this] { field_->redo(); refresh_caret_and_actions(); }});
    toolbar_->add(undoButton_);
    toolbar_->add(redoButton_);
    toolbar_->add(std::make_shared<detail::ToolbarDivider>(palette_));
    findButton_ = make_btn({.label = L"Find", .automationId = L"btn-find", .tooltip = L"Find (Ctrl+F)", .acceleratorKey = L"Ctrl+F", .toggleable = true,
        .onClick = [this] { if (findVisible_ && !replaceVisible_) { hide_find(); } else { show_find(false); } }});
    replaceButton_ = make_btn({.label = L"Replace", .automationId = L"btn-replace", .tooltip = L"Find and Replace (Ctrl+H)", .acceleratorKey = L"Ctrl+H", .toggleable = true,
        .onClick = [this] { if (findVisible_ && replaceVisible_) { hide_find(); } else { show_find(true); } }});
    toolbar_->add(findButton_);
    toolbar_->add(replaceButton_);
    toolbar_->add(make_spacer());
    zoomOutButton_ = make_btn({.label = L"\u2212", .accessibleName = L"Zoom out", .automationId = L"btn-zoom-out", .tooltip = L"Zoom out (Ctrl+-)", .acceleratorKey = L"Ctrl+-", .minWidth = 28.0f, .onClick = [this] { run_command(VIEW_ZOOM_OUT); }});
    zoomResetButton_ = make_btn({.label = L"100%", .accessibleName = L"Reset zoom", .automationId = L"btn-zoom-reset", .tooltip = L"Reset zoom to 100% (Ctrl+0)", .acceleratorKey = L"Ctrl+0", .minWidth = 48.0f, .onClick = [this] { run_command(VIEW_ZOOM_RESET); }});
    zoomInButton_ = make_btn({.label = L"+", .accessibleName = L"Zoom in", .automationId = L"btn-zoom-in", .tooltip = L"Zoom in (Ctrl++)", .acceleratorKey = L"Ctrl++", .minWidth = 28.0f, .onClick = [this] { run_command(VIEW_ZOOM_IN); }});
    toolbar_->add(zoomOutButton_);
    toolbar_->add(zoomResetButton_);
    toolbar_->add(zoomInButton_);

    // Collapsible Find & Replace bar
    findBar_ = std::make_shared<detail::ChromePanel>(
        composia::ElementLayout{.kind = composia::ElementLayout::Kind::stack, .axis = composia::layout::Axis::vertical,
            .gap = 6.0f, .padding = {10.0f, 6.0f, 10.0f, 6.0f}},
        palette_, false, true);
    findBar_->set_accessibility({.name = L"Find and Replace", .automationId = L"find-bar", .controlType = UIA_GroupControlTypeId});
    const composia::ElementLayout rowLayout{.kind = composia::ElementLayout::Kind::flex, .axis = composia::layout::Axis::horizontal,
        .gap = 6.0f, .crossAlign = composia::layout::Align::center};

    findRow_ = std::make_shared<composia::Element>(rowLayout);
    findRow_->set_preferred_size({0.0f, 28.0f});
    findInput_ = std::make_shared<composia::TextBox>(
        composia::TextBox::Options{.name = L"Find", .multiline = false, .fontFamily = L"Segoe UI", .fontSize = inputFontSize, .padding = 5.0f},
        L"", detail::make_input_painter(textFactory, palette_, L"Find"));
    findInput_->set_preferred_size({0.0f, 28.0f});
    findInput_->set_flex_grow(1.0f);
    findStatus_ = std::make_shared<detail::StatusText>(textFactory, palette_, L"find-status", 26.0f, true);
    matchCaseButton_ = make_btn({.label = L"Aa", .accessibleName = L"Match case", .automationId = L"btn-match-case", .tooltip = L"Match case", .minWidth = 34.0f, .toggleable = true, .onClick = [this] { set_match_case(!matchCase_); }});
    wholeWordButton_ = make_btn({.label = L"Word", .accessibleName = L"Match whole word", .automationId = L"btn-whole-word", .tooltip = L"Match whole word", .minWidth = 46.0f, .toggleable = true, .onClick = [this] { set_whole_word(!wholeWord_); }});
    findRow_->add(findInput_);
    findRow_->add(findStatus_);
    findRow_->add(make_btn({.label = L"Prev", .accessibleName = L"Find previous", .automationId = L"btn-find-prev", .tooltip = L"Find previous (Shift+F3)", .acceleratorKey = L"Shift+F3", .onClick = [this] { find_next(false); }}));
    findRow_->add(make_btn({.label = L"Next", .accessibleName = L"Find next", .automationId = L"btn-find-next", .tooltip = L"Find next (F3)", .acceleratorKey = L"F3", .onClick = [this] { find_next(true); }}));
    findRow_->add(matchCaseButton_);
    findRow_->add(wholeWordButton_);
    findRow_->add(make_btn({.label = L"\u00D7", .accessibleName = L"Close find bar", .automationId = L"btn-find-close", .tooltip = L"Close (Esc)", .acceleratorKey = L"Esc", .minWidth = 28.0f, .onClick = [this] { hide_find(); }}));
    findBar_->add(findRow_);

    replaceRow_ = std::make_shared<composia::Element>(rowLayout);
    replaceRow_->set_preferred_size({0.0f, 28.0f});
    replaceInput_ = std::make_shared<composia::TextBox>(
        composia::TextBox::Options{.name = L"Replace", .multiline = false, .fontFamily = L"Segoe UI", .fontSize = inputFontSize, .padding = 5.0f},
        L"", detail::make_input_painter(textFactory, palette_, L"Replace with"));
    replaceInput_->set_preferred_size({0.0f, 28.0f});
    replaceInput_->set_flex_grow(1.0f);
    replaceRow_->add(replaceInput_);
    replaceRow_->add(make_btn({.label = L"Replace", .automationId = L"btn-replace-one", .tooltip = L"Replace current match", .onClick = [this] { replace_current(); }}));
    replaceRow_->add(make_btn({.label = L"Replace All", .automationId = L"btn-replace-all", .tooltip = L"Replace all matches", .onClick = [this] { replace_all(); }}));

    // Document editor
    field_ = std::make_shared<composia::TextBox>(
        composia::TextBox::Options{.name = L"Document", .multiline = true, .fontFamily = L"Consolas", .fontSize = baseFontSize, .padding = 16.0f},
        L"",
        [palette = palette_](composia::ScopedSurfaceDraw& draw, composia::TextBox& box) {
            const auto b = box.bounds();
            auto* dc = draw.context().get();
            dc->FillRectangle({0.0f, 0.0f, b.width, b.height}, draw.solid_brush(palette->editorBg));
            if (!box.focused()) {
                if (const auto sel = box.selection(); sel.end > sel.start) {
                    auto* fill = draw.solid_brush(palette->accent, palette->highContrast ? 0.35f : 0.25f);
                    auto* outline = palette->highContrast ? draw.solid_brush(palette->accent) : nullptr;
                    for (const auto& r : box.selection_rectangles()) {
                        const D2D1_ROUNDED_RECT pill{{r.x, r.y, r.x + r.width, r.y + r.height}, 2.0f, 2.0f};
                        dc->FillRoundedRectangle(pill, fill);
                        if (outline) { dc->DrawRoundedRectangle(pill, outline, 1.5f); }
                    }
                }
            }
            box.draw_text(draw);
            box.draw_caret(draw);
        });
    field_->set_preferred_size({0.0f, 0.0f});
    field_->set_flex_grow(1.0f);

    // Status bar
    statusBar_ = std::make_shared<detail::ChromePanel>(
        composia::ElementLayout{.kind = composia::ElementLayout::Kind::flex, .axis = composia::layout::Axis::horizontal,
            .gap = 16.0f, .padding = {12.0f, 0.0f, 12.0f, 0.0f}, .crossAlign = composia::layout::Align::center},
        palette_, true, false);
    statusBar_->set_preferred_size({0.0f, 28.0f});
    statusBar_->set_accessibility({.name = L"Status bar", .automationId = L"status-bar", .controlType = UIA_StatusBarControlTypeId});
    caretLabel_ = std::make_shared<detail::StatusText>(textFactory, palette_, L"status-caret");
    statsLabel_ = std::make_shared<detail::StatusText>(textFactory, palette_, L"status-stats");
    metaLabel_ = std::make_shared<detail::StatusText>(textFactory, palette_, L"status-meta");
    statusBar_->add(caretLabel_);
    statusBar_->add(make_spacer());
    statusBar_->add(statsLabel_);
    statusBar_->add(metaLabel_);

    root_->add(toolbar_);
    root_->add(field_);
    root_->add(statusBar_);

    change_ = field_->on_text_changed([this] {
        if (!hwnd()) { return; }
        refresh_caret_and_actions();
        if (charCount_ <= wordCountLimit) {
            statsTimer_.start(wordCountDelay);
        } else {
            statsTimer_.stop();
            if (wordCount_.has_value()) { wordCount_.reset(); update_stats_status(); }
        }
    });
    findChange_ = findInput_->on_text_changed([this] { findInput_->invalidate(); set_find_status({}); });
    replaceChange_ = replaceInput_->on_text_changed([this] { replaceInput_->invalidate(); });
    keyPreview_ = on_key_preview([this](const composia::KeyEvent& e) { return on_key_shortcut(e); });
    destroy_ = on_destroy([this] {
        statsTimer_.stop();
        recentMenu_ = nullptr;
    });

    apply_appearance();
    update_meta_status();
    update_stats_status();
    focus_element(*field_);
}

void Editor::on_appearance_changed() { apply_appearance(); }
void Editor::on_resize() {
    arranged_ = false;
    ElementWindow::on_resize();
}

void Editor::on_paint() {
    ElementWindow::on_paint();
    // TextBox activates Rich Edit with the new client rectangle when painted.
    if (!arranged_ && hwnd() && !IsIconic(hwnd())) {
        arranged_ = true;
        refresh_caret_and_actions();
    }
}

void Editor::apply_appearance() {
    const auto& look = application().appearance();
    set_dark_title_bar(look.dark);
    set_dark_tooltips(look.dark);
    *palette_ = detail::make_palette(look);
    elements().set_background(palette_->chromeBg);
    update_editor_style();
    const auto style_input = [&](composia::TextBox& box) {
        auto s = box.options();
        s.foreground = to_colorref(palette_->text);
        s.background = to_colorref(palette_->editorBg);
        s.selectionColor = to_colorref(palette_->selectionBg);
        s.selectedTextColor = to_colorref(palette_->selectionText);
        box.set_style(s);
        box.set_preferred_size({0.0f, 28.0f});
    };
    style_input(*findInput_);
    style_input(*replaceInput_);
    root_->invalidate();
}

void Editor::update_editor_style() {
    auto s = field_->options();
    s.fontSize = baseFontSize * static_cast<float>(zoomPercent_) / 100.0f;
    s.foreground = to_colorref(palette_->text);
    s.background = to_colorref(palette_->editorBg);
    s.selectionColor = to_colorref(palette_->selectionBg);
    s.selectedTextColor = to_colorref(palette_->selectionText);
    field_->set_style(s);
    field_->set_preferred_size({0.0f, 0.0f});
}

void Editor::update_title() {
    const auto filename = path_.empty() ? std::wstring(L"Untitled") : path_.filename().wstring();
    SetWindowTextW(hwnd(), ((dirty_ ? L"* " : L"") + filename + L" - Composia Editor").c_str());
}

void Editor::update_meta_status() {
    metaLabel_->set_text(std::wstring(bom_ ? L"UTF-8 BOM" : L"UTF-8") + L" \u00B7 " + std::wstring(newline_label(newline_)));
}

void Editor::update_stats_status() {
    std::wstring text = plural(lineCount_, L"line", L"lines");
    if (wordCount_) { text += L" \u00B7 " + plural(*wordCount_, L"word", L"words"); }
    text += L" \u00B7 " + plural(charCount_, L"char", L"chars");
    statsLabel_->set_text(std::move(text));
}

void Editor::refresh_word_count() {
    statsTimer_.stop();
    if (!hwnd() || !field_) { return; }
    charCount_ = text_length(*field_);
    if (charCount_ > wordCountLimit) { wordCount_.reset(); }
    else { wordCount_ = count_stats(field_->text()).words; }
    update_stats_status();
}

void Editor::refresh_caret_and_actions() {
    if (!arranged_ || !hwnd()) { return; }
    if (dirty_ != field_->modified()) { dirty_ = field_->modified(); update_title(); }
    const auto sel = field_->selection();
    const long lineIndex = std::max(0L, static_cast<long>(field_->send(EM_EXLINEFROMCHAR, 0, sel.end)));
    const long lineStart = static_cast<long>(field_->send(EM_LINEINDEX, static_cast<WPARAM>(lineIndex), 0));
    const CaretLocation nextCaret{lineIndex + 1, (lineStart >= 0 && sel.end >= lineStart) ? (sel.end - lineStart + 1) : 1,
        std::max(0L, sel.end - sel.start)};
    const auto nextLines = static_cast<std::size_t>(std::max<LRESULT>(1, field_->send(EM_GETLINECOUNT, 0, 0)));
    const auto nextChars = text_length(*field_);

    if (nextCaret.line != caret_.line || nextCaret.column != caret_.column || nextCaret.selected != caret_.selected || caretLabel_->empty()) {
        caret_ = nextCaret;
        std::wstring text = L"Ln " + std::to_wstring(caret_.line) + L", Col " + std::to_wstring(caret_.column);
        if (caret_.selected > 0) { text += L" (" + std::to_wstring(caret_.selected) + L" selected)"; }
        caretLabel_->set_text(std::move(text));
    }
    if (nextLines != lineCount_ || nextChars != charCount_) {
        lineCount_ = nextLines;
        charCount_ = nextChars;
        if (charCount_ == 0) { wordCount_ = 0; }
        else if (charCount_ > wordCountLimit) { wordCount_.reset(); }
        update_stats_status();
    }
    undoButton_->set_enabled(field_->can_undo());
    redoButton_->set_enabled(field_->can_redo());
    zoomOutButton_->set_enabled(zoomPercent_ > minZoom);
    zoomInButton_->set_enabled(zoomPercent_ < maxZoom);
}

void Editor::set_find_status(std::wstring text) { findStatus_->set_text(std::move(text)); }

void Editor::sync_find_toggles() {
    findButton_->set_checked(findVisible_ && !replaceVisible_);
    replaceButton_->set_checked(findVisible_ && replaceVisible_);
    matchCaseButton_->set_checked(matchCase_);
    wholeWordButton_->set_checked(wholeWord_);
}

void Editor::set_zoom(int percent) {
    percent = std::clamp(percent, minZoom, maxZoom);
    if (percent == zoomPercent_) { return; }
    zoomPercent_ = percent;
    update_editor_style();
    zoomResetButton_->set_label(std::to_wstring(zoomPercent_) + L"%");
    refresh_caret_and_actions();
}

void Editor::show_find(bool withReplace) {
    if (const auto sel = field_->selection(); sel.end > sel.start && sel.end - sel.start <= 200) {
        std::wstring selected(static_cast<std::size_t>(sel.end - sel.start + 1), L'\0');
        const auto copied = static_cast<std::size_t>(std::max<LRESULT>(0, field_->send(EM_GETSELTEXT, 0, reinterpret_cast<LPARAM>(selected.data()))));
        selected.resize(std::min(copied, selected.size() - 1));
        if (!selected.empty() && selected.find_first_of(L"\r\n") == std::wstring::npos) { findInput_->set_text(selected); }
    }
    if (!findVisible_) { findVisible_ = true; root_->insert(1, findBar_); }
    if (withReplace && !replaceVisible_) { replaceVisible_ = true; findBar_->add(replaceRow_); }
    else if (!withReplace && replaceVisible_) {
        if (replaceInput_->focused()) { focus_element(*findInput_); }
        replaceVisible_ = false;
        findBar_->remove(*replaceRow_);
    }
    sync_find_toggles();
    set_find_status({});
    auto& target = (withReplace && text_length(*findInput_) > 0) ? *replaceInput_ : *findInput_;
    focus_element(target);
    target.select(0, -1);
}

void Editor::hide_find() {
    if (!findVisible_) { return; }
    findVisible_ = false;
    focus_element(*field_);
    if (replaceVisible_) { replaceVisible_ = false; findBar_->remove(*replaceRow_); }
    root_->remove(*findBar_);
    set_find_status({});
    sync_find_toggles();
}

void Editor::set_match_case(bool enabled) {
    if (matchCase_ == enabled) { return; }
    matchCase_ = enabled;
    sync_find_toggles();
    set_find_status({});
}

void Editor::set_whole_word(bool enabled) {
    if (wholeWord_ == enabled) { return; }
    wholeWord_ = enabled;
    sync_find_toggles();
    set_find_status({});
}

bool Editor::find_next(bool forward) {
    const auto query = findInput_->text();
    if (query.empty()) { set_find_status({}); return false; }
    const auto sel = field_->selection();
    const WPARAM flags = static_cast<WPARAM>((forward ? FR_DOWN : 0) | (matchCase_ ? FR_MATCHCASE : 0) | (wholeWord_ ? FR_WHOLEWORD : 0));
    FINDTEXTEXW ft{};
    ft.lpstrText = query.c_str();
    bool wrapped{};
    LRESULT found = -1;

    if (forward) {
        ft.chrg = {sel.end, -1};
        found = field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&ft));
        if (found < 0 && sel.end > 0) {
            ft.chrg = {0, -1};
            found = field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&ft));
            wrapped = found >= 0;
        }
    } else if (const auto docLen = static_cast<long>(std::min<std::size_t>(
                   static_cast<std::size_t>(std::numeric_limits<long>::max()), text_length(*field_))); docLen > 0) {
        if (sel.start > 0) {
            ft.chrg = {sel.start, 0};
            found = field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&ft));
        }
        if (found < 0) {
            ft.chrg = {docLen, 0};
            found = field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&ft));
            wrapped = found >= 0 && sel.start < docLen;
        }
    }
    if (found < 0) { set_find_status(L"No matches"); return false; }
    field_->select(ft.chrgText.cpMin, ft.chrgText.cpMax);
    refresh_caret_and_actions();
    set_find_status(wrapped ? (forward ? L"Wrapped to top" : L"Wrapped to bottom") : L"");
    return true;
}

bool Editor::replace_current() {
    const auto query = findInput_->text();
    if (query.empty()) { set_find_status({}); return false; }
    const auto sel = field_->selection();
    bool matchesSelection{};
    if (sel.end > sel.start) {
        FINDTEXTEXW check{{sel.start, sel.end}, query.c_str(), {}};
        const WPARAM flags = static_cast<WPARAM>(FR_DOWN | (matchCase_ ? FR_MATCHCASE : 0) | (wholeWord_ ? FR_WHOLEWORD : 0));
        matchesSelection = field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&check)) == sel.start &&
                           check.chrgText.cpMax == sel.end;
    }
    if (!matchesSelection) { return find_next(true); }
    field_->replace_selection(replaceInput_->text());
    refresh_caret_and_actions();
    if (!find_next(true)) { set_find_status(L"Replaced"); }
    return true;
}

std::size_t Editor::replace_all() {
    const auto query = findInput_->text();
    if (query.empty()) { set_find_status({}); return 0; }
    const WPARAM flags = static_cast<WPARAM>(FR_DOWN | (matchCase_ ? FR_MATCHCASE : 0) | (wholeWord_ ? FR_WHOLEWORD : 0));
    // Keep the source positions valid until the single undoable replacement.
    const auto current = field_->text(), replacement = replaceInput_->text();
    std::wstring rebuilt;
    rebuilt.reserve(current.size());
    std::size_t count{};
    long pos{};
    for (;;) {
        FINDTEXTEXW ft{{pos, -1}, query.c_str(), {}};
        if (field_->send(EM_FINDTEXTEXW, flags, reinterpret_cast<LPARAM>(&ft)) < 0 || ft.chrgText.cpMax <= ft.chrgText.cpMin) { break; }
        if (ft.chrgText.cpMin < pos || static_cast<std::size_t>(ft.chrgText.cpMax) > current.size()) { break; }
        if (rebuilt.size() + (ft.chrgText.cpMin - pos) + replacement.size() > documentLimit) {
            set_find_status(L"Result too large");
            return 0;
        }
        rebuilt.append(current, pos, ft.chrgText.cpMin - pos);
        rebuilt.append(replacement);
        ++count;
        pos = ft.chrgText.cpMax;
    }
    if (!count) { set_find_status(L"No matches"); return 0; }
    const auto caretPos = static_cast<long>(rebuilt.size());
    rebuilt.append(current, pos);
    if (rebuilt.size() > documentLimit) { set_find_status(L"Result too large"); return 0; }
    field_->select(0, -1);
    field_->replace_selection(rebuilt);
    field_->select(caretPos, caretPos);
    refresh_caret_and_actions();
    set_find_status(L"Replaced " + std::to_wstring(count));
    return count;
}

void Editor::replace(const std::filesystem::path& path, Document doc) {
    statsTimer_.stop();
    const auto words = doc.text.size() <= wordCountLimit ? std::optional<std::size_t>{count_stats(doc.text).words} : std::nullopt;
    field_->set_text(doc.text);
    field_->select(0, 0);
    path_ = path;
    newline_ = std::move(doc.newline);
    bom_ = doc.bom;
    dirty_ = false;
    wordCount_ = words;
    update_title();
    update_meta_status();
    refresh_caret_and_actions();
    update_stats_status();
    focus_element(*field_);
}

void Editor::open(const std::filesystem::path& path) {
    replace(path, read_document(path));
    record_recent_file(path);
}

void Editor::record_recent_file(const std::filesystem::path& path) {
    auto normalized = path.lexically_normal();
    if (normalized.empty()) { return; }
    std::erase_if(recentFiles_, [&](const auto& existing) { return _wcsicmp(existing.c_str(), normalized.c_str()) == 0; });
    recentFiles_.insert(recentFiles_.begin(), std::move(normalized));
    if (recentFiles_.size() > maxRecentFiles) { recentFiles_.resize(maxRecentFiles); }
    rebuild_recent_menu();
}

void Editor::rebuild_recent_menu() {
    if (!recentMenu_) { return; }
    while (GetMenuItemCount(recentMenu_) > 0) { DeleteMenu(recentMenu_, 0, MF_BYPOSITION); }
    if (recentFiles_.empty()) {
        AppendMenuW(recentMenu_, MF_STRING | MF_GRAYED, FILE_RECENT_EMPTY, L"(Empty)");
        return;
    }
    for (std::size_t i = 0; i < recentFiles_.size(); ++i) {
        const auto name = recentFiles_[i].filename().empty() ? recentFiles_[i].wstring() : recentFiles_[i].filename().wstring();
        const auto label = L"&" + std::to_wstring(i + 1) + L" " + escape_menu_text(name);
        AppendMenuW(recentMenu_, MF_STRING, static_cast<UINT_PTR>(FILE_RECENT_FIRST + i), label.c_str());
    }
    AppendMenuW(recentMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(recentMenu_, MF_STRING, FILE_RECENT_CLEAR, L"&Clear Recent");
}

std::filesystem::path Editor::choose_file(bool saving) {
    std::vector<wchar_t> buffer(32768);
    if (const auto initial = saving ? path_.wstring() : std::wstring{}; initial.size() < buffer.size()) {
        initial.copy(buffer.data(), initial.size());
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd();
    dialog.lpstrFilter = L"Text documents (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (saving ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (saving ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) { return buffer.data(); }
    if (CommDlgExtendedError()) { throw std::runtime_error("Windows could not open the file dialog."); }
    return {};
}

bool Editor::save(bool choosePath) {
    const auto path = choosePath || path_.empty() ? choose_file(true) : path_;
    if (path.empty()) { return false; }
    write_document(path, field_->text(), newline_, bom_);
    field_->mark_saved();
    path_ = path;
    dirty_ = false;
    record_recent_file(path);
    update_title();
    update_meta_status();
    refresh_caret_and_actions();
    return true;
}

bool Editor::may_discard() {
    if (!field_->modified()) { return true; }
    switch (MessageBoxW(hwnd(), L"Save changes to this document?", L"Composia Editor", MB_YESNOCANCEL | MB_ICONQUESTION)) {
    case IDYES: return save(false);
    case IDNO: return true;
    default: return false;
    }
}

composia::TextBox& Editor::active_text_box() noexcept {
    if (findVisible_ && findInput_->focused()) { return *findInput_; }
    if (replaceVisible_ && replaceInput_->focused()) { return *replaceInput_; }
    return *field_;
}

void Editor::update_menu_state(HMENU menu) {
    if (!menu) { return; }
    const auto set_enabled = [&](UINT id, bool on) { EnableMenuItem(menu, id, MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED)); };
    auto& active = active_text_box();
    const auto sel = active.selection();
    const bool hasSelection = sel.end > sel.start, hasQuery = text_length(*findInput_) > 0;
    set_enabled(EDIT_UNDO, active.can_undo());
    set_enabled(EDIT_REDO, active.can_redo());
    set_enabled(EDIT_CUT, hasSelection);
    set_enabled(EDIT_COPY, hasSelection);
    set_enabled(EDIT_FIND_NEXT, hasQuery);
    set_enabled(EDIT_FIND_PREV, hasQuery);
    set_enabled(VIEW_ZOOM_IN, zoomPercent_ < maxZoom);
    set_enabled(VIEW_ZOOM_OUT, zoomPercent_ > minZoom);
    set_enabled(VIEW_ZOOM_RESET, zoomPercent_ != 100);
}

void Editor::run_command(unsigned id) {
    try { command(id); }
    catch (const std::exception& ex) { MessageBoxA(hwnd(), ex.what(), "Composia Editor", MB_OK | MB_ICONERROR); }
}

void Editor::command(unsigned id) {
    if (id >= static_cast<unsigned>(FILE_RECENT_FIRST) && id <= static_cast<unsigned>(FILE_RECENT_LAST)) {
        if (const auto index = static_cast<std::size_t>(id - FILE_RECENT_FIRST); index < recentFiles_.size()) {
            const auto target = recentFiles_[index];
            if (may_discard()) { open(target); }
        }
        return;
    }
    switch (id) {
    case FILE_NEW: if (may_discard()) { replace({}, {}); } break;
    case FILE_OPEN:
        if (const auto path = choose_file(false); !path.empty() && may_discard()) { open(path); }
        break;
    case FILE_RECENT_CLEAR: recentFiles_.clear(); rebuild_recent_menu(); break;
    case FILE_SAVE: save(false); break;
    case FILE_SAVE_AS: save(true); break;
    case FILE_EXIT: PostMessageW(hwnd(), WM_CLOSE, 0, 0); break;
    case EDIT_UNDO: active_text_box().undo(); refresh_caret_and_actions(); break;
    case EDIT_REDO: active_text_box().redo(); refresh_caret_and_actions(); break;
    case EDIT_CUT: active_text_box().cut(); refresh_caret_and_actions(); break;
    case EDIT_COPY: active_text_box().copy(); break;
    case EDIT_PASTE: active_text_box().paste(); refresh_caret_and_actions(); break;
    case EDIT_SELECT_ALL: active_text_box().select(0, -1); refresh_caret_and_actions(); break;
    case EDIT_FIND: show_find(false); break;
    case EDIT_FIND_NEXT: if (text_length(*findInput_) == 0) { show_find(false); } else { find_next(true); } break;
    case EDIT_FIND_PREV: if (text_length(*findInput_) == 0) { show_find(false); } else { find_next(false); } break;
    case EDIT_REPLACE: show_find(true); break;
    case VIEW_ZOOM_IN: set_zoom(zoomPercent_ + zoomStep); break;
    case VIEW_ZOOM_OUT: set_zoom(zoomPercent_ - zoomStep); break;
    case VIEW_ZOOM_RESET: set_zoom(100); break;
    default: break;
    }
}

bool Editor::on_key_shortcut(const composia::KeyEvent& e) {
    if (!e.down || e.alt) { return false; }
    if (!e.control && e.key != VK_F3 && !(findVisible_ && (e.key == VK_ESCAPE || e.key == VK_RETURN))) { return false; }
    if (active_text_box().composing()) { return false; }
    if (e.control && !e.alt) {
        switch (e.key) {
        case 'N': if (!e.shift) { run_command(FILE_NEW); return true; } break;
        case 'O': if (!e.shift) { run_command(FILE_OPEN); return true; } break;
        case 'S': run_command(e.shift ? FILE_SAVE_AS : FILE_SAVE); return true;
        case 'F': if (!e.shift) { run_command(EDIT_FIND); return true; } break;
        case 'H': if (!e.shift) { run_command(EDIT_REPLACE); return true; } break;
        case VK_OEM_PLUS: case VK_ADD: run_command(VIEW_ZOOM_IN); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: run_command(VIEW_ZOOM_OUT); return true;
        case '0': case VK_NUMPAD0: if (!e.shift) { run_command(VIEW_ZOOM_RESET); return true; } break;
        default: break;
        }
    }
    if (!e.control && !e.alt) {
        if (e.key == VK_F3) { run_command(e.shift ? EDIT_FIND_PREV : EDIT_FIND_NEXT); return true; }
        if (e.key == VK_ESCAPE && !e.shift && findVisible_) { hide_find(); return true; }
        if (e.key == VK_RETURN) {
            if (findVisible_ && findInput_->focused()) { find_next(!e.shift); return true; }
            if (replaceVisible_ && replaceInput_->focused()) { replace_current(); return true; }
        }
    }
    return false;
}

std::optional<LRESULT> Editor::on_message(UINT msg, WPARAM w, LPARAM l) {
    try {
        if (msg == WM_GETMINMAXINFO) {
            auto* info = reinterpret_cast<MINMAXINFO*>(l);
            const int windowDpi = static_cast<int>(hwnd() ? dpi() : GetDpiForSystem());
            info->ptMinTrackSize = {MulDiv(540, windowDpi, 96), MulDiv(360, windowDpi, 96)};
            return 0;
        }
        if (msg == WM_INITMENUPOPUP) { update_menu_state(reinterpret_cast<HMENU>(w)); return std::nullopt; }
        if (msg == WM_CLOSE && !may_discard()) { return 0; }
        if (msg == WM_COMMAND && !l) { command(LOWORD(w)); return 0; }
        if (msg == WM_MOUSEWHEEL && (LOWORD(w) & MK_CONTROL) != 0) {
            if (const short delta = GET_WHEEL_DELTA_WPARAM(w); delta != 0) {
                set_zoom(zoomPercent_ + (delta > 0 ? zoomStep : -zoomStep));
                return 0;
            }
        }
        if (msg == WM_CHAR && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 && !active_text_box().composing()) {
            switch (w) {
            case 14: if (GetKeyState(VK_SHIFT) >= 0) { command(FILE_NEW); } return 0;
            case 15: if (GetKeyState(VK_SHIFT) >= 0) { command(FILE_OPEN); } return 0;
            case 19: command(GetKeyState(VK_SHIFT) < 0 ? FILE_SAVE_AS : FILE_SAVE); return 0;
            default: break;
            }
        }
    } catch (const std::exception& ex) {
        MessageBoxA(hwnd(), ex.what(), "Composia Editor", MB_OK | MB_ICONERROR);
        return 0;
    }

    auto result = ElementWindow::on_message(msg, w, l);
    switch (msg) {
    case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: case WM_UNICHAR:
    case WM_IME_CHAR: case WM_IME_ENDCOMPOSITION:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_PASTE: case WM_CUT: case WM_UNDO:
        refresh_caret_and_actions();
        break;
    case WM_MOUSEMOVE:
        if ((w & MK_LBUTTON) != 0) { refresh_caret_and_actions(); }
        break;
    default: break;
    }
    return result;
}
}
