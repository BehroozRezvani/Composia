#include <composia/ElementWindow.hpp>
#include <composia/Application.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/HostedWindow.hpp>
#include <composia/TextBox.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <commctrl.h>
#include <imm.h>
#include <uxtheme.h>
#include "ElementAutomation.hpp"

namespace composia {
namespace {
UINT update_message() {
    static const auto id = RegisterWindowMessageW(L"Composia.ElementWindow.Update");
    THROW_LAST_ERROR_IF(!id);
    return id;
}

RECT expanded_damage(RECT area, RECT whole, float scale, const ElementWindow::DamageExpander& expand) {
    const layout::Rect dirty{area.left / scale, area.top / scale,
        (area.right - area.left) / scale, (area.bottom - area.top) / scale};
    const auto r = expand(dirty);
    if (r == dirty || r.width <= 0 || r.height <= 0) { return area; }
    const auto right = (static_cast<double>(r.x) + r.width) * scale;
    const auto bottom = (static_cast<double>(r.y) + r.height) * scale;
    if (!std::isfinite(right) || !std::isfinite(bottom)) { return whole; }
    const auto clip = [](double n, LONG limit) { return static_cast<LONG>(std::clamp(n, 0., double(limit))); };
    const RECT extra{clip(std::floor(double(r.x) * scale), whole.right),
        clip(std::floor(double(r.y) * scale), whole.bottom),
        clip(std::ceil(right), whole.right), clip(std::ceil(bottom), whole.bottom)};
    RECT result{};
    UnionRect(&result, &area, &extra);
    return result;
}

bool key_down(int key) { return (GetKeyState(key) & 0x8000) != 0; }

const wchar_t* system_cursor(Cursor cursor) noexcept {
    switch (cursor) {
    case Cursor::hand: return IDC_HAND;
    case Cursor::text: return IDC_IBEAM;
    case Cursor::resize_horizontal: return IDC_SIZEWE;
    case Cursor::resize_vertical: return IDC_SIZENS;
    case Cursor::resize_all: return IDC_SIZEALL;
    case Cursor::wait: return IDC_WAIT;
    case Cursor::progress: return IDC_APPSTARTING;
    case Cursor::not_allowed: return IDC_NO;
    case Cursor::crosshair: return IDC_CROSS;
    case Cursor::help: return IDC_HELP;
    case Cursor::arrow: break;
    }
    return IDC_ARROW;
}

// The element whose tooltip applies: the nearest one, from the element up, that has one.
Element* tooltip_owner(Element* element) {
    while (element && element->tooltip().empty()) { element = element->parent(); }
    return element;
}

bool in_tree(const Element& element, const ElementTree& tree) noexcept {
    const auto* top = &element;
    while (top->parent()) { top = top->parent(); }
    return top == &tree.root();
}

POINT clamp_tooltip(const RECT& work, POINT at, LONG aboveY, LONG width, LONG height) noexcept {
    const LONG x = std::clamp(at.x, work.left, std::max(work.left, work.right - width));
    LONG y = at.y;
    if (y + height > work.bottom) { y = aboveY - height; }
    y = std::clamp(y, work.top, std::max(work.top, work.bottom - height));
    return {x, y};
}
}

ElementWindow::ElementWindow(Application& app, std::wstring_view title, int widthDip, int heightDip,
    std::shared_ptr<Element> root, HWND parent)
    : ElementWindow(app, title, widthDip, heightDip, Content::composition, std::move(root), parent) {}

ElementWindow::ElementWindow(Application& app, std::wstring_view title, int widthDip, int heightDip,
    Content content, std::shared_ptr<Element> root, HWND parent)
    : ElementWindow(app, title, widthDip, heightDip, std::move(root), Options{}, content, parent) {}

ElementWindow::ElementWindow(Application& app, std::wstring_view title, int widthDip, int heightDip,
    std::shared_ptr<Element> root, const Options& options, HWND parent)
    : ElementWindow(app, title, widthDip, heightDip, std::move(root), options, Content::composition, parent) {}

ElementWindow::ElementWindow(Application& app, std::wstring_view title, int widthDip, int heightDip,
    std::shared_ptr<Element> root, Options options, Content content, HWND parent)
    : Window(app, title, widthDip, heightDip, parent, (options.content = content, options), true),
      tree_(std::move(root), [this] {
          if (hwnd()) { THROW_IF_WIN32_BOOL_FALSE(PostMessageW(hwnd(), update_message(), 0, 0)); }
      }),
      target_(*this, content == Content::composition && (!parent || CompositionWindowTarget::hosts_children(parent))
          ? CompositionWindowTarget::Hosting::shared : CompositionWindowTarget::Hosting::standalone) {
    tree_.window_ = tree_.ownerWindow_ = this;
    sync_ime();
    destroying_ = on_destroy([this] {
        hide_tooltip();
        tooltip_.reset();
        ElementAutomation::disconnect(*this);
        tree_.release_window();
    });
    on_resize();
}

ElementWindow::~ElementWindow() {
    ElementAutomation::disconnect(*this);
    tree_.ownerWindow_ = nullptr;
    tree_.release_window();
}

void ElementWindow::follow_tooltip(Element* source, bool keyboard) {
    const auto current = tipSource_.lock();
    if (source && current.get() == source) { return; }
    if (!source && !tipShown_ && !tipDelay_.running()) {
        tipSource_.reset();
        return;
    }
    hide_tooltip();
    tipSource_ = tree_.reference(source);
    tipKeyboard_ = keyboard;
    if (source && hwnd()) { tipDelay_.start(std::chrono::milliseconds{GetDoubleClickTime()}); }
}

void ElementWindow::set_dark_tooltips(bool dark) {
    darkTooltips_ = dark;
    if (tooltip_) { SetWindowTheme(tooltip_.get(), dark ? L"DarkMode_Explorer" : nullptr, nullptr); }
}

void ElementWindow::show_tooltip() {
    const DispatchScope dispatch{this};
    tipDelay_.stop();
    const auto source = tipSource_.lock();
    if (!source || source->tooltip().empty() || !hwnd() || !IsWindowVisible(hwnd())) { return; }
    TOOLINFOW tool{};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_TRACK | TTF_ABSOLUTE | TTF_IDISHWND;
    tool.hwnd = hwnd();
    tool.uId = reinterpret_cast<UINT_PTR>(hwnd());
    tipText_ = source->tooltip();
    tool.lpszText = tipText_.data();
    if (!tooltip_) {
        tooltip_.reset(CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            hwnd(), nullptr, GetModuleHandleW(nullptr), nullptr));
        THROW_LAST_ERROR_IF_NULL(tooltip_.get());
        if (darkTooltips_) { SetWindowTheme(tooltip_.get(), L"DarkMode_Explorer", nullptr); }
        THROW_LAST_ERROR_IF(!SendMessageW(tooltip_.get(), TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool)));
    }
    // Below the element for keyboard focus, below the pointer's hot spot otherwise.
    const auto box = source->viewport_bounds(true);
    const auto factor = scale();
    POINT origin{static_cast<LONG>((tipKeyboard_ ? box.x + box.width / 2 : lastPointer_.x) * factor),
        static_cast<LONG>((tipKeyboard_ ? box.y + box.height / 2 : lastPointer_.y) * factor)};
    ClientToScreen(hwnd(), &origin);
    const auto anchor = tipKeyboard_ ? layout::Point{box.x, box.y + box.height}
                                     : layout::Point{lastPointer_.x, lastPointer_.y + 20};
    POINT at{static_cast<LONG>(anchor.x * factor), static_cast<LONG>(anchor.y * factor)};
    ClientToScreen(hwnd(), &at);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    const bool hasMonitor = GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE;
    // Move the hidden tooltip onto the target monitor first so it adopts that monitor's DPI
    // before measuring its bubble size.
    if (hasMonitor && !IsWindowVisible(tooltip_.get())) {
        SetWindowPos(tooltip_.get(), nullptr, monitor.rcWork.left, monitor.rcWork.top, 0, 0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    }
    const UINT tipDpi = GetDpiForWindow(tooltip_.get());
    SendMessageW(tooltip_.get(), TTM_SETMAXTIPWIDTH, 0, MulDiv(400, static_cast<int>(tipDpi ? tipDpi : dpi()), 96));
    SendMessageW(tooltip_.get(), TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
    std::optional<TipPlacement> placement;
    if (hasMonitor) {
        POINT above{0, static_cast<LONG>((tipKeyboard_ ? box.y : lastPointer_.y - 4) * factor)};
        ClientToScreen(hwnd(), &above);
        placement = TipPlacement{monitor.rcWork, at, above.y};
    }
    // Clamp in TTN_SHOW (handled in on_message) after comctl32 computes the tooltip size and
    // before it shows the window, so edge tooltips never flash outside the work area.
    tipPlacement_ = placement;
    const auto clearPlacement = wil::scope_exit([this, alive = dispatch.alive] noexcept {
        if (*alive) { tipPlacement_.reset(); }
    });
    SendMessageW(tooltip_.get(), TTM_TRACKPOSITION, 0, MAKELPARAM(at.x, at.y));
    SendMessageW(tooltip_.get(), TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&tool));
    if (!*dispatch.alive || !hwnd() || !tooltip_) { return; }
    RECT tip{};
    if (placement && GetWindowRect(tooltip_.get(), &tip)) {
        const POINT placed = clamp_tooltip(placement->work, placement->at, placement->aboveY,
            tip.right - tip.left, tip.bottom - tip.top);
        if (placed.x != tip.left || placed.y != tip.top) {
            SendMessageW(tooltip_.get(), TTM_TRACKPOSITION, 0, MAKELPARAM(placed.x, placed.y));
        }
    }
    if (!*dispatch.alive || !hwnd() || !tooltip_) { return; }
    tipShown_ = true;
}

