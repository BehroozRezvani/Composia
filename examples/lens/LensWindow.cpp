#include "LensWindow.hpp"

#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextLayout.hpp>
#include <shobjidl_core.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>

namespace lens {
namespace {

using namespace composia;
namespace ui = composia::controls;

constexpr int initialWidthDip = 1140;
constexpr int initialHeightDip = 720;
constexpr int minWidthDip = 920;
constexpr UINT frameReady = WM_APP + 210, sourceClosed = WM_APP + 211, pickerDone = WM_APP + 212;
constexpr int minHeightDip = 540;
constexpr float viewportCornerRadius = 10.0f;

std::wstring format_zoom(float zoom) {
    if (zoom < 2.0f && std::abs(zoom - std::round(zoom)) > 0.05f) {
        return std::format(L"{:.1f}×", zoom);
    }
    return std::format(L"{}×", static_cast<int>(std::lround(zoom)));
}

void draw_text(ScopedSurfaceDraw& draw, std::wstring_view text, D2D1_RECT_F rect, float fontSize,
               std::uint32_t rgb, DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
               DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
               DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
               std::wstring_view family = L"Segoe UI", bool wrap = false, float alpha = 1.0f) {
    const float width = std::max(1.0f, rect.right - rect.left);
    const float height = std::max(1.0f, rect.bottom - rect.top);
    TextLayout layout{draw.text_factory().get(), text, fontSize, weight, family};
    layout.resize(width, height);
    THROW_IF_FAILED(layout.layout()->SetTextAlignment(hAlign));
    THROW_IF_FAILED(layout.layout()->SetParagraphAlignment(vAlign));
    if (!wrap) {
        THROW_IF_FAILED(layout.layout()->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        wil::com_ptr<IDWriteInlineObject> ellipsis;
        THROW_IF_FAILED(draw.text_factory()->CreateEllipsisTrimmingSign(layout.format().get(), ellipsis.put()));
        THROW_IF_FAILED(layout.layout()->SetTrimming(&trimming, ellipsis.get()));
    }
    auto* brush = draw.solid_brush(rgb, alpha);
    draw.context()->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
    draw.context()->DrawTextLayout({rect.left, rect.top}, layout.layout().get(), brush);
    draw.context()->PopAxisAlignedClip();
}

void draw_focus_ring(ScopedSurfaceDraw& draw, D2D1_ROUNDED_RECT rect, const ui::StyleTokens& tokens) {
    D2D1_ROUNDED_RECT outer{
        {rect.rect.left - 1.5f, rect.rect.top - 1.5f, rect.rect.right + 1.5f, rect.rect.bottom + 1.5f},
        rect.radiusX + 1.5f,
        rect.radiusY + 1.5f,
    };
    draw.context()->DrawRoundedRectangle(outer, draw.solid_brush(tokens.focus), 1.5f);
}

} // namespace

LensTheme LensTheme::from(const Appearance& appearance) noexcept {
    LensTheme theme{};
    theme.controls = ui::StyleTokens::from(appearance);
    theme.controls.radius = 6.0f;
    theme.controls.padding = 8.0f;
    theme.textScale = std::clamp(appearance.textScale, 1.0f, 1.5f);
    theme.dark = appearance.dark;
    theme.highContrast = appearance.highContrast;

    if (appearance.highContrast) {
        const auto& c = appearance.colors;
        theme.windowBg = c.window;
        theme.surfaceBg = c.window;
        theme.cardBg = c.buttonFace;
        theme.border = c.windowText;
        theme.subtleBorder = c.windowText;
        theme.text = c.windowText;
        theme.mutedText = c.grayText;
        theme.liveBadge = c.highlight;
        theme.frozenBadge = c.highlight;
        theme.compareBadge = c.highlight;
        return theme;
    }

    if (appearance.dark) {
        theme.windowBg = 0x10141A;
        theme.surfaceBg = 0x171C24;
        theme.cardBg = 0x1E2530;
        theme.border = 0x2F3947;
        theme.subtleBorder = 0x252D39;
        theme.text = 0xEEF3F8;
        theme.mutedText = 0x93A3B8;
        theme.liveBadge = 0x22C55E;
        theme.frozenBadge = 0xF59E0B;
        theme.compareBadge = 0x38BDF8;
        theme.controls.background = 0x222935;
        theme.controls.hover = 0x2B3444;
        theme.controls.pressed = 0x1B212B;
        theme.controls.border = 0x394556;
        theme.controls.disabled = 0x5E6B7E;
    } else {
        theme.windowBg = 0xF1F4F8;
        theme.surfaceBg = 0xFFFFFF;
        theme.cardBg = 0xF6F8FB;
        theme.border = 0xD2DBE5;
        theme.subtleBorder = 0xE2E8F0;
        theme.text = 0x161B22;
        theme.mutedText = 0x576577;
        theme.liveBadge = 0x16A34A;
        theme.frozenBadge = 0xD97706;
        theme.compareBadge = 0x0284C7;
        theme.controls.background = 0xF4F6F9;
        theme.controls.hover = 0xE8EEF5;
        theme.controls.pressed = 0xDCE4EE;
        theme.controls.border = 0xC6D1DE;
        theme.controls.disabled = 0x94A3B8;
    }
    return theme;
}

class LensWindow::SurfacePanel final : public Element {
public:
    SurfacePanel(const LensTheme& theme, ElementLayout layout, bool bottomBorder, bool leftBorder)
        : Element(layout), theme_(theme), bottomBorder_(bottomBorder), leftBorder_(leftBorder) {}

protected:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        dc->FillRectangle({0.0f, 0.0f, b.width, b.height}, draw.solid_brush(theme_.surfaceBg));
        if (bottomBorder_) {
            dc->FillRectangle({0.0f, std::max(0.0f, b.height - 1.0f), b.width, b.height},
                              draw.solid_brush(theme_.subtleBorder));
        }
        if (leftBorder_) {
            dc->FillRectangle({0.0f, 0.0f, 1.0f, b.height}, draw.solid_brush(theme_.subtleBorder));
        }
    }

private:
    const LensTheme& theme_;
    bool bottomBorder_{};
    bool leftBorder_{};
};

class LensWindow::LabelElement final : public Element {
public:
    LabelElement(const LensTheme& theme, std::wstring text, float baseFontSize,
                 DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
                 DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                 bool muted = false)
        : theme_(theme), text_(std::move(text)), fontSize_(baseFontSize), weight_(weight), align_(align), muted_(muted) {}

    void set_text(std::wstring text) {
        if (text_ == text) {
            return;
        }
        text_ = std::move(text);
        invalidate();
    }

protected:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        draw_text(draw, text_, {0.0f, 0.0f, b.width, b.height}, fontSize_ * theme_.textScale,
                  muted_ ? theme_.mutedText : theme_.text, weight_, align_);
    }

private:
    const LensTheme& theme_;
    std::wstring text_;
    float fontSize_;
    DWRITE_FONT_WEIGHT weight_;
    DWRITE_TEXT_ALIGNMENT align_;
    bool muted_;
};

class LensWindow::LaunchOverlay final : public Element {
public:
    LaunchOverlay(const LensTheme& theme, bool captureSupported, std::shared_ptr<ui::Button> chooseButton)
        : Element({ElementLayout::Kind::stack, layout::Axis::vertical, 0.0f, 1, std::nullopt,
                   layout::Insets::all(24.0f), layout::Align::center, layout::Align::center}),
          theme_(theme),
          captureSupported_(captureSupported) {
        auto spacerTop = std::make_shared<Element>();
        spacerTop->set_preferred_size({1.0f, 152.0f});
        add(spacerTop);
        add(std::move(chooseButton));
        auto spacerBottom = std::make_shared<Element>();
        spacerBottom->set_preferred_size({1.0f, 76.0f});
        add(spacerBottom);
    }

protected:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();

        const float cardW = std::min(480.0f, std::max(280.0f, b.width - 40.0f));
        const float cardH = std::min(336.0f, std::max(240.0f, b.height - 28.0f));
        const float left = (b.width - cardW) * 0.5f;
        const float top = (b.height - cardH) * 0.5f;

        // Subtle technical dot grid behind the launch card.
        if (!theme_.highContrast) {
            auto* dotBrush = draw.solid_brush(theme_.border, 0.35f);
            for (float y = 20.0f; y < b.height - 16.0f; y += 24.0f) {
                for (float x = 20.0f; x < b.width - 16.0f; x += 24.0f) {
                    dc->FillRectangle({x, y, x + 1.5f, y + 1.5f}, dotBrush);
                }
            }
        }

        const D2D1_ROUNDED_RECT card{{left, top, left + cardW, top + cardH}, 12.0f, 12.0f};
        dc->FillRoundedRectangle(card, draw.solid_brush(theme_.surfaceBg));
        dc->DrawRoundedRectangle(card, draw.solid_brush(theme_.border), 1.0f);

        // Reticle emblem
        const float cx = b.width * 0.5f;
        const float cy = top + 40.0f;
        auto* accentBrush = draw.solid_brush(theme_.controls.accent);
        dc->DrawEllipse({{cx, cy}, 16.0f, 16.0f}, accentBrush, 2.0f);
        dc->DrawLine({cx - 22.0f, cy}, {cx - 9.0f, cy}, accentBrush, 2.0f);
        dc->DrawLine({cx + 9.0f, cy}, {cx + 22.0f, cy}, accentBrush, 2.0f);
        dc->DrawLine({cx, cy - 22.0f}, {cx, cy - 9.0f}, accentBrush, 2.0f);
        dc->DrawLine({cx, cy + 9.0f}, {cx, cy + 22.0f}, accentBrush, 2.0f);
        dc->FillRectangle({cx - 3.0f, cy - 3.0f, cx + 3.0f, cy + 3.0f}, accentBrush);

        draw_text(draw, L"Composia Lens",
                  {left + 24.0f, top + 68.0f, left + cardW - 24.0f, top + 98.0f},
                  20.0f * theme_.textScale, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                  DWRITE_TEXT_ALIGNMENT_CENTER);

