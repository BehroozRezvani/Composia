#include <composia/HostedWindow.hpp>
#include <composia/Application.hpp>
#include <composia/ElementWindow.hpp>
#include "ElementAutomation.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <commctrl.h>
#include <stdexcept>

namespace composia {
namespace {
constexpr UINT_PTR subclassId = 0x436F6D70; // 'Comp'

std::optional<RECT> client_rect_in_host(HWND child, HWND host) noexcept {
    RECT actual{};
    if (!GetWindowRect(child, &actual)) { return std::nullopt; }
    SetLastError(0);
    if (!MapWindowPoints(nullptr, host, reinterpret_cast<POINT*>(&actual), 2) && GetLastError() != 0) {
        return std::nullopt;
    }
    return actual;
}

bool holds_focus(HWND window) noexcept {
    const auto focus = GetFocus();
    return focus && (focus == window || IsChild(window, focus));
}

int pixel(double dips, double scale) {
    return static_cast<int>(std::clamp(std::round(dips * scale), double(INT_MIN / 2), double(INT_MAX / 2)));
}

bool key_down(int key) { return (GetKeyState(key) & 0x8000) != 0; }
}

HostedWindow::HostedWindow(HWND window) : window_(window) {
    if (!window || !IsWindow(window) || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD)) {
        throw std::invalid_argument("Expected a child window");
    }
    if (GetWindowThreadProcessId(window, nullptr) != GetCurrentThreadId()) {
        throw std::logic_error("A hosted window must belong to the calling thread");
    }
    DWORD_PTR existing{};
    if (GetWindowSubclass(window, subclass, subclassId, &existing)) {
        throw std::invalid_argument("Window is already hosted");
    }
    THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(window, subclass, subclassId, reinterpret_cast<DWORD_PTR>(this)));
    hostsWindow_ = true;
    set_focusable(true);
    hide();
}

HostedWindow::HostedWindow(Window& window) : HostedWindow(window.hwnd()) {}

HostedWindow::~HostedWindow() {
    if (window_) { RemoveWindowSubclass(window_, subclass, subclassId); }
}

LRESULT CALLBACK HostedWindow::subclass(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR data) noexcept {
    auto* self = reinterpret_cast<HostedWindow*>(data);
    switch (message) {
    case WM_GETDLGCODE: {
        const auto code = DefSubclassProc(hwnd, message, wparam, lparam);
        // Tab the window leaves to the dialog manager continues in the tree's order instead.
        self->tabbing_ = wparam == VK_TAB && !(code & (DLGC_WANTTAB | DLGC_WANTALLKEYS | DLGC_WANTMESSAGE)) &&
            !key_down(VK_CONTROL) && !key_down(VK_MENU) && self->host_window();
        return self->tabbing_ ? code | DLGC_WANTTAB : code;
    }
    case WM_KEYDOWN:
        if (wparam == VK_TAB && self->tabbing_) {
            auto* host = self->host_window();
            auto* app = host ? &host->application() : nullptr;
            try { self->leave(key_down(VK_SHIFT)); }
            catch (...) {
                if (app) { app->report_error(std::current_exception()); }
                else { LOG_CAUGHT_EXCEPTION(); }
            }
            return 0;
        }
        break;
    case WM_CHAR:
        // The character that follows a Tab the tree handled.
        if (wparam == L'\t' && std::exchange(self->tabbing_, false)) { return 0; }
        break;
    case WM_WINDOWPOSCHANGING:
        // Hidden by someone else, or about to be destroyed: before Windows moves the focus.
        if (reinterpret_cast<const WINDOWPOS*>(lparam)->flags & SWP_HIDEWINDOW) { self->hand_back_focus(); }
        break;
    case WM_NCDESTROY: {
        const auto keep = self->tree_ ? self->tree_->reference(self) : nullptr;
        self->lose_focus();
        RemoveWindowSubclass(hwnd, subclass, subclassId);
        self->window_ = nullptr;
        self->hasSettled_ = false;
        ElementAutomation::detach(*self);
        if (self->host_window()) {
            if (auto* p = self->parent()) { ElementAutomation::structure(*p); }
            else { ElementAutomation::structure(*self, true); }
        }
        break;
    }
    }
    return DefSubclassProc(hwnd, message, wparam, lparam);
}