void ElementWindow::hide_tooltip() noexcept {
    const DispatchScope dispatch{this};
    tipDelay_.stop();
    if (tooltip_ && tipShown_) {
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.hwnd = hwnd();
        tool.uId = reinterpret_cast<UINT_PTR>(hwnd());
        SendMessageW(tooltip_.get(), TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&tool));
    }
    if (*dispatch.alive) { tipShown_ = false; }
}

void ElementWindow::refresh_tooltip() {
    const auto source = tipSource_.lock();
    if (!source) {
        if (tipShown_ || tipDelay_.running()) { hide_tooltip(); }
        tipSource_.reset();
        return;
    }
    // The element was removed, lost the focus or the pointer, or its text changed.
    auto* expected = tooltip_owner(tipKeyboard_ ? tree_.focused() : tree_.hovered_);
    if (expected != source.get()) { follow_tooltip(expected, tipKeyboard_); return; }
    if (tipShown_ && source->tooltip() != tipText_) {
        hide_tooltip();
        show_tooltip();
    }
}

bool ElementWindow::focus_element(Element& element) {
    const DispatchScope dispatch{this};
    if (!hwnd() || !enabled() || !takes_focus() || !tree_.focus(&element)) { return false; }
    if (!*dispatch.alive || !hwnd()) { return false; }
    if (tree_.updatingLayout_) {
        tree_.pendingFocusWindow_ = true;
        return true;
    }
    if (auto* hosted = dynamic_cast<HostedWindow*>(&element)) {
        const auto keep = tree_.reference(&element);
        tree_.place_windows();
        if (!*dispatch.alive || !hwnd() || !in_tree(element, tree_) || tree_.focused() != &element) { return false; }
        if (!hosted->take_focus()) { return false; }
        // From another hosted window the focus passed this one by, which would not hear of its loss.
        if (*dispatch.alive && hwnd() && tree_.focused() == &element) { save_focus(); }
        return true;
    }
    focus();
    return *dispatch.alive && hwnd() && focused() && tree_.focused() == &element;
}