        const std::wstring_view subtitle = captureSupported_
            ? L"Live GPU screen magnifier, pixel inspector, and color picker.\nNothing is captured until you choose a window or monitor."
            : L"Windows Graphics Capture is not supported on this system.\nSelect a Windows 10/11 desktop session with capture support.";

        draw_text(draw, subtitle,
                  {left + 28.0f, top + 104.0f, left + cardW - 28.0f, top + 162.0f},
                  12.5f * theme_.textScale, theme_.mutedText, DWRITE_FONT_WEIGHT_NORMAL,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, L"Segoe UI", true);

        const std::wstring_view hints =
            L"Drag to pan  ·  Wheel / +/- to zoom  ·  Arrows step 1px\n"
            L"Space freeze  ·  A / B / V split-compare  ·  C copy HEX";
        draw_text(draw, hints,
                  {left + 20.0f, top + cardH - 64.0f, left + cardW - 20.0f, top + cardH - 16.0f},
                  11.5f * theme_.textScale, theme_.mutedText, DWRITE_FONT_WEIGHT_NORMAL,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Segoe UI", true);
    }

private:
    const LensTheme& theme_;
    bool captureSupported_{};
};

class LensWindow::ViewportElement final : public Element {
public:
    struct Callbacks {
        std::function<void()> onLayoutChanged;
        std::function<void()> onViewChanged;
        std::function<void()> onHoverChanged;
        std::function<void(ColorFormat)> onCopyColor;
        std::function<void()> onSaveSwatch;
        std::function<void()> onToggleFreeze;
    };

    static constexpr float framePadding = 2.0f;

    ViewportElement(const LensTheme& theme, LensModel& model, Callbacks callbacks)
        : Element({ElementLayout::Kind::overlay, layout::Axis::vertical, 0.0f, 1, std::nullopt, layout::Insets::all(framePadding)}),
          theme_(theme),
          model_(model),
          callbacks_(std::move(callbacks)) {
        set_focusable(true);
        set_preferred_size({0.0f, 0.0f});
        set_flex_grow(1.0f);
        observe_layout(true);
        set_accessibility({
            .name = L"Magnifier viewport",
            .automationId = L"LensViewport",
            .helpText = L"Drag to pan, click to inspect a pixel, scroll or press plus and minus to zoom, use arrow keys to step pixels.",
            .controlType = UIA_PaneControlTypeId,
            .value = ElementAccessibility::Value{L"No source selected"},
        });
    }

    void sync_accessible_value() {
        if (model_.mode() == ViewMode::empty) {
            set_accessible_value(L"No source selected");
            return;
        }
        const auto px = model_.inspected_pixel();
        const std::wstring colorText = model_.primary_color() ? format_hex(*model_.primary_color()) : L"none";
        set_accessible_value(std::format(L"{}, pixel ({}, {}), {}, {}",
                                         model_.active_source_label(), px.x, px.y, colorText, format_zoom(model_.zoom())));
    }

protected:
    void on_layout_updated() override {
        if (callbacks_.onLayoutChanged) {
            callbacks_.onLayoutChanged();
        }
    }

    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT box{{0.5f, 0.5f, std::max(1.0f, b.width - 0.5f), std::max(1.0f, b.height - 0.5f)},
                                    viewportCornerRadius, viewportCornerRadius};
        dc->FillRoundedRectangle(box, draw.solid_brush(theme_.cardBg));
        dc->DrawRoundedRectangle(box, draw.solid_brush(focus_visible() ? theme_.controls.accent : theme_.border),
                                 focus_visible() ? 2.0f : 1.0f);
    }

    [[nodiscard]] std::optional<Cursor> cursor_at(layout::Point local) const override {
        if (model_.mode() == ViewMode::empty) {
            return Cursor::arrow;
        }
        const FloatSize inner{std::max(0.0f, bounds().width - framePadding * 2.0f),
                              std::max(0.0f, bounds().height - framePadding * 2.0f)};
        const FloatPoint innerPt{local.x - framePadding, local.y - framePadding};
        if (draggingSplit_ || model_.hit_split_handle(innerPt, inner)) {
            return Cursor::resize_horizontal;
        }
        if (draggingPan_) {
            return Cursor::resize_all;
        }
        return Cursor::crosshair;
    }

    void on_hover_changed(bool inside) override {
        if (!inside && model_.hover_pixel().has_value()) {
            model_.set_hover_pixel(std::nullopt);
            if (callbacks_.onHoverChanged) {
                callbacks_.onHoverChanged();
            }
        }
    }

    void on_capture_lost() noexcept override {
        pointerPressed_ = false;
        draggingPan_ = false;
        draggingSplit_ = false;
    }

    void on_focus_changed(bool) override {
        invalidate();
    }

    bool on_pointer(const PointerEvent& e) override {
        if (model_.mode() == ViewMode::empty) {
            return false;
        }
        const FloatSize vp{std::max(0.0f, bounds().width - framePadding * 2.0f),
                           std::max(0.0f, bounds().height - framePadding * 2.0f)};
        const FloatPoint pt{e.position.x - framePadding, e.position.y - framePadding};

        switch (e.kind) {
        case PointerEvent::Kind::down:
            if (e.button == PointerEvent::Button::left) {
                request_focus();
                if (model_.hit_split_handle(pt, vp)) {
                    draggingSplit_ = capture_pointer();
                    return true;
                }
                pointerPressed_ = capture_pointer();
                draggingPan_ = false;
                pressOrigin_ = pt;
                lastDrag_ = pt;
                return true;
            }
            if (e.button == PointerEvent::Button::right) {
                request_focus();
                return true;
            }
            return false;

        case PointerEvent::Kind::move:
            if (draggingSplit_) {
                if (vp.width > 1.0f) {
                    model_.set_split_ratio(pt.x / vp.width);
                    if (callbacks_.onViewChanged) {
                        callbacks_.onViewChanged();
                    }
                }
                return true;
            }
            if (pointerPressed_) {
                const float dx = pt.x - lastDrag_.x;
                const float dy = pt.y - lastDrag_.y;
                if (!draggingPan_) {
                    const float totalDist = std::hypot(pt.x - pressOrigin_.x, pt.y - pressOrigin_.y);
                    if (totalDist >= 3.0f) {
                        draggingPan_ = true;
                        model_.set_hover_pixel(std::nullopt);
                    }
                }
                if (draggingPan_) {
                    model_.pan_by_dips(dx, dy);
                    lastDrag_ = pt;
                    if (callbacks_.onViewChanged) {
                        callbacks_.onViewChanged();
                    }
                }
                return true;
            }
            {
                const auto hovered = model_.hit_pixel(pt, vp);
                if (hovered != model_.hover_pixel()) {
                    model_.set_hover_pixel(hovered);
                    if (callbacks_.onHoverChanged) {
                        callbacks_.onHoverChanged();
                    }
                }
            }
            return true;

        case PointerEvent::Kind::up:
            if (e.button == PointerEvent::Button::left && (draggingSplit_ || pointerPressed_)) {
                const bool wasClick = pointerPressed_ && !draggingPan_ && !draggingSplit_;
                draggingSplit_ = false;
                pointerPressed_ = false;
                draggingPan_ = false;
                release_pointer();
                if (wasClick) {
                    if (const auto hit = model_.hit_pixel(pt, vp)) {
                        model_.center_on_pixel(*hit);
                        if (callbacks_.onViewChanged) {
                            callbacks_.onViewChanged();
                        }
                    }
                }
                return true;
            }
            if (e.button == PointerEvent::Button::right) {
                if (callbacks_.onCopyColor) {
                    callbacks_.onCopyColor(ColorFormat::hex);
                }
                return true;
            }
            return false;

        case PointerEvent::Kind::wheel:
            if (e.wheelAxis == layout::Axis::vertical) {
                model_.zoom_by_wheel(e.wheelDelta);
                if (callbacks_.onViewChanged) {
                    callbacks_.onViewChanged();
                }
                return true;
            }
            return false;
        }
        return false;
    }

    bool on_key(const KeyEvent& e) override {
        if (!e.down || model_.mode() == ViewMode::empty) {
            return false;
        }
        const int step = e.shift ? 10 : 1;
        switch (e.key) {
        case VK_LEFT:
            model_.step_pixel(-step, 0);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case VK_RIGHT:
            model_.step_pixel(step, 0);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case VK_UP:
            model_.step_pixel(0, -step);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case VK_DOWN:
            model_.step_pixel(0, step);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case VK_SPACE:
            if (!e.control && !e.alt && callbacks_.onToggleFreeze) {
                callbacks_.onToggleFreeze();
                return true;
            }
            return false;
        case VK_RETURN:
            if (!e.control && !e.alt && callbacks_.onSaveSwatch) {
                callbacks_.onSaveSwatch();
                return true;
            }
            return false;
        case VK_OEM_PLUS:
        case VK_ADD:
            model_.zoom_step(+1);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            model_.zoom_step(-1);
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        case '0':
        case VK_NUMPAD0:
            model_.reset_view();
            if (callbacks_.onViewChanged) { callbacks_.onViewChanged(); }
            return true;
        default:
            break;
        }
        return false;
    }

private:
    const LensTheme& theme_;
    LensModel& model_;
    Callbacks callbacks_;
    bool pointerPressed_{};
    bool draggingPan_{};
    bool draggingSplit_{};
    FloatPoint pressOrigin_{};
    FloatPoint lastDrag_{};
};

class LensWindow::StatusBarElement final : public Element {
public:
    StatusBarElement(const LensTheme& theme, const LensModel& model,
                     const std::wstring& feedback, const std::wstring& notice)
        : theme_(theme), model_(model), feedback_(feedback), notice_(notice) {
        set_preferred_size({0.0f, 28.0f});
    }

protected:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT pillBg{{0.5f, 0.5f, std::max(1.0f, b.width - 0.5f), std::max(1.0f, b.height - 0.5f)}, 6.0f, 6.0f};
        dc->FillRoundedRectangle(pillBg, draw.solid_brush(theme_.surfaceBg));
        dc->DrawRoundedRectangle(pillBg, draw.solid_brush(theme_.subtleBorder), 1.0f);