void HostedWindow::place(ElementWindow& host) {
    if (!window_) { return; }
    if (GetParent(window_) != host.hwnd()) {
        throw std::logic_error("A hosted window must be a child of the ElementWindow that hosts its element");
    }
    const bool enable = enabled();
    if ((IsWindowEnabled(window_) != FALSE) != enable) {
        if (!enable) { hand_back_focus(); }
        EnableWindow(window_, enable);
    }
    const auto box = viewport_bounds(), visible = viewport_bounds(true);
    if (visible.width <= 0 || visible.height <= 0) { hide(); return; }
    const double scale = host.scale();
    const RECT r{pixel(box.x, scale), pixel(box.y, scale),
                 pixel(double(box.x) + box.width, scale), pixel(double(box.y) + box.height, scale)};
    const RECT c{pixel(visible.x, scale) - r.left, pixel(visible.y, scale) - r.top,
                 pixel(double(visible.x) + visible.width, scale) - r.left,
                 pixel(double(visible.y) + visible.height, scale) - r.top};
    const bool clip = c.left > 0 || c.top > 0 || c.right < r.right - r.left || c.bottom < r.bottom - r.top;
    // The region goes first, so a window being revealed never shows its clipped part.
    if (clip && (!clipped_ || !EqualRect(&c, &clip_))) {
        wil::unique_hrgn region{CreateRectRgnIndirect(&c)};
        THROW_LAST_ERROR_IF_NULL(region.get());
        THROW_LAST_ERROR_IF(!SetWindowRgn(window_, region.get(), TRUE));
        region.release();
        clip_ = c;
    } else if (!clip && clipped_) {
        THROW_LAST_ERROR_IF(!SetWindowRgn(window_, nullptr, TRUE));
    }
    clipped_ = clip;
    const bool shown = (GetWindowLongPtrW(window_, GWL_STYLE) & WS_VISIBLE) != 0;
    const auto actual = shown ? client_rect_in_host(window_, host.hwnd()) : std::nullopt;
    const bool matched = shown && hasSettled_ && EqualRect(&r, &placed_) != FALSE &&
        actual && EqualRect(&*actual, &settled_) != FALSE;
    if (!shown || !matched) {
        const auto keep = host.elements().reference(this);
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
            SWP_NOZORDER | SWP_NOACTIVATE | (shown ? 0 : SWP_SHOWWINDOW)));
        if (host_window() == &host && window_) {
            placed_ = r;
            if (const auto after = client_rect_in_host(window_, host.hwnd())) {
                settled_ = *after;
                hasSettled_ = true;
            } else {
                hasSettled_ = false;
            }
            if (!shown) {
                if (auto* p = parent()) { ElementAutomation::structure(*p); }
                else { ElementAutomation::structure(*this, true); }
            }
        }
    }
}

bool HostedWindow::take_focus() {
    if (!window_ || !IsWindowVisible(window_) || !IsWindowEnabled(window_)) { return false; }
    SetFocus(window_);
    return holds_focus(window_);
}

void HostedWindow::lose_focus() noexcept {
    // The host may still remember the element that had the focus before a press in this window. In
    // the background this window would have the focus again when the one around it is activated.
    auto* host = host_window();
    const auto focus = host ? host->focus_inside() : nullptr;
    if (focus && (focus == window_ || IsChild(window_, focus))) { host->lose_hosted_focus(*this); }
}

void HostedWindow::hand_back_focus() noexcept {
    lose_focus();
    if (!holds_focus(window_)) { return; }
    if (auto* host = host_window()) { host->handedBack_ = true; }
    SetFocus(GetParent(window_));
}

void HostedWindow::hide() noexcept {
    if (!window_ || !(GetWindowLongPtrW(window_, GWL_STYLE) & WS_VISIBLE)) { return; }
    const auto keep = tree_ ? tree_->reference(this) : nullptr;
    hand_back_focus();
    if (!window_) { return; }
    hasSettled_ = false;
    SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (host_window()) {
        ElementAutomation::detach(*this);
        if (auto* p = parent()) { ElementAutomation::structure(*p); }
        else { ElementAutomation::structure(*this, true); }
    }
}

void HostedWindow::on_detaching() noexcept { hide(); }

bool HostedWindow::leave(bool backwards) {
    auto* host = host_window();
    if (!host || !host->hwnd()) { return false; }
    const auto keep = host->elements().reference(this);
    const Window::DispatchScope dispatch{host};
    auto* next = host->elements().next_focus_from(this, backwards, false);
    if (!*dispatch.alive || host_window() != host || !host->hwnd()) { return false; }
    if (!next) {
        if (const auto outside = host->outside_tab_stop(backwards)) {
            SetFocus(outside);
            return GetFocus() == outside;
        }
        next = host->elements().next_focus_from(this, backwards, true);
        if (!*dispatch.alive || host_window() != host || !host->hwnd()) { return false; }
    }
    return next && next != this && host->focus_element(*next);
}

}