HWND ElementWindow::outside_tab_stop(bool backwards) const {
    const auto root = GetAncestor(hwnd(), GA_ROOT);
    const auto hosted = [&](HWND window) {
        return std::ranges::any_of(tree_.hosted_, [&](const HostedWindow* h) { return h->hwnd() == window; });
    };
    auto other = GetNextDlgTabItem(root, hwnd() == root ? nullptr : hwnd(), backwards);
    // Hosted windows take their turn in the tree's own order. The dialog manager wraps around,
    // so a cycle of hosted windows ends where it started.
    for (const auto first = other; other && other != hwnd() && hosted(other);) {
        other = GetNextDlgTabItem(root, other, backwards);
        if (other == first) { return nullptr; }
    }
    return other == hwnd() ? nullptr : other;
}

void ElementWindow::hand_focus_to_hosted_window() {
    if (auto* hosted = dynamic_cast<HostedWindow*>(tree_.focused()); hosted && focused()) { hosted->take_focus(); }
}

void ElementWindow::set_title_bar(const std::shared_ptr<Element>& bar) {
    (void)require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !extended_frame() || (bar && !in_tree(*bar, tree_)));
    if (!bar) {
        titleBar_.reset();
        set_frame_hit_test({});
        return;
    }
    titleBar_ = bar;
    layout_title_bar();
    set_frame_hit_test([this](layout::Point point) {
        // A synchronous hit test can interrupt measurement, paint or teardown.
        if (!tree_.window_ || tree_.traversing_ || tree_.releasing_) { return HTCLIENT; }
        const auto host = titleBar_.lock();
        if (!host || !in_tree(*host, tree_)) {
            return point.y < title_bar_metrics().height ? HTCAPTION : HTCLIENT;
        }
        return tree_.hit_test(point) == host.get() ? HTCAPTION : HTCLIENT;
    });
}