        std::wstring_view badgeText = L"IDLE";
        std::uint32_t badgeColor = theme_.mutedText;
        switch (model_.mode()) {
        case ViewMode::empty:
            badgeText = L"READY";
            badgeColor = theme_.mutedText;
            break;
        case ViewMode::live:
            badgeText = L"LIVE";
            badgeColor = theme_.liveBadge;
            break;
        case ViewMode::frozen_a:
            badgeText = L"SLOT A";
            badgeColor = theme_.frozenBadge;
            break;
        case ViewMode::frozen_b:
            badgeText = L"SLOT B";
            badgeColor = theme_.frozenBadge;
            break;
        case ViewMode::compare_ab:
            badgeText = L"A / B";
            badgeColor = theme_.compareBadge;
            break;
        }

        const float badgeW = 58.0f;
        const D2D1_ROUNDED_RECT badge{{6.0f, 5.0f, 6.0f + badgeW, b.height - 5.0f}, 4.0f, 4.0f};
        dc->FillRoundedRectangle(badge, draw.solid_brush(badgeColor, theme_.highContrast ? 1.0f : 0.18f));
        draw_text(draw, badgeText, badge.rect, 10.5f * theme_.textScale,
                  theme_.highContrast ? theme_.controls.accentForeground : badgeColor,
                  DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);

        std::wstring leftInfo;
        if (model_.mode() == ViewMode::empty) {
            leftInfo = notice_.empty() ? L"Choose a window or monitor to begin inspecting pixels" : notice_;
        } else {
            const auto size = model_.active_frame_size();
            const auto px = model_.inspected_pixel();
            if (model_.mode() == ViewMode::compare_ab) {
                const int pct = static_cast<int>(std::lround(model_.split_ratio() * 100.0f));
                leftInfo = std::format(L"Compare A / B ({}% / {}%)  ·  ({}, {})  ·  {}",
                                       pct, 100 - pct, px.x, px.y, format_zoom(model_.zoom()));
            } else {
                leftInfo = std::format(L"{} ({}×{})  ·  ({}, {})  ·  {}",
                                       model_.active_source_label(), size.width, size.height,
                                       px.x, px.y, format_zoom(model_.zoom()));
            }
        }

        const std::wstring& rightText = !feedback_.empty() ? feedback_ : (model_.mode() != ViewMode::empty ? notice_ : std::wstring{});
        const float rightW = rightText.empty() ? 0.0f : std::min(240.0f, b.width * 0.42f);

        draw_text(draw, leftInfo, {badgeW + 14.0f, 0.0f, std::max(badgeW + 24.0f, b.width - rightW - 12.0f), b.height},
                  11.5f * theme_.textScale, theme_.text, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);

        if (!rightText.empty()) {
            draw_text(draw, rightText, {b.width - rightW - 10.0f, 0.0f, b.width - 10.0f, b.height},
                      11.5f * theme_.textScale, theme_.controls.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                      DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
    }

private:
    const LensTheme& theme_;
    const LensModel& model_;
    const std::wstring& feedback_;
    const std::wstring& notice_;
};

class LensWindow::SwatchCardElement final : public Element {
public:
    SwatchCardElement(const LensTheme& theme, const LensModel& model) : theme_(theme), model_(model) {
        set_preferred_size({0.0f, 118.0f});
    }

protected:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT card{{0.5f, 0.5f, std::max(1.0f, b.width - 0.5f), std::max(1.0f, b.height - 0.5f)}, 8.0f, 8.0f};
        dc->FillRoundedRectangle(card, draw.solid_brush(theme_.cardBg));
        dc->DrawRoundedRectangle(card, draw.solid_brush(theme_.border), 1.0f);

        const auto primary = model_.primary_color();
        if (!primary) {
            draw_text(draw, L"No pixel sampled", {12.0f, 18.0f, b.width - 12.0f, 44.0f},
                      13.0f * theme_.textScale, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            draw_text(draw, L"Choose a source to inspect live\nHEX, RGB, and HSL values.",
                      {16.0f, 48.0f, b.width - 16.0f, b.height - 12.0f},
                      11.5f * theme_.textScale, theme_.mutedText, DWRITE_FONT_WEIGHT_NORMAL,
                      DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, L"Segoe UI", true);
            return;
        }

        const D2D1_RECT_F swatchRect{10.0f, 10.0f, b.width - 10.0f, 68.0f};
        const auto px = model_.inspected_pixel();

        if (model_.mode() == ViewMode::compare_ab && model_.secondary_color()) {
            const auto secondary = *model_.secondary_color();
            const float midX = (swatchRect.left + swatchRect.right) * 0.5f;
            const D2D1_RECT_F leftRect{swatchRect.left, swatchRect.top, midX - 2.0f, swatchRect.bottom};
            const D2D1_RECT_F rightRect{midX + 2.0f, swatchRect.top, swatchRect.right, swatchRect.bottom};

            dc->FillRoundedRectangle({leftRect, 6.0f, 6.0f}, draw.solid_brush(primary->to_rgb24()));
            dc->DrawRoundedRectangle({leftRect, 6.0f, 6.0f}, draw.solid_brush(theme_.border), 1.0f);
            dc->FillRoundedRectangle({rightRect, 6.0f, 6.0f}, draw.solid_brush(secondary.to_rgb24()));
            dc->DrawRoundedRectangle({rightRect, 6.0f, 6.0f}, draw.solid_brush(theme_.border), 1.0f);

            const std::uint32_t inkA = prefers_dark_ink(*primary) ? 0x111111 : 0xFFFFFF;
            const std::uint32_t inkB = prefers_dark_ink(secondary) ? 0x111111 : 0xFFFFFF;
            draw_text(draw, L"A  " + format_hex(*primary), leftRect, 12.0f * theme_.textScale, inkA,
                      DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
            draw_text(draw, L"B  " + format_hex(secondary), rightRect, 12.0f * theme_.textScale, inkB,
                      DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");

            draw_text(draw, format_delta(*primary, secondary),
                      {12.0f, 73.0f, b.width - 12.0f, 92.0f}, 11.5f * theme_.textScale, theme_.text,
                      DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
            draw_text(draw, std::format(L"Pixel ({}, {})  ·  A vs B", px.x, px.y),
                      {12.0f, 92.0f, b.width - 12.0f, b.height - 6.0f}, 11.0f * theme_.textScale, theme_.mutedText);
            return;
        }

        const D2D1_ROUNDED_RECT swatchRounded{swatchRect, 6.0f, 6.0f};
        dc->FillRoundedRectangle(swatchRounded, draw.solid_brush(primary->to_rgb24()));
        dc->DrawRoundedRectangle(swatchRounded, draw.solid_brush(theme_.border), 1.0f);

        const std::uint32_t ink = prefers_dark_ink(*primary) ? 0x111111 : 0xFFFFFF;
        draw_text(draw, format_hex(*primary), {swatchRect.left + 12.0f, swatchRect.top + 8.0f, swatchRect.right - 12.0f, swatchRect.top + 34.0f},
                  17.0f * theme_.textScale, ink, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING,
                  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
        draw_text(draw, std::format(L"X {}  Y {}", px.x, px.y),
                  {swatchRect.left + 12.0f, swatchRect.top + 34.0f, swatchRect.right - 12.0f, swatchRect.bottom - 6.0f},
                  11.0f * theme_.textScale, ink, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING,
                  DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas", false, 0.85f);

        const double lumaPct = relative_luminance(*primary) * 100.0;
        const double vsWhite = contrast_ratio(*primary, {255, 255, 255, 255});
        const double vsBlack = contrast_ratio(*primary, {0, 0, 0, 255});
        draw_text(draw, std::format(L"Luminance {:.0f}%  ·  vs #FFF {:.1f}:1  ·  vs #000 {:.1f}:1", lumaPct, vsWhite, vsBlack),
                  {10.0f, 74.0f, b.width - 10.0f, 94.0f}, 11.0f * theme_.textScale, theme_.mutedText);
        draw_text(draw, model_.active_source_label(),
                  {10.0f, 93.0f, b.width - 10.0f, b.height - 6.0f}, 11.0f * theme_.textScale, theme_.text);
    }

private:
    const LensTheme& theme_;
    const LensModel& model_;
};

LensWindow::LensWindow(Application& app)
    : LensWindow(app, std::make_shared<ui::StyleScope>(std::nullopt, ElementLayout{ElementLayout::Kind::flex, layout::Axis::vertical})) {}

LensWindow::LensWindow(Application& app, std::shared_ptr<ui::StyleScope> root)
    : ElementWindow(app, L"Composia Lens", initialWidthDip, initialHeightDip, root),
      root_(std::move(root)),
      swapChain_(app, {1, 1}, DXGI_ALPHA_MODE_IGNORE),
      sourceCloseTimer_(app, [this] {
          if (capture_.target_closed()) { stop_capture(L"Captured window or monitor closed"); }
      }),
      feedbackTimer_(app, [this] {
          feedbackText_.clear();
          if (statusBar_) {
              statusBar_->invalidate();
          }
      }),
      captureSupported_(ScreenCapture::supported()) {
    const auto compositor = app.compositor();
    spriteVisual_ = compositor.CreateSpriteVisual();
    spriteVisual_.Brush(swapChain_.brush());
    spriteVisual_.RelativeSizeAdjustment({1.0f, 1.0f});
    spriteVisual_.IsVisible(false);
    viewportClip_ = compositor.CreateRoundedRectangleGeometry();
    viewportClip_.CornerRadius({viewportCornerRadius, viewportCornerRadius});
    spriteVisual_.Clip(compositor.CreateGeometricClip(viewportClip_));

    build_ui();
    apply_theme();
    update_controls();

    connections_.push_back(on_key_preview([this](const KeyEvent& e) { return handle_key_preview(e); }));
    connections_.push_back(on_destroy([this] { cleanup(); }));
}

LensWindow::~LensWindow() {
    cleanup();
}

void LensWindow::cleanup() noexcept {
    if (cleanedUp_) {
        return;
    }
    cleanedUp_ = true;
    feedbackTimer_.stop();
    cancel_picker();
    close_capture();
    liveFrame_.reset();
    frozenA_.reset();
    frozenB_.reset();
    renderer_.reset_device_resources();
    try {
        if (spriteVisual_) {
            spriteVisual_.Brush(nullptr);
            spriteVisual_.Clip(nullptr);
        }
    } catch (...) {
        LOG_CAUGHT_EXCEPTION();
    }
}

void LensWindow::build_ui() {
    auto buttonRenderer = [this](bool primaryStyle, bool compact) {
        return [this, primaryStyle, compact](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
            const auto b = c.bounds();
            auto* dc = draw.context().get();
            const D2D1_ROUNDED_RECT face{{1.0f, 1.0f, std::max(2.0f, b.width - 1.0f), std::max(2.0f, b.height - 1.0f)},
                                         t.radius, t.radius};

            std::uint32_t fill = t.background;
            std::uint32_t textColor = t.foreground;
            std::uint32_t borderColor = t.border;
            if (s.disabled) {
                fill = theme_.cardBg;
                textColor = t.disabled;
                borderColor = theme_.subtleBorder;
            } else if (primaryStyle || s.selected) {
                fill = t.accent;
                textColor = t.accentForeground;
                borderColor = t.accent;
                if (s.pressed && !theme_.highContrast) {
                    dc->FillRoundedRectangle(face, draw.solid_brush(fill, 0.85f));
                } else if (s.hovered && !theme_.highContrast) {
                    dc->FillRoundedRectangle(face, draw.solid_brush(fill, 0.92f));
                } else {
                    dc->FillRoundedRectangle(face, draw.solid_brush(fill));
                }
            } else {
                fill = s.pressed ? t.pressed : (s.hovered ? t.hover : t.background);
                dc->FillRoundedRectangle(face, draw.solid_brush(fill));
            }
            if (s.disabled || (!primaryStyle && !s.selected)) {
                if (s.disabled) {
                    dc->FillRoundedRectangle(face, draw.solid_brush(fill));
                }
                dc->DrawRoundedRectangle(face, draw.solid_brush(borderColor), 1.0f);
            }
            if (s.focusVisible) {
                draw_focus_ring(draw, face, t);
            }
            draw_text(draw, c.name(), {6.0f, 0.0f, std::max(7.0f, b.width - 6.0f), b.height},
                      (compact ? 12.0f : 12.5f) * theme_.textScale, textColor,
                      primaryStyle ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_MEDIUM,
                      DWRITE_TEXT_ALIGNMENT_CENTER);
        };
    };

    auto copyRowRenderer = [this](ColorFormat format, std::wstring tag) {
        return [this, format, tag = std::move(tag)](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
            const auto b = c.bounds();
            auto* dc = draw.context().get();
            const D2D1_ROUNDED_RECT face{{0.5f, 0.5f, std::max(1.5f, b.width - 0.5f), std::max(1.5f, b.height - 0.5f)},
                                         t.radius, t.radius};
            const std::uint32_t fill = s.disabled ? theme_.cardBg : (s.pressed ? t.pressed : (s.hovered ? t.hover : t.background));
            dc->FillRoundedRectangle(face, draw.solid_brush(fill));
            dc->DrawRoundedRectangle(face, draw.solid_brush(s.hovered && !s.disabled ? t.accent : theme_.subtleBorder), 1.0f);
            if (s.focusVisible) {
                draw_focus_ring(draw, face, t);
            }

            draw_text(draw, tag, {10.0f, 0.0f, 44.0f, b.height}, 10.5f * theme_.textScale,
                      s.disabled ? t.disabled : theme_.mutedText, DWRITE_FONT_WEIGHT_SEMI_BOLD);

            const std::wstring value = model_.primary_color() ? format_color(*model_.primary_color(), format) : L"—";
            const float rightReserve = (s.hovered || s.focused) && !s.disabled ? 44.0f : 10.0f;
            draw_text(draw, value, {46.0f, 0.0f, std::max(54.0f, b.width - rightReserve), b.height},
                      12.0f * theme_.textScale, s.disabled ? t.disabled : theme_.text,
                      DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING,
                      DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");

            if ((s.hovered || s.focused) && !s.disabled) {
                draw_text(draw, L"Copy", {b.width - 42.0f, 0.0f, b.width - 8.0f, b.height},
                          11.0f * theme_.textScale, t.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                          DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
        };
    };

    auto slotCardRenderer = [this](bool isSlotA) {
        return [this, isSlotA](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
            const auto b = c.bounds();
            auto* dc = draw.context().get();
            const auto& slot = isSlotA ? model_.slot_a() : model_.slot_b();
            const bool activeView = (isSlotA && model_.mode() == ViewMode::frozen_a) ||
                                    (!isSlotA && model_.mode() == ViewMode::frozen_b) ||
                                    model_.mode() == ViewMode::compare_ab;
            const D2D1_ROUNDED_RECT face{{0.5f, 0.5f, std::max(1.5f, b.width - 0.5f), std::max(1.5f, b.height - 0.5f)},
                                         t.radius, t.radius};
            const std::uint32_t fill = s.disabled ? theme_.cardBg : (s.pressed ? t.pressed : (s.hovered ? t.hover : theme_.cardBg));
            dc->FillRoundedRectangle(face, draw.solid_brush(fill));
            dc->DrawRoundedRectangle(face, draw.solid_brush(activeView ? t.accent : theme_.border), activeView ? 1.5f : 1.0f);
            if (s.focusVisible) {
                draw_focus_ring(draw, face, t);
            }

            const std::wstring title = isSlotA ? L"Slot A" : L"Slot B";
            const std::wstring detail = slot.populated
                ? std::format(L"{}×{}", slot.size.width, slot.size.height)
                : L"Empty";
            draw_text(draw, title, {10.0f, 5.0f, b.width - 10.0f, 23.0f}, 11.5f * theme_.textScale,
                      slot.populated ? theme_.text : theme_.mutedText, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            draw_text(draw, detail, {10.0f, 23.0f, b.width - 10.0f, b.height - 4.0f}, 10.5f * theme_.textScale,
                      slot.populated ? t.accent : theme_.mutedText, DWRITE_FONT_WEIGHT_NORMAL,
                      DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
        };
    };

    chooseCommand_ = std::make_shared<ui::Command>([this] { choose_capture(); });
    stopCommand_ = std::make_shared<ui::Command>([this] { stop_capture(L"Capture stopped"); });

    // Top toolbar
    auto toolbar = std::make_shared<SurfacePanel>(
        theme_,
        ElementLayout{ElementLayout::Kind::flex, layout::Axis::horizontal, 6.0f, 1, std::nullopt,
                      {12.0f, 9.0f, 12.0f, 10.0f}, layout::Align::center},
        true, false);
    toolbar->set_preferred_size({0.0f, 52.0f});

    auto chooseButton = std::make_shared<ui::Button>(L"Choose source…", chooseCommand_);
    chooseButton->set_preferred_size({128.0f, 32.0f});
    chooseButton->set_tooltip(L"Select a window or monitor via the system picker (Ctrl+O)");
    chooseButton->set_renderer(buttonRenderer(true, false));
    toolbar->add(chooseButton);

    auto stopButton = std::make_shared<ui::Button>(L"Stop", stopCommand_);
    stopButton->set_preferred_size({64.0f, 32.0f});
    stopButton->set_tooltip(L"Stop live capture");
    stopButton->set_renderer(buttonRenderer(false, false));
    toolbar->add(stopButton);

    auto sep1 = std::make_shared<Element>();
    sep1->set_preferred_size({6.0f, 1.0f});
    toolbar->add(sep1);

    freezeToggle_ = std::make_shared<ui::Toggle>(L"Freeze", false);
    freezeToggle_->set_preferred_size({74.0f, 32.0f});
    freezeToggle_->set_tooltip(L"Freeze or resume live frame (Space / F)");
    freezeToggle_->set_renderer(buttonRenderer(false, false));
    connections_.push_back(freezeToggle_->on_change([this](bool) {
        if (!syncingControls_) {
            freeze_toggle();
        }
    }));
    toolbar->add(freezeToggle_);

    storeAButton_ = std::make_shared<ui::Button>(L"Store A", [this] { store_slot(true); });
    storeAButton_->set_preferred_size({72.0f, 32.0f});
    storeAButton_->set_tooltip(L"Store current frame in frozen slot A (A)");
    storeAButton_->set_renderer(buttonRenderer(false, false));
    toolbar->add(storeAButton_);

    storeBButton_ = std::make_shared<ui::Button>(L"Store B", [this] { store_slot(false); });
    storeBButton_->set_preferred_size({72.0f, 32.0f});
    storeBButton_->set_tooltip(L"Store current frame in frozen slot B (B)");
    storeBButton_->set_renderer(buttonRenderer(false, false));
    toolbar->add(storeBButton_);

    compareToggle_ = std::make_shared<ui::Toggle>(L"Compare", false);
    compareToggle_->set_preferred_size({84.0f, 32.0f});
    compareToggle_->set_tooltip(L"Split-compare frozen slots A and B (V)");
    compareToggle_->set_renderer(buttonRenderer(false, false));
    connections_.push_back(compareToggle_->on_change([this](bool) {
        if (!syncingControls_) {
            toggle_compare();
        }
    }));
    toolbar->add(compareToggle_);

    gridToggle_ = std::make_shared<ui::Toggle>(L"Grid", model_.show_grid());
    gridToggle_->set_preferred_size({60.0f, 32.0f});
    gridToggle_->set_tooltip(L"Show or hide the pixel grid (G)");
    gridToggle_->set_renderer(buttonRenderer(false, false));
    connections_.push_back(gridToggle_->on_change([this](bool checked) {
        if (!syncingControls_) {
            model_.set_show_grid(checked);
            present_viewport();
        }
    }));
    toolbar->add(gridToggle_);

    auto flexSpacer = std::make_shared<Element>();
    flexSpacer->set_preferred_size({8.0f, 1.0f});
    flexSpacer->set_flex_grow(1.0f);
    toolbar->add(flexSpacer);

    zoomOutButton_ = std::make_shared<ui::Button>(L"−", [this] {
        model_.zoom_step(-1);
        update_controls();
        present_viewport();
    });
    zoomOutButton_->set_preferred_size({30.0f, 30.0f});
    zoomOutButton_->set_tooltip(L"Zoom out (-)");
    zoomOutButton_->set_renderer(buttonRenderer(false, true));
    toolbar->add(zoomOutButton_);

    zoomSlider_ = std::make_shared<ui::Slider>(L"Magnification", LensModel::minZoom, LensModel::maxZoom,
                                               LensModel::defaultZoom, 1.0, 4.0);
    zoomSlider_->set_preferred_size({104.0f, 30.0f});
    zoomSlider_->set_tooltip(L"Adjust magnification (1× to 48×)");
    zoomSlider_->set_renderer([this](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
        const auto b = c.bounds();
        auto* dc = draw.context().get();
        const auto& slider = static_cast<const ui::Slider&>(c);
        const float ratio = static_cast<float>((slider.value() - LensModel::minZoom) / (LensModel::maxZoom - LensModel::minZoom));
        const float left = 8.0f;
        const float right = std::max(left + 1.0f, b.width - 8.0f);
        const float y = b.height * 0.5f;
        const float x = left + std::clamp(ratio, 0.0f, 1.0f) * (right - left);

        dc->DrawLine({left, y}, {right, y}, draw.solid_brush(theme_.border), 3.0f);
        dc->DrawLine({left, y}, {x, y}, draw.solid_brush(s.disabled ? t.disabled : t.accent), 3.0f);
        const float r = (s.hovered || s.pressed || s.focused) ? 7.0f : 6.0f;
        dc->FillEllipse({{x, y}, r, r}, draw.solid_brush(s.disabled ? t.disabled : t.accent));
        dc->DrawEllipse({{x, y}, r, r}, draw.solid_brush(theme_.surfaceBg), 1.5f);
        if (s.focusVisible) {
            draw_focus_ring(draw, {{2.0f, 2.0f, std::max(3.0f, b.width - 2.0f), std::max(3.0f, b.height - 2.0f)}, 4.0f, 4.0f}, t);
        }
    });
    connections_.push_back(zoomSlider_->on_change([this](double value) {
        if (!syncingControls_) {
            model_.set_zoom(static_cast<float>(value));
            update_controls();
            present_viewport();
        }
    }));
    toolbar->add(zoomSlider_);

    zoomInButton_ = std::make_shared<ui::Button>(L"+", [this] {
        model_.zoom_step(+1);
        update_controls();
        present_viewport();
    });
    zoomInButton_->set_preferred_size({30.0f, 30.0f});
    zoomInButton_->set_tooltip(L"Zoom in (+)");
    zoomInButton_->set_renderer(buttonRenderer(false, true));
    toolbar->add(zoomInButton_);

    zoomReadout_ = std::make_shared<LabelElement>(theme_, format_zoom(model_.zoom()), 12.0f,
                                                  DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    zoomReadout_->set_preferred_size({42.0f, 30.0f});
    toolbar->add(zoomReadout_);

    root_->add(toolbar);

    // Main body: left viewport column + right inspector sidebar
    auto body = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::flex, layout::Axis::horizontal});
    body->set_preferred_size({0.0f, 0.0f});
    body->set_flex_grow(1.0f);

    auto viewportColumn = std::make_shared<Element>(
        ElementLayout{ElementLayout::Kind::flex, layout::Axis::vertical, 8.0f, 1, std::nullopt,
                      {12.0f, 12.0f, 12.0f, 12.0f}});
    viewportColumn->set_preferred_size({0.0f, 0.0f});
    viewportColumn->set_flex_grow(1.0f);

    ViewportElement::Callbacks vpCallbacks{};
    vpCallbacks.onLayoutChanged = [this] { sync_swap_chain_size(); };
    vpCallbacks.onViewChanged = [this] {
        resample_colors();
        update_controls();
        present_viewport();
    };
    vpCallbacks.onHoverChanged = [this] { present_viewport(); };
    vpCallbacks.onCopyColor = [this](ColorFormat fmt) { copy_color(fmt); };
    vpCallbacks.onSaveSwatch = [this] { save_current_swatch(); };
    vpCallbacks.onToggleFreeze = [this] { freeze_toggle(); };

    viewport_ = std::make_shared<ViewportElement>(theme_, model_, std::move(vpCallbacks));
    hostedVisual_ = std::make_shared<HostedVisual>(spriteVisual_);
    viewport_->add(hostedVisual_);

    auto launchButton = std::make_shared<ui::Button>(L"Choose window or monitor…", chooseCommand_);
    launchButton->set_preferred_size({224.0f, 36.0f});
    launchButton->set_tooltip(L"Open the Windows capture picker (Ctrl+O)");
    launchButton->set_renderer(buttonRenderer(true, false));
    launchOverlay_ = std::make_shared<LaunchOverlay>(theme_, captureSupported_, std::move(launchButton));
    viewport_->add(launchOverlay_);
    launchAttached_ = true;

    viewportColumn->add(viewport_);

    statusBar_ = std::make_shared<StatusBarElement>(theme_, model_, feedbackText_, statusNotice_);
    viewportColumn->add(statusBar_);
    body->add(viewportColumn);

    // Right inspector sidebar
    auto sidebar = std::make_shared<SurfacePanel>(
        theme_,
        ElementLayout{ElementLayout::Kind::flex, layout::Axis::vertical, 10.0f, 1, std::nullopt,
                      {14.0f, 12.0f, 14.0f, 12.0f}},
        false, true);
    sidebar->set_preferred_size({310.0f, 0.0f});

    swatchCard_ = std::make_shared<SwatchCardElement>(theme_, model_);
    sidebar->add(swatchCard_);

    auto copyGroup = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, layout::Axis::vertical, 6.0f});
    copyHexButton_ = std::make_shared<ui::Button>(L"Copy HEX color", [this] { copy_color(ColorFormat::hex); });
    copyHexButton_->set_preferred_size({0.0f, 34.0f});
    copyHexButton_->set_tooltip(L"Copy sampled color as HEX (C / Ctrl+C)");
    copyHexButton_->set_renderer(copyRowRenderer(ColorFormat::hex, L"HEX"));
    copyGroup->add(copyHexButton_);

    copyRgbButton_ = std::make_shared<ui::Button>(L"Copy RGB color", [this] { copy_color(ColorFormat::rgb); });
    copyRgbButton_->set_preferred_size({0.0f, 34.0f});
    copyRgbButton_->set_tooltip(L"Copy sampled color as RGB (Ctrl+Shift+C)");
    copyRgbButton_->set_renderer(copyRowRenderer(ColorFormat::rgb, L"RGB"));
    copyGroup->add(copyRgbButton_);

    copyHslButton_ = std::make_shared<ui::Button>(L"Copy HSL color", [this] { copy_color(ColorFormat::hsl); });
    copyHslButton_->set_preferred_size({0.0f, 34.0f});
    copyHslButton_->set_tooltip(L"Copy sampled color as HSL (Ctrl+Alt+C)");
    copyHslButton_->set_renderer(copyRowRenderer(ColorFormat::hsl, L"HSL"));
    copyGroup->add(copyHslButton_);
    sidebar->add(copyGroup);

    auto slotsHeading = std::make_shared<LabelElement>(theme_, L"Frozen frames", 11.5f,
                                                       DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    slotsHeading->set_preferred_size({0.0f, 18.0f});
    sidebar->add(slotsHeading);

    auto slotsRow = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::flex, layout::Axis::horizontal, 6.0f});
    slotsRow->set_preferred_size({0.0f, 48.0f});

    slotAButton_ = std::make_shared<ui::Button>(L"View frozen slot A", [this] { view_slot(true); });
    slotAButton_->set_preferred_size({0.0f, 48.0f});
    slotAButton_->set_flex_grow(1.0f);
    slotAButton_->set_tooltip(L"Inspect frozen slot A");
    slotAButton_->set_renderer(slotCardRenderer(true));
    slotsRow->add(slotAButton_);

    slotBButton_ = std::make_shared<ui::Button>(L"View frozen slot B", [this] { view_slot(false); });
    slotBButton_->set_preferred_size({0.0f, 48.0f});
    slotBButton_->set_flex_grow(1.0f);
    slotBButton_->set_tooltip(L"Inspect frozen slot B");
    slotBButton_->set_renderer(slotCardRenderer(false));
    slotsRow->add(slotBButton_);

    swapSlotsButton_ = std::make_shared<ui::Button>(L"⇄", [this] { swap_slots(); });
    swapSlotsButton_->set_preferred_size({36.0f, 48.0f});
    swapSlotsButton_->set_tooltip(L"Swap frozen slots A and B (X)");
    swapSlotsButton_->set_renderer(buttonRenderer(false, true));
    slotsRow->add(swapSlotsButton_);
    sidebar->add(slotsRow);

    auto historyHeader = std::make_shared<Element>(
        ElementLayout{ElementLayout::Kind::flex, layout::Axis::horizontal, 6.0f, 1, std::nullopt, {}, layout::Align::center});
    historyHeader->set_preferred_size({0.0f, 28.0f});

    historyHeading_ = std::make_shared<LabelElement>(theme_, L"Color history", 11.5f,
                                                     DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    historyHeading_->set_preferred_size({0.0f, 24.0f});
    historyHeading_->set_flex_grow(1.0f);
    historyHeader->add(historyHeading_);

    saveSwatchButton_ = std::make_shared<ui::Button>(L"Save", [this] { save_current_swatch(); });
    saveSwatchButton_->set_preferred_size({54.0f, 26.0f});
    saveSwatchButton_->set_tooltip(L"Save sampled color to history (S)");
    saveSwatchButton_->set_renderer(buttonRenderer(false, true));
    historyHeader->add(saveSwatchButton_);

    clearHistoryButton_ = std::make_shared<ui::Button>(L"Clear", [this] {
        model_.clear_history();
        update_history_list();
        update_controls();
        show_feedback(L"History cleared");
    });
    clearHistoryButton_->set_preferred_size({54.0f, 26.0f});
    clearHistoryButton_->set_tooltip(L"Clear saved color history");
    clearHistoryButton_->set_renderer(buttonRenderer(false, true));
    historyHeader->add(clearHistoryButton_);
    sidebar->add(historyHeader);

    historyList_ = std::make_shared<ui::List>(L"Color history", ui::Items{}, 38.0f, 120.0f);
    historyList_->set_preferred_size({0.0f, 0.0f});
    historyList_->set_flex_grow(1.0f);
    historyList_->set_reserve_scrollbar_gutter(true);
    historyList_->set_renderer([this](ScopedSurfaceDraw& draw, const ui::Control& c, ui::State s, const ui::StyleTokens& t) {
        const auto b = c.bounds();
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT box{{0.5f, 0.5f, std::max(1.5f, b.width - 0.5f), std::max(1.5f, b.height - 0.5f)}, 6.0f, 6.0f};
        dc->FillRoundedRectangle(box, draw.solid_brush(theme_.cardBg));
        dc->DrawRoundedRectangle(box, draw.solid_brush(s.focusVisible ? t.accent : theme_.subtleBorder), 1.0f);
        if (model_.history().empty()) {
            draw_text(draw, L"Copied and saved colors appear here.\nActivate any row to copy its HEX.",
                      {12.0f, 12.0f, std::max(16.0f, b.width - 12.0f), std::max(40.0f, b.height - 12.0f)},
                      11.5f * theme_.textScale, theme_.mutedText, DWRITE_FONT_WEIGHT_NORMAL,
                      DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Segoe UI", true);
        }
    });
    historyList_->set_row_renderer([this](ScopedSurfaceDraw& draw, std::size_t index, std::wstring_view,
                                          layout::Size size, ui::State s, const ui::StyleTokens& t) {
        const auto items = model_.history();
        if (index >= items.size()) {
            return;
        }
        const auto& entry = items[index];
        auto* dc = draw.context().get();
        const D2D1_ROUNDED_RECT rowRect{{4.0f, 2.0f, std::max(5.0f, size.width - 4.0f), std::max(3.0f, size.height - 2.0f)},
                                        5.0f, 5.0f};
        if (s.selected || s.hovered) {
            dc->FillRoundedRectangle(rowRect, draw.solid_brush(s.selected ? t.hover : t.background));
        }
        if (s.selected) {
            dc->FillRoundedRectangle({{6.0f, 8.0f, 9.0f, std::max(9.0f, size.height - 8.0f)}, 1.5f, 1.5f},
                                     draw.solid_brush(t.accent));
        }
        if (s.focusVisible && s.selected) {
            dc->DrawRoundedRectangle(rowRect, draw.solid_brush(t.focus), 1.0f);
        }

        const D2D1_ROUNDED_RECT chip{{14.0f, 8.0f, 36.0f, std::max(10.0f, size.height - 8.0f)}, 4.0f, 4.0f};
        dc->FillRoundedRectangle(chip, draw.solid_brush(entry.color.to_rgb24()));
        dc->DrawRoundedRectangle(chip, draw.solid_brush(theme_.border), 1.0f);

        const float textRight = (s.hovered || s.selected) ? std::max(54.0f, size.width - 46.0f) : std::max(54.0f, size.width - 10.0f);
        draw_text(draw, format_hex(entry.color), {44.0f, 3.0f, textRight, 20.0f},
                  12.0f * theme_.textScale, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
        draw_text(draw, std::format(L"{},{},{}  ·  ({}, {})", entry.color.r, entry.color.g, entry.color.b,
                                    entry.pixel.x, entry.pixel.y),
                  {44.0f, 19.0f, textRight, size.height - 3.0f}, 10.5f * theme_.textScale, theme_.mutedText,
                  DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");

        if (s.hovered || s.selected) {
            draw_text(draw, L"Copy", {size.width - 44.0f, 0.0f, size.width - 10.0f, size.height},
                      11.0f * theme_.textScale, t.accent, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
    });
    connections_.push_back(historyList_->on_activate([this](std::size_t index) {
        const auto items = model_.history();
        if (index < items.size()) {
            const auto hex = format_hex(items[index].color);
            copy_text_to_clipboard(hex, L"Copied " + hex);
        }
    }));
    sidebar->add(historyList_);

    body->add(sidebar);
    root_->add(body);
}

void LensWindow::apply_theme() {
    const auto& appearance = application().appearance();
    theme_ = LensTheme::from(appearance);
    root_->set_tokens(theme_.controls);
    elements().set_background(theme_.windowBg);
    if (hwnd()) {
        set_dark_title_bar(theme_.dark && !theme_.highContrast);
        set_dark_tooltips(theme_.dark && !theme_.highContrast);
        invalidate();
    }
    if (model_.mode() != ViewMode::empty) {
        present_viewport();
    }
}

void LensWindow::update_viewport_overlay() {
    const bool empty = model_.mode() == ViewMode::empty;
    if (spriteVisual_) {
        spriteVisual_.IsVisible(!empty);
    }
    if (empty && !launchAttached_) {
        viewport_->add(launchOverlay_);
        launchAttached_ = true;
    } else if (!empty && launchAttached_) {
        viewport_->remove(*launchOverlay_);
        launchAttached_ = false;
    }
}

void LensWindow::update_controls() {
    syncingControls_ = true;
    const auto done = wil::scope_exit([&] { syncingControls_ = false; });

    const bool picking = pickOperation_ != nullptr;
    const bool hasFrame = model_.mode() != ViewMode::empty;
    const bool hasColor = model_.primary_color().has_value();

    chooseCommand_->enabled.set(captureSupported_ && !picking && !closeAfterPick_);
    stopCommand_->enabled.set(capture_.active() && !picking && !closeAfterPick_);

    freezeToggle_->set_enabled(!picking && !closeAfterPick_ && (model_.mode() == ViewMode::live || (model_.frozen() && model_.has_live_frame())));
    freezeToggle_->set_checked(model_.frozen());

    storeAButton_->set_enabled(!picking && !closeAfterPick_ && hasFrame);
    storeBButton_->set_enabled(!picking && !closeAfterPick_ && hasFrame);

    compareToggle_->set_enabled(!picking && !closeAfterPick_ && model_.can_compare());
    compareToggle_->set_checked(model_.mode() == ViewMode::compare_ab);

    gridToggle_->set_checked(model_.show_grid());

    zoomOutButton_->set_enabled(hasFrame && model_.zoom() > LensModel::minZoom + 0.01f);
    zoomInButton_->set_enabled(hasFrame && model_.zoom() < LensModel::maxZoom - 0.01f);
    zoomSlider_->set_enabled(hasFrame);
    zoomSlider_->set_value(std::clamp<double>(model_.zoom(), LensModel::minZoom, LensModel::maxZoom));
    zoomReadout_->set_text(format_zoom(model_.zoom()));

    copyHexButton_->set_enabled(hasColor);
    copyRgbButton_->set_enabled(hasColor);
    copyHslButton_->set_enabled(hasColor);
    copyHexButton_->invalidate();
    copyRgbButton_->invalidate();
    copyHslButton_->invalidate();

    slotAButton_->set_enabled(model_.slot_a().populated);
    slotBButton_->set_enabled(model_.slot_b().populated);
    swapSlotsButton_->set_enabled(model_.slot_a().populated || model_.slot_b().populated);
    slotAButton_->invalidate();
    slotBButton_->invalidate();

    saveSwatchButton_->set_enabled(hasColor);
    clearHistoryButton_->set_enabled(!model_.history().empty());
    historyHeading_->set_text(model_.history().empty()
                                  ? L"Color history"
                                  : std::format(L"Color history ({})", model_.history().size()));

    update_viewport_overlay();
    viewport_->sync_accessible_value();
    swatchCard_->invalidate();
    statusBar_->invalidate();
    watch_frames();
}

void LensWindow::update_history_list() {
    const auto count = model_.history().size();
    ui::Items items{};
    items.count = count;
    items.label = [this](std::size_t index) -> std::wstring {
        const auto hist = model_.history();
        if (index >= hist.size()) {
            return {};
        }
        return std::format(L"{} ({}, {})", format_hex(hist[index].color), hist[index].pixel.x, hist[index].pixel.y);
    };
    historyList_->set_items(std::move(items));
    historyList_->invalidate();
}

void LensWindow::close_capture() noexcept {
    sourceCloseTimer_.stop();
    frames_.revoke();
    closed_.revoke();
    queued_.reset();
    capture_.close();
}

// The frame pool runs on a worker. Never hand it a window object or queue more
// than one wake-up. A frozen view still needs to hear when its source closes.
void LensWindow::watch_frames() {
    if (cleanedUp_ || !capture_.active()) { return; }
    const auto handle = hwnd();
    if (!closed_) {
        closed_ = capture_.item().Closed(winrt::auto_revoke, [handle](auto&&, auto&&) noexcept {
            PostMessageW(handle, sourceClosed, 0, 0);
        });
    }
    if (IsIconic(handle) || (!awaitingLiveFrame_ && model_.mode() != ViewMode::live)) {
        frames_.revoke();
        queued_.reset();
    } else if (!frames_ && !captureNeedsDevice_) {
        queued_ = std::make_shared<std::atomic_bool>(true);
        frames_ = capture_.frame_pool().FrameArrived(winrt::auto_revoke, [handle, queued = queued_](auto&&, auto&&) noexcept {
            if (!queued->exchange(true) && !PostMessageW(handle, frameReady, 0, 0)) { *queued = false; }
        });
        // The first frame may have arrived before registration.
        PostMessageW(handle, frameReady, 0, 0);
    }
}

void LensWindow::choose_capture() {
    if (!captureSupported_ || pickOperation_ || closeAfterPick_ || !hwnd()) {
        return;
    }
    try {
        picker_ = capture::GraphicsCapturePicker{};
        THROW_IF_FAILED(picker_.as<IInitializeWithWindow>()->Initialize(hwnd()));
        pickOperation_ = picker_.PickSingleItemAsync();
        pickOperation_.Completed([handle = hwnd()](auto&&, auto) noexcept {
            PostMessageW(handle, pickerDone, 0, 0);
        });
        statusNotice_ = L"Waiting for window or monitor selection…";
        update_controls();
    } catch (const winrt::hresult_error& error) {
        capture_failed(error.code());
    } catch (const wil::ResultException& error) {
        capture_failed(error.GetErrorCode());
    }
}

void LensWindow::picked() {
    using winrt::Windows::Foundation::AsyncStatus;
    if (!pickOperation_ || pickOperation_.Status() == AsyncStatus::Started) {
        return;
    }
    auto operation = std::exchange(pickOperation_, nullptr);
    picker_ = nullptr;
    statusNotice_.clear();
    update_controls();
    try {
        const auto finish = wil::scope_exit([&] { operation.Close(); });
        if (closeAfterPick_) {
            if (hwnd()) {
                PostMessageW(hwnd(), WM_CLOSE, 0, 0);
            }
            return;
        }
        if (operation.Status() == AsyncStatus::Completed) {
            if (const auto item = operation.GetResults()) {
                start_capture(item);
            }
        }
    } catch (const winrt::hresult_error& error) {
        capture_failed(error.code());
    } catch (const wil::ResultException& error) {
        capture_failed(error.GetErrorCode());
    }
}

void LensWindow::cancel_picker() noexcept {
    auto operation = std::exchange(pickOperation_, nullptr);
    picker_ = nullptr;
    try {
        if (operation) {
            operation.Cancel();
        }
    } catch (...) {
        LOG_CAUGHT_EXCEPTION();
    }
}

bool LensWindow::start_capture(const capture::GraphicsCaptureItem& item) {
    if (!item || !captureSupported_ || pickOperation_ || closeAfterPick_) {
        return false;
    }
    try {
        close_capture();
        liveFrame_.reset();
        model_.clear_live_capture();
        resample_colors();
        capture_.start(item, application().graphics().d3d_device().get());
        captureNeedsDevice_ = false;
        awaitingLiveFrame_ = true;
        statusNotice_ = L"Starting capture…";
        update_controls();
        focus_element(*viewport_);
        return true;
    } catch (const winrt::hresult_error& error) {
        capture_failed(error.code());
    } catch (const wil::ResultException& error) {
        capture_failed(error.GetErrorCode());
    }
    return false;
}

void LensWindow::stop_capture(std::wstring_view statusMessage) {
    close_capture();
    captureNeedsDevice_ = false;
    awaitingLiveFrame_ = false;
    liveFrame_.reset();
    model_.clear_live_capture();
    statusNotice_ = std::wstring(statusMessage);
    resample_colors();
    update_controls();
    if (model_.mode() != ViewMode::empty) {
        present_viewport();
    }
}

void LensWindow::capture_failed(HRESULT) {
    stop_capture(L"Capture unavailable. Try another window or monitor.");
}

void LensWindow::next_frame() {
    if (ticking_ || cleanedUp_) {
        return;
    }
    ticking_ = true;
    const auto finish = wil::scope_exit([&] { ticking_ = false; });

    if (!capture_.active() || !hwnd() || IsIconic(hwnd())) {
        return;
    }

    if (model_.mode() != ViewMode::live && !awaitingLiveFrame_ && !captureNeedsDevice_) {
        return;
    }

    bool gotFrame = false;
    IntSize frameSize{};
    std::wstring frameName;
    application().render([&] {
        try {
            if (captureNeedsDevice_) {
                frames_.revoke();
                closed_.revoke();
                capture_.recreate(application().graphics().d3d_device().get());
                captureNeedsDevice_ = false;
                awaitingLiveFrame_ = true;
                watch_frames();
                statusNotice_.clear();
            }
            if (model_.mode() == ViewMode::live || awaitingLiveFrame_) {
                gotFrame = pull_capture_frame(frameSize, frameName);
            }
        } catch (const winrt::hresult_error& error) {
            if (application().graphics().is_device_loss(error.code())) {
                throw;
            }
            capture_failed(error.code());
        } catch (const wil::ResultException& error) {
            if (application().graphics().is_device_loss(error.GetErrorCode())) {
                throw;
            }
            capture_failed(error.GetErrorCode());
        }
    });

    if (!gotFrame || !liveFrame_.valid()) {
        return;
    }

    const bool wasAwaiting = std::exchange(awaitingLiveFrame_, false);
    const bool wasEmpty = model_.mode() == ViewMode::empty;
    const auto prevColor = model_.primary_color();
    const auto prevSize = model_.live_size();

    model_.on_live_frame(frameSize, frameName);
    if (wasAwaiting) {
        model_.set_mode(ViewMode::live);
    }
    if (!statusNotice_.empty() && statusNotice_ == L"Starting capture…") {
        statusNotice_.clear();
    }

    resample_colors();

    if (wasEmpty || wasAwaiting || prevSize != frameSize) {
        update_controls();
        sync_swap_chain_size();
    } else if (prevColor != model_.primary_color()) {
        swatchCard_->invalidate();
        copyHexButton_->invalidate();
        copyRgbButton_->invalidate();
        copyHslButton_->invalidate();
        viewport_->sync_accessible_value();
    }

    if (model_.mode() == ViewMode::live) {
        present_viewport();
    }
}

bool LensWindow::pull_capture_frame(IntSize& outSize, std::wstring& outName) {
    auto frame = capture_.next_frame();
    if (!frame) {
        return false;
    }
    const auto release = wil::scope_exit([&] { frame.Close(); });

    const auto contentSize = frame.ContentSize();
    if (contentSize.Width <= 0 || contentSize.Height <= 0) {
        return false;
    }

    wil::com_ptr<ID3D11Texture2D> source;
    THROW_IF_FAILED(frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>()->GetInterface(
        IID_PPV_ARGS(source.put())));

    auto& graphics = application().graphics();
    wil::com_ptr<ID3D11Device> sourceDevice;
    source->GetDevice(sourceDevice.put());
    if (sourceDevice.query<IUnknown>().get() != graphics.d3d_device().query<IUnknown>().get()) {
        captureNeedsDevice_ = true;
        return false;
    }

    const IntSize size{contentSize.Width, contentSize.Height};
    LensRenderer::copy_subregion(graphics.d3d_device().get(), graphics.d3d_context().get(), source.get(), size, liveFrame_);

    outSize = size;
    if (awaitingLiveFrame_) { outName = capture_.item().DisplayName(); }
    return true;
}

void LensWindow::freeze_toggle() {
    if (model_.mode() == ViewMode::live) {
        if (!liveFrame_.valid()) {
            return;
        }
        application().render([&] {
            auto& graphics = application().graphics();
            if (liveFrame_.valid()) {
                LensRenderer::clone_frame(graphics.d3d_device().get(), graphics.d3d_context().get(), liveFrame_, frozenA_);
            }
        });
        if (!frozenA_.valid()) { return; }
        model_.store_slot_a(liveFrame_.size, model_.live_source_name());
        model_.set_mode(ViewMode::frozen_a);
        show_feedback(L"Frozen in Slot A");
    } else if (model_.frozen() && model_.has_live_frame()) {
        model_.set_mode(ViewMode::live);
        show_feedback(L"Live preview resumed");
    } else {
        return;
    }
    resample_colors();
    update_controls();
    present_viewport();
}

void LensWindow::store_slot(bool slotA) {
    const GpuFrame* source = nullptr;
    std::wstring sourceName;
    if (model_.mode() == ViewMode::live && liveFrame_.valid()) {
        source = &liveFrame_;
        sourceName = model_.live_source_name();
    } else if (const auto* primary = primary_gpu_frame()) {
        source = primary;
        sourceName = source == &frozenA_ ? model_.slot_a().sourceName : model_.slot_b().sourceName;
    }
    if (!source || !source->valid()) {
        return;
    }

    GpuFrame& dst = slotA ? frozenA_ : frozenB_;
    if (source != &dst) {
        application().render([&] {
            auto& graphics = application().graphics();
            if (source->valid()) {
                LensRenderer::clone_frame(graphics.d3d_device().get(), graphics.d3d_context().get(), *source, dst);
            }
        });
    }
    if (!dst.valid()) { return; }
    if (slotA) {
        model_.store_slot_a(dst.size, sourceName);
        show_feedback(L"Stored Slot A");
    } else {
        model_.store_slot_b(dst.size, sourceName);
        show_feedback(L"Stored Slot B");
    }
    resample_colors();
    update_controls();
    if (model_.mode() != ViewMode::empty) {
        present_viewport();
    }
}

void LensWindow::view_slot(bool slotA) {
    if (model_.set_mode(slotA ? ViewMode::frozen_a : ViewMode::frozen_b)) {
        resample_colors();
        update_controls();
        present_viewport();
    }
}

void LensWindow::toggle_compare() {
    if (!model_.toggle_compare()) {
        return;
    }
    resample_colors();
    update_controls();
    present_viewport();
}

void LensWindow::swap_slots() {
    if (!model_.swap_slots()) {
        return;
    }
    std::swap(frozenA_, frozenB_);
    resample_colors();
    update_controls();
    show_feedback(L"Swapped A ↔ B");
    if (model_.mode() != ViewMode::empty) {
        present_viewport();
    }
}

const GpuFrame* LensWindow::primary_gpu_frame() const noexcept {
    switch (model_.mode()) {
    case ViewMode::empty: return nullptr;
    case ViewMode::live: return liveFrame_.valid() ? &liveFrame_ : nullptr;
    case ViewMode::frozen_a: return frozenA_.valid() ? &frozenA_ : nullptr;
    case ViewMode::frozen_b: return frozenB_.valid() ? &frozenB_ : nullptr;
    case ViewMode::compare_ab: return frozenA_.valid() ? &frozenA_ : nullptr;
    }
    return nullptr;
}

const GpuFrame* LensWindow::secondary_gpu_frame() const noexcept {
    if (model_.mode() == ViewMode::compare_ab && frozenB_.valid()) {
        return &frozenB_;
    }
    return nullptr;
}

void LensWindow::resample_colors() {
    const auto* primary = primary_gpu_frame();
    if (!primary || !primary->valid()) {
        model_.set_sampled_colors(std::nullopt, std::nullopt);
        return;
    }
    const auto* secondary = secondary_gpu_frame();
    const auto px = model_.inspected_pixel();
    std::optional<RgbColor> colorA;
    std::optional<RgbColor> colorB;
    application().render([&] {
        auto& graphics = application().graphics();
        auto* dev = graphics.d3d_device().get();
        auto* ctx = graphics.d3d_context().get();
        const auto gen = graphics.generation();
        if (!primary->valid()) { colorA.reset(); colorB.reset(); return; }
        colorA = renderer_.sample_pixel(dev, ctx, gen, *primary, px);
        if (secondary && secondary->valid()) {
            colorB = renderer_.sample_pixel(dev, ctx, gen, *secondary, px);
        }
    });
    // The shader displays opaque RGB. At a size mismatch only B may cover this pixel.
    if (colorA) { colorA->a = 255; }
    if (colorB) { colorB->a = 255; }
    if (!colorA) { std::swap(colorA, colorB); }
    model_.set_sampled_colors(colorA, colorB);
}

void LensWindow::sync_swap_chain_size() {
    if (cleanedUp_ || !hwnd() || IsIconic(hwnd()) || !hostedVisual_) {
        return;
    }
    const auto b = hostedVisual_->bounds();
    if (b.width < 1.0f || b.height < 1.0f) {
        return;
    }
    if (viewportClip_) {
        viewportClip_.Size({b.width, b.height});
    }
    const float s = scale();
    const SIZE targetPixels{
        std::max(1L, std::lround(b.width * s)),
        std::max(1L, std::lround(b.height * s)),
    };
    if (targetPixels.cx != swapChain_.size().cx || targetPixels.cy != swapChain_.size().cy) {
        swapChain_.resize(targetPixels);
        presentPending_ = true;
    }
    if (presentPending_ && model_.mode() != ViewMode::empty) {
        present_viewport();
    }
}

void LensWindow::present_viewport() {
    if (cleanedUp_ || !hwnd() || IsIconic(hwnd()) || model_.mode() == ViewMode::empty) {
        return;
    }
    const auto* primary = primary_gpu_frame();
    if (!primary || !primary->valid()) {
        return;
    }
    const auto* secondary = secondary_gpu_frame();

    RenderParams params{};
    params.center = model_.center();
    params.inspectPixel = model_.inspected_pixel();
    params.hoverPixel = model_.hover_pixel();
    params.zoom = model_.zoom();
    params.dpiScale = scale();
    params.splitRatio = model_.split_ratio();
    params.showGrid = model_.show_grid();
    params.compareMode = model_.mode() == ViewMode::compare_ab && secondary != nullptr;
    params.darkTheme = theme_.dark;
    params.highContrast = theme_.highContrast;
    params.accentRgb = theme_.controls.accent;

    swapChain_.present([&](ID3D11RenderTargetView* target, ID3D11Texture2D*) {
        auto& graphics = application().graphics();
        if (!primary->valid()) { return; }
        renderer_.draw(graphics.d3d_device().get(), graphics.d3d_context().get(), graphics.generation(),
                       target, swapChain_.size(), primary, secondary, params);
    });
    presentPending_ = !primary->valid();
}

void LensWindow::copy_color(ColorFormat format) {
    const auto color = model_.primary_color();
    if (!color) {
        return;
    }
    const auto formatted = format_color(*color, format);
    if (model_.record_current_swatch()) {
        update_history_list();
        update_controls();
    }
    copy_text_to_clipboard(formatted, L"Copied " + formatted);
}

void LensWindow::copy_text_to_clipboard(std::wstring_view text, std::wstring_view confirmation) {
    if (!hwnd() || text.empty()) {
        return;
    }
    if (!OpenClipboard(hwnd())) {
        show_feedback(L"Clipboard busy");
        return;
    }
    const auto close = wil::scope_exit([] { CloseClipboard(); });
    if (!EmptyClipboard()) {
        show_feedback(L"Copy failed");
        return;
    }
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) {
        show_feedback(L"Copy failed");
        return;
    }
    void* locked = GlobalLock(mem);
    if (!locked) {
        GlobalFree(mem);
        show_feedback(L"Copy failed");
        return;
    }
    std::memcpy(locked, text.data(), text.size() * sizeof(wchar_t));
    static_cast<wchar_t*>(locked)[text.size()] = L'\0';
    GlobalUnlock(mem);

    if (!SetClipboardData(CF_UNICODETEXT, mem)) {
        GlobalFree(mem);
        show_feedback(L"Copy failed");
        return;
    }
    show_feedback(std::wstring(confirmation));
}

void LensWindow::save_current_swatch() {
    if (!model_.primary_color()) {
        return;
    }
    const auto hex = format_hex(*model_.primary_color());
    const bool added = model_.record_current_swatch();
    update_history_list();
    update_controls();
    show_feedback(added ? (L"Saved " + hex) : (hex + L" already at top"));
}

void LensWindow::show_feedback(std::wstring message) {
    feedbackText_ = std::move(message);
    if (statusBar_) {
        statusBar_->invalidate();
    }
    feedbackTimer_.start(std::chrono::milliseconds{2400}, false);
}

bool LensWindow::handle_key_preview(const KeyEvent& e) {
    if (!e.down || pickOperation_ || closeAfterPick_) {
        return false;
    }
    if (e.control && !e.alt) {
        switch (e.key) {
        case 'O':
            choose_capture();
            return true;
        case 'C':
            copy_color(e.shift ? ColorFormat::rgb : ColorFormat::hex);
            return true;
        case VK_OEM_PLUS:
        case VK_ADD:
            if (model_.mode() != ViewMode::empty) {
                model_.zoom_step(+1);
                update_controls();
                present_viewport();
                return true;
            }
            return false;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            if (model_.mode() != ViewMode::empty) {
                model_.zoom_step(-1);
                update_controls();
                present_viewport();
                return true;
            }
            return false;
        case '0':
        case VK_NUMPAD0:
            if (model_.mode() != ViewMode::empty) {
                model_.reset_view();
                resample_colors();
                update_controls();
                present_viewport();
                return true;
            }
            return false;
        default:
            break;
        }
    }
    if (e.control && e.alt && e.key == 'C') {
        copy_color(ColorFormat::hsl);
        return true;
    }
    if (!e.control && !e.alt) {
        switch (e.key) {
        case 'C':
            if (model_.primary_color()) {
                copy_color(e.shift ? ColorFormat::rgb : ColorFormat::hex);
                return true;
            }
            return false;
        case 'F':
            freeze_toggle();
            return true;
        case 'G':
            model_.toggle_grid();
            update_controls();
            present_viewport();
            return true;
        case 'A':
            store_slot(true);
            return true;
        case 'B':
            store_slot(false);
            return true;
        case 'V':
            toggle_compare();
            return true;
        case 'X':
            swap_slots();
            return true;
        case 'S':
            save_current_swatch();
            return true;
        case VK_OEM_4: // '['
            if (model_.mode() == ViewMode::compare_ab) {
                model_.nudge_split(-0.05f);
                statusBar_->invalidate();
                present_viewport();
                return true;
            }
            return false;
        case VK_OEM_6: // ']'
            if (model_.mode() == ViewMode::compare_ab) {
                model_.nudge_split(+0.05f);
                statusBar_->invalidate();
                present_viewport();
                return true;
            }
            return false;
        case VK_ESCAPE:
            if (model_.mode() == ViewMode::compare_ab) {
                toggle_compare();
                return true;
            }
            return false;
        default:
            break;
        }
    }
    return false;
}

void LensWindow::on_paint() {
    ElementWindow::on_paint();
    if (presentPending_ && model_.mode() != ViewMode::empty && !IsIconic(hwnd())) {
        present_viewport();
    }
}

void LensWindow::on_resize() {
    ElementWindow::on_resize();
    watch_frames();
    if (captureNeedsDevice_) { PostMessageW(hwnd(), frameReady, 0, 0); }
    sync_swap_chain_size();
}

void LensWindow::on_graphics_recreated() {
    liveFrame_.reset();
    frozenA_.reset();
    frozenB_.reset();
    renderer_.reset_device_resources();
    model_.clear_gpu_frames();
    captureNeedsDevice_ = capture_.active();
    if (captureNeedsDevice_) { PostMessageW(hwnd(), frameReady, 0, 0); }
    awaitingLiveFrame_ = captureNeedsDevice_;
    presentPending_ = true;
    statusNotice_ = captureNeedsDevice_
        ? L"Graphics device recovered — resuming live capture…"
        : L"Graphics device recovered";
    update_controls();
}

void LensWindow::on_appearance_changed() {
    apply_theme();
}

std::optional<LRESULT> LensWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == pickerDone) { picked(); return 0; }
    if (message == sourceClosed || (message == frameReady && capture_.target_closed())) {
        // Closing the session immediately after the item disappears can block
        // inside GraphicsCaptureSession::Close. Give Windows time to finish
        // delivering Closed. The one-shot rechecks the current source.
        if (!cleanedUp_ && capture_.target_closed() && !sourceCloseTimer_.running()) {
            sourceCloseTimer_.start(std::chrono::milliseconds{30});
        }
        return 0;
    }
    if (message == frameReady) {
        if (queued_) { *queued_ = false; }
        next_frame();
        return 0;
    }
    if (message == WM_GETMINMAXINFO) {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        const UINT windowDpi = hwnd() ? dpi() : GetDpiForSystem();
        info->ptMinTrackSize = {
            MulDiv(minWidthDip, static_cast<int>(windowDpi), 96),
            MulDiv(minHeightDip, static_cast<int>(windowDpi), 96),
        };
        return 0;
    }
    if (message == WM_CLOSE && pickOperation_) {
        closeAfterPick_ = true;
        close_capture();
        statusNotice_ = L"Close the capture picker to finish exiting";
        update_controls();
        return 0;
    }
    return ElementWindow::on_message(message, wparam, lparam);
}

} // namespace lens