void ElementWindow::layout_title_bar() {
    const auto host = titleBar_.lock();
    if (!host || !in_tree(*host, tree_)) { return; }
    const auto metrics = title_bar_metrics();
    host->set_layout({.padding = metrics.padding});
    host->set_preferred_size({0, metrics.height});
    host->set_flex_shrink(false);
}

RECT ElementWindow::screen_bounds(const Element& element, bool clipped) const {
    if (!hwnd() || !in_tree(element, tree_)) { return {}; }
    const auto box = element.viewport_bounds(clipped);
    const auto factor = scale();
    RECT bounds{std::lround(box.x * factor), std::lround(box.y * factor),
        std::lround((box.x + box.width) * factor), std::lround((box.y + box.height) * factor)};
    MapWindowPoints(hwnd(), nullptr, reinterpret_cast<POINT*>(&bounds), 2);
    return bounds;
}

composition::SpriteVisual ElementWindow::snapshot(layout::Rect area) {
    if (!std::isfinite(area.x) || !std::isfinite(area.y) || !std::isfinite(area.width) || !std::isfinite(area.height) ||
        area.width <= 0 || area.height <= 0) {
        throw std::invalid_argument("Expected an area with a size");
    }
    (void)require_hwnd();
    const DispatchScope dispatch{this};
    auto& app = application();
    // Layout first: its hooks may draw surfaces of their own, which cannot start inside this draw.
    // A deferred focus or hover callback can dirty layout again; settle it before opening the surface.
    for (int pass = 0; pass < 16; ++pass) {
        tree_.update_layout();
        (void)require_hwnd();
        if (!tree_.changedSince_) { break; }
    }
    composition::CompositionDrawingSurface surface{nullptr};
    winrt::Windows::Foundation::Size pixels{};
    float scale{1.0f};
    bool retried{};
    app.render([&] {
        (void)require_hwnd();
        // A graphics-recreation callback on retry can dirty layout or close/move the window.
        if (std::exchange(retried, true)) {
            for (int pass = 0; pass < 16; ++pass) {
                tree_.update_layout();
                (void)require_hwnd();
                if (!tree_.changedSince_) { break; }
            }
        }
        const UINT dotsPerInch = dpi();
        scale = dotsPerInch ? static_cast<float>(dotsPerInch) / 96.0f : 1.0f;
        // Absorb float32 DIP round-trip noise (for example, client_bounds() at 125%-225%) without
        // truncating real fractional extents.
        const auto surface_pixels = [scale](float dips) noexcept {
            const double scaled = static_cast<double>(dips) * scale;
            return static_cast<float>(std::max(1.0, std::ceil(scaled - std::max(1e-4, scaled * 1e-6))));
        };
        pixels = {surface_pixels(area.width), surface_pixels(area.height)};
        if (!std::isfinite(pixels.Width) || !std::isfinite(pixels.Height)) {
            throw std::invalid_argument("Expected an area with a size");
        }
        surface = app.graphics().composition_device().CreateDrawingSurface(pixels,
            winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
            winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
        ScopedSurfaceDraw draw{surface, app.graphics(), dotsPerInch};
        tree_.draw_area(draw, area, true);
        draw.finish();
    });
    auto brush = app.compositor().CreateSurfaceBrush(surface);
    brush.Stretch(composition::CompositionStretch::Fill);
    auto sprite = app.compositor().CreateSpriteVisual();
    sprite.Brush(brush);
    sprite.Size({pixels.Width / scale, pixels.Height / scale});
    return sprite;
}

void ElementWindow::request_frame() {
    frameRequested_ = true;
    tree_.schedule();
}

void ElementWindow::set_damage_expander(DamageExpander expand) {
    expandDamage_ = expand ? std::make_shared<DamageExpander>(std::move(expand)) : nullptr;
}

void ElementWindow::on_resize() {
    const DispatchScope dispatch{this};
    if (extended_frame()) { layout_title_bar(); }
    const auto b = client_bounds();
    tree_.set_viewport({b.width, b.height});
    tree_.place_windows();
    if (hwnd()) { invalidate(); }   // A handler of the layout can close it.
}

void ElementWindow::on_paint() {
    paint_at_size(client_pixels());
}

void ElementWindow::paint_at_size(SIZE pixels) {
    const DispatchScope dispatch{this};
    if (!hwnd()) { return; }
    // Layout first: its hooks may draw surfaces of their own (only one surface can be drawn at a
    // time), and a hook that throws must not leave a partial update of the window's surface
    // uncleared. The viewport is the size render gives the painter, so setting it again in the
    // painter does not dirty the layout.
    if (pixels.cx > 0 && pixels.cy > 0 && !IsIconic(hwnd())) {
        // Leave Resize to render_at_size, inside the device-loss retry.
        const auto factor = scale();
        tree_.set_viewport({static_cast<float>(pixels.cx) / factor, static_cast<float>(pixels.cy) / factor});
        for (int pass = 0; pass < 16; ++pass) {
            tree_.update_layout();
            if (!hwnd()) { return; }   // Closed by a handler of the layout.
            if (!tree_.changedSince_) { break; }
        }
    }
    const RECT whole{0, 0, pixels.cx, pixels.cy};
    auto requested = paint_rect();
    if (requested && expandDamage_ && !EqualRect(&*requested, &whole) && !IsRectEmpty(&whole)) {
        // The callback may replace itself. Hold this invocation until it returns.
        const auto handle = hwnd();
        try {
            const auto expand = expandDamage_;
            requested = expanded_damage(*requested, whole, scale(), *expand);
        } catch (...) {
            if (IsWindow(handle)) { InvalidateRect(handle, nullptr, FALSE); }
            throw;
        }
        if (!IsWindow(handle)) { return; }
    }
    bool consumed{};
    try {
        target_.render_at_size(*this, pixels, requested ? &*requested : nullptr, [&](ScopedSurfaceDraw& draw, numerics::float2 size) {
            tree_.set_viewport({size.x, size.y});
            // A synchronous full paint can beat the posted update. Leave that message
            // queued for any new damage raised during drawing.
            if (tree_.dirty_ && (!requested || EqualRect(&*requested, &whole))) {
                tree_.dirty_.reset();
                consumed = true;
            }
            tree_.draw_surface(draw, true);
        });
    } catch (...) {
        if (consumed) { tree_.damage({0, 0, tree_.viewport_.width, tree_.viewport_.height}); }
        throw;
    }
}

void ElementWindow::save_focus() {
    previousFocus_ = tree_.reference(tree_.focused());
    left_ = showing();
    // Until the return this is also where the focus was lost. Without one, an earlier place stays.
    if (tree_.focused()) { tree_.lose_focus(); }
}

void ElementWindow::sync_ime() noexcept {
    if (!hwnd() || tree_.releasing_) { return; }
    auto* focused = tree_.focused();
    const bool want = focused && focused->accepts_ime() && enabled();
    if (want == imeEnabled_) { return; }
    const DispatchScope dispatch{this};
    imeEnabled_ = want;
    if (!ImmAssociateContextEx(hwnd(), nullptr, want ? IACE_DEFAULT : 0) &&
        *dispatch.alive && imeEnabled_ == want) {
        imeEnabled_ = !want;
    }
}

void ElementWindow::lose_hosted_focus(HostedWindow& hosted) noexcept {
    if (tree_.focused()) { return; }   // Already chosen, as by Tab, which scrolled the hosted window away.
    // Not to be focused again: one that was scrolled away would scroll back.
    previousFocus_.reset();
    left_ = showing();
    tree_.lostFocus_ = {tree_.reference(&hosted)};
}

void ElementWindow::on_focus(bool value) {
    const bool handedBack = std::exchange(handedBack_, false);
    if (tree_.releasing_) { return; }
    if (!value) {
        pendingSurrogate_ = 0;
        if (tipKeyboard_) { follow_tooltip(nullptr, false); }
        tree_.release_capture();
        if (!std::exchange(focusSaved_, false)) { save_focus(); }
        if (!focused()) { ElementAutomation::focus_changed(*this); }
    }
    else if (auto current = tree_.reference(tree_.focused())) {
        // A hosted window takes the focus in the next update, outside this focus change.
        if (dynamic_cast<HostedWindow*>(current.get())) { PostMessageW(hwnd(), update_message(), 0, 0); return; }
        sync_ime();
        if (!hwnd() || tree_.releasing_ || tree_.focused() != current.get()) { return; }
        if (auto* editor = dynamic_cast<TextBox*>(current.get())) { editor->on_focus_changed(true); }
        if (current->focused()) { ElementAutomation::focus_changed(*this); }
    }
    else if (!pointerFocus_) {
        // Tab enters from a window beside or inside this one. It can also still be down after Alt+Tab.
        const auto source = focus_source();
        const bool entered = key_down(VK_TAB) && !handedBack && source && source != hwnd() &&
            GetAncestor(source, GA_ROOT) == GetAncestor(hwnd(), GA_ROOT);
        if (!entered) {
            auto previous = previousFocus_.lock();
            if (previous && tree_.focus_impl(previous.get(), false)) { return; }
            // Nothing had the focus, or what had it cannot take it back. The next key must not
            // press another button. Shown again since, as a popup or a dialog that is kept, the window
            // starts over.
            if (left_ == showing()) { return; }
        }
        tree_.lostFocus_ = {};   // From outside, Tab enters at an end.
        tree_.move_focus(key_down(VK_SHIFT));
    }
}

std::optional<LRESULT> ElementWindow::on_message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (extended_frame() && hwnd() && (message == WM_SETTINGCHANGE || message == WM_THEMECHANGED ||
        message == WM_DWMCOMPOSITIONCHANGED || (message == WM_WINDOWPOSCHANGED &&
            (reinterpret_cast<WINDOWPOS*>(lparam)->flags & (SWP_SHOWWINDOW | SWP_FRAMECHANGED))))) {
        // A settings notification can interrupt measurement or painting.
        if (tree_.traversing_) { request_frame(); }
        else { layout_title_bar(); }
        invalidate();
    }
    if (automation_ && (message == WM_WINDOWPOSCHANGED || message == WM_SHOWWINDOW)) {
        automation_->geometryDirty = true;
        tree_.schedule();
    }
    if (message == WM_GETOBJECT && static_cast<LONG>(lparam) == UiaRootObjectId) { ElementAutomation::attach(*this); }
    if (message == WM_NOTIFY && tooltip_ && tipPlacement_) {
        const auto* header = reinterpret_cast<const NMHDR*>(lparam);
        if (header && header->hwndFrom == tooltip_.get() && header->code == TTN_SHOW) {
            RECT tip{};
            if (GetWindowRect(tooltip_.get(), &tip)) {
                const auto& p = *tipPlacement_;
                const POINT placed = clamp_tooltip(p.work, p.at, p.aboveY, tip.right - tip.left, tip.bottom - tip.top);
                SetWindowPos(tooltip_.get(), nullptr, placed.x, placed.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return TRUE;
            }
        }
    }
    if (message == update_message()) {
        const bool frame = std::exchange(frameRequested_, false);
        if (frame && extended_frame()) { layout_title_bar(); }
        const auto region = tree_.take_dirty_bounds();
        if (!hwnd()) { return 0; }   // Closed by a handler of the layout.
        // A request made while measuring shared the update just consumed.
        if (frameRequested_) { tree_.schedule(); }
        if (region) { invalidate(*region); }
        tree_.place_windows();
        if (!hwnd()) { return 0; }
        if (frame) { UpdateWindow(hwnd()); }
        hand_focus_to_hosted_window();
        refresh_tooltip();
        // UIA callbacks can pump another update. Finish publishing the current peer's
        // snapshot first, then schedule any changes the nested update could not publish.
        if (const auto root = automation_; root && !root->refreshing) {
            root->refreshing = true;
            root->refresh();
            root->refreshing = false;
            if (root->window && root->has_pending()) { tree_.schedule(); }
        }
        return 0;
    }
    if (message == WM_CONTEXTMENU && reinterpret_cast<HWND>(wparam) == hwnd()) {
        if (!enabled()) { return std::nullopt; }
        hide_tooltip();
        // Shift+F10 and the menu key send (-1, -1) instead of a screen position.
        const bool keyboard = lparam == static_cast<LPARAM>(-1) || (LOWORD(lparam) == 0xFFFF && HIWORD(lparam) == 0xFFFF);
        if (!keyboard && extended_frame()) {
            // A custom hit test can close this window, even if it returns HTCLIENT.
            bool closed{};
            const auto guard = on_destroy([&] { closed = true; });
            const auto hit = SendMessageW(hwnd(), WM_NCHITTEST, 0, lparam);
            if (closed) { return 0; }
            if (hit != HTCLIENT) { return std::nullopt; }   // The system menu belongs to Windows.
        }
        const auto handled = keyboard ? tree_.context_menu(std::nullopt)
                                      : tree_.context_menu(pointer_position_from_screen(lparam));
        return handled ? std::optional<LRESULT>{0} : std::nullopt;
    }
    using Kind = PointerEvent::Kind;
    using Button = PointerEvent::Button;
    PointerEvent event{};
    if (auto* editor = dynamic_cast<TextBox*>(tree_.focused()); editor && enabled()) {
        if (auto result = editor->window_message(message, wparam, lparam)) { return result; }
    }
    event.modifiers = LOWORD(wparam);
    event.doubleClick = message == WM_LBUTTONDBLCLK || message == WM_RBUTTONDBLCLK ||
        message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDBLCLK;
    switch (message) {
    case WM_SETCURSOR: {
        if (reinterpret_cast<HWND>(wparam) != hwnd() || LOWORD(lparam) != HTCLIENT || !enabled()) {
            return std::nullopt;
        }
        POINT point{};
        // The live cursor position is unavailable on an inactive desktop.
        const auto position = GetCursorPos(&point) && ScreenToClient(hwnd(), &point)
            ? to_dips(point) : pointer_position_from_screen(GetMessagePos());
        SetCursor(LoadCursorW(nullptr, system_cursor(tree_.cursor_at(position))));
        return TRUE;
    }
    case WM_CHAR: {
        const wchar_t unit = static_cast<wchar_t>(wparam);
        if (!enabled() || !tree_.focused()) {
            pendingSurrogate_ = 0;
            return std::nullopt;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            pendingSurrogate_ = unit;
            surrogateFocus_ = tree_.focusRevision_;
            return 0;
        }
        if (unit >= 0xDC00 && unit <= 0xDFFF) {
            const wchar_t high = std::exchange(pendingSurrogate_, 0);
            if (!high || surrogateFocus_ != tree_.focusRevision_) { return std::nullopt; }
            const wchar_t pair[2]{high, unit};
            return tree_.text_input({pair, 2}) ? std::optional<LRESULT>{0} : std::nullopt;
        }
        pendingSurrogate_ = 0;
        if (unit < L' ' || unit == 0x7F) { return std::nullopt; }
        return tree_.text_input({&unit, 1}) ? std::optional<LRESULT>{0} : std::nullopt;
    }
    case WM_UNICHAR: {
        if (wparam == UNICODE_NOCHAR) { return TRUE; }
        pendingSurrogate_ = 0;
        if (!enabled() || !tree_.focused()) { return 0; }
        if (wparam < 0x20 || wparam == 0x7F || (wparam >= 0xD800 && wparam <= 0xDFFF) || wparam > 0x10FFFF) { return 0; }
        if (wparam < 0x10000) {
            const wchar_t unit = static_cast<wchar_t>(wparam);
            (void)tree_.text_input({&unit, 1});
        } else {
            const auto offset = static_cast<std::uint32_t>(wparam) - 0x10000;
            const wchar_t pair[2]{static_cast<wchar_t>(0xD800 + (offset >> 10)),
                                  static_cast<wchar_t>(0xDC00 + (offset & 0x3FF))};
            (void)tree_.text_input({pair, 2});
        }
        return 0;
    }
    case WM_GETDLGCODE: {
        if (wparam == VK_TAB) {
            const bool backwards = key_down(VK_SHIFT);
            return tree_.next_focus(backwards, !outside_tab_stop(backwards)) ? DLGC_WANTTAB : 0;
        }
        if (!tree_.focused()) { return std::nullopt; }
        return DLGC_WANTARROWS | DLGC_WANTCHARS | ((wparam == VK_RETURN || wparam == VK_ESCAPE) ? DLGC_WANTMESSAGE : 0);
    }
    case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    case WM_KEYDOWN: case WM_KEYUP: {
        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        if (down) { hide_tooltip(); }
        auto* before = tree_.focused();
        const bool handled = enabled() && tree_.key({static_cast<unsigned>(wparam), down,
            key_down(VK_SHIFT), key_down(VK_CONTROL), key_down(VK_MENU), lparam});
        // Keyboard focus that moved to another element shows its tooltip.
        if (down && tree_.focused() != before) { follow_tooltip(tooltip_owner(tree_.focused()), true); }
        if (handled) { return 0; }
        return std::nullopt;
    }
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        hide_tooltip();
        if (!enabled()) { return std::nullopt; }
        event.timeMs = static_cast<std::uint32_t>(GetMessageTime());
        event.kind = Kind::wheel;
        event.position = pointer_position_from_screen(lparam);
        event.wheelDelta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        if (message == WM_MOUSEHWHEEL) {
            event.wheelAxis = layout::Axis::horizontal;
            event.wheelDelta = -event.wheelDelta;
        }
        // Read each time, so a change in Settings applies at once.
        const bool horizontal = message == WM_MOUSEHWHEEL ||
            ((event.modifiers & MK_SHIFT) && !(event.modifiers & MK_CONTROL));
        if (UINT lines = 3; SystemParametersInfoW(horizontal ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &lines, 0)) {
            event.wheelPages = lines == WHEEL_PAGESCROLL;
            event.wheelLines = event.wheelPages ? 0.0f : static_cast<float>(lines);
        }
        return tree_.pointer(event) ? std::optional<LRESULT>{0} : std::nullopt;
    }
    case WM_MOUSEMOVE: event.kind = Kind::move; break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: event.kind = Kind::down; event.button = Button::left; break;
    case WM_LBUTTONUP: event.kind = Kind::up; event.button = Button::left; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: event.kind = Kind::down; event.button = Button::middle; break;
    case WM_MBUTTONUP: event.kind = Kind::up; event.button = Button::middle; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: event.kind = Kind::down; event.button = Button::right; break;
    case WM_RBUTTONUP: event.kind = Kind::up; event.button = Button::right; break;
    case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP:
        event.kind = message == WM_XBUTTONUP ? Kind::up : Kind::down;
        event.button = GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? Button::x1 : Button::x2;
        break;
    default: return std::nullopt;
    }
    if (!enabled()) { return std::nullopt; }
    event.timeMs = static_cast<std::uint32_t>(GetMessageTime());
    event.position = pointer_position(lparam);
    if (event.kind == Kind::down) { hide_tooltip(); }
    // A press takes the keyboard from a window inside this one, unless it lands on an element that
    // keeps out of the focus a press gives.
    tree_.pressFocus_ = takes_focus();
    if (event.kind == Kind::down && event.button == Button::left && tree_.pressFocus_ && !focused() && !tree_.press_keeps_focus(event.position)) {
        if (!hwnd()) { return 0; }
        pointerFocus_ = true;
        const auto reset = wil::scope_exit([&] { pointerFocus_ = false; });
        focus();
    }
    if (!hwnd()) { return 0; }
    const bool handled = tree_.pointer(event);
    if (!hwnd()) { return 0; }
    // While an element holds the pointer Windows asks for no cursor: its shape is kept here, so a
    // drag that leaves the element keeps it.
    if (event.kind == Kind::move && tree_.captured_) { SetCursor(LoadCursorW(nullptr, system_cursor(tree_.cursor_at(event.position)))); }
    if (event.kind == Kind::move) {
        lastPointer_ = event.position;
        follow_tooltip(tooltip_owner(tree_.hovered_), false);
    }
    if (handled) { return event.button == Button::x1 || event.button == Button::x2 ? TRUE : 0; }
    return std::nullopt;
}

void ElementWindow::on_focus_visible(bool) {
    if (auto* focused = tree_.focused()) { focused->invalidate(); }
}

void ElementWindow::on_enabled(bool enabled) {
    focusSaved_ = false;
    if (!enabled) {
        pendingSurrogate_ = 0;
        tree_.release_capture();
        // A window inside the one that is disabled hears of it before it loses the focus.
        if (hwnd() && tree_.focused()) { focusSaved_ = true; save_focus(); }
    }
    if (!hwnd()) { return; }
    sync_ime();
    if (!hwnd()) { return; }
    invalidate();
    if (automation_) { automation_->geometryDirty = true; tree_.schedule(); }
}

void ElementWindow::on_hover(bool inside) {
    if (!inside) {
        tree_.pointer_leave();
        if (!tipKeyboard_) { follow_tooltip(nullptr, false); }
    }
}
void ElementWindow::on_capture_lost() { tree_.release_capture(); }
void ElementWindow::release_graphics_resources() noexcept { tree_.notify_graphics_recreated(); }

}
