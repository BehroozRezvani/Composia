#include <composia/Window.hpp>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>

namespace composia {
namespace {
int top_border(UINT dpi) {
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

int caption_height(HWND handle) {
    // The extended margin includes the invisible top of a maximized frame.
    const auto dots = GetDpiForWindow(handle);
    return GetSystemMetricsForDpi(SM_CYCAPTION, dots) + top_border(dots) * (IsZoomed(handle) ? 2 : 1) + 1;
}

bool caption(HWND handle) {
    return (GetWindowLongPtrW(handle, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
}
}

void Window::extend_frame(HWND handle) const {
    const MARGINS margins{0, 0, caption(handle) ? caption_height(handle) : 0, 0};
    // A compositor restart must not interrupt a DPI change.
    LOG_IF_FAILED(DwmExtendFrameIntoClientArea(handle, &margins));
}

Window::TitleBarMetrics Window::title_bar_metrics() const {
    if (!extended_frame()) { return {}; }
    const auto handle = require_hwnd();
    if (frame_->metrics) { return *frame_->metrics; }
    if (!caption(handle)) { return {}; }
    const auto dots = dpi();
    const auto factor = scale();
    const int border = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dots);
    const bool sizing = GetWindowLongPtrW(handle, GWL_STYLE) & WS_THICKFRAME;
    const int edge = sizing && !IsZoomed(handle) ? GetSystemMetricsForDpi(SM_CXSIZEFRAME, dots) + border : 0;
    const int top = sizing ? top_border(dots) : 0;
    // Before the first show or while minimized DWM can return an empty rectangle.
    // Only use its size: its position can still reflect the previous window width.
    RECT buttons{};
    int width = 3 * MulDiv(46, dots, 96);
    int height = caption_height(handle);
    if (IsWindowVisible(handle) && !IsIconic(handle) &&
        SUCCEEDED(DwmGetWindowAttribute(handle, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons))) &&
        !IsRectEmpty(&buttons)) {
        width = std::max<int>(width, buttons.right - buttons.left);
        height = std::max<int>(height, buttons.bottom - buttons.top);
    }
    return frame_->metrics.emplace(TitleBarMetrics{height / factor,
        {edge / factor, top / factor, (width + edge) / factor, 0}});
}

void Window::set_frame_hit_test(FrameHitTest hit) {
    (void)require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !frame_);
    frame_->hit = hit ? std::make_shared<FrameHitTest>(std::move(hit)) : nullptr;
}

LRESULT Window::frame_hit(HWND handle, LPARAM position) const {
    POINT point{static_cast<short>(LOWORD(position)), static_cast<short>(HIWORD(position))};
    THROW_IF_WIN32_BOOL_FALSE(ScreenToClient(handle, &point));
    RECT box{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &box));
    if (!PtInRect(&box, point)) { return HTNOWHERE; }
    // Full screen takes the sizing style away from a window, and the edges with it.
    if (frame_->resizable && (GetWindowLongPtrW(handle, GWL_STYLE) & WS_THICKFRAME) && !IsZoomed(handle)) {
        const auto dots = dpi();
        const auto extra = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dots);
        const auto width = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dots) + extra;
        const auto height = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dots) + extra;
        const bool left = point.x < width, right = point.x >= box.right - width;
        if (point.y < height) { return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP; }
        if (point.y >= box.bottom - height) { return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM; }
        if (left || right) { return left ? HTLEFT : HTRIGHT; }
    }
    if (frame_->extended && !caption(handle)) { return HTCLIENT; }
    // The test can replace itself, or close the window.
    const auto hit = frame_->hit;
    if (hit) { return (*hit)(to_dips(point)); }
    return frame_->extended && point.y < caption_height(handle) ? HTCAPTION : HTCLIENT;
}

// Windows needs HTMAXBUTTON to offer Snap Layouts, but the application draws and activates
// the button like any other. Once pressed, capture delivers client messages as usual.
void Window::translate_caption_input(HWND handle, UINT& message, WPARAM& wparam, LPARAM& lparam) {
    if (message >= WM_MOUSEMOVE && message <= WM_MBUTTONDBLCLK) { frame_->overMaximize = false; return; }
    if (message == WM_NCMOUSELEAVE || (message == WM_NCMOUSEMOVE && wparam != HTMAXBUTTON)) {
        if (std::exchange(frame_->overMaximize, false)) { update_hover(false); }
        return;
    }
    if (wparam != HTMAXBUTTON || message < WM_NCMOUSEMOVE || message > WM_NCLBUTTONDBLCLK) { return; }
    if (!frame_->overMaximize) {
        TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT, handle, 0};
        frame_->overMaximize = TrackMouseEvent(&track) != FALSE;
    }
    POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
    THROW_IF_WIN32_BOOL_FALSE(ScreenToClient(handle, &point));
    message = WM_MOUSEMOVE + (message - WM_NCMOUSEMOVE);
    wparam = message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ? MK_LBUTTON : 0;
    lparam = MAKELPARAM(point.x, point.y);
}

void Window::set_shape(std::span<const layout::Rect> rectangles) {
    (void)require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !frame_ || frame_->extended);
    if (std::ranges::equal(frame_->shape, rectangles)) { return; }
    std::vector<layout::Rect> previous{rectangles.begin(), rectangles.end()};
    previous.swap(frame_->shape);
    try { apply_shape(); }
    catch (...) { previous.swap(frame_->shape); throw; }
}

void Window::apply_shape() {
    const auto handle = require_hwnd();
    const bool maximized = IsZoomed(handle) != FALSE;
    wil::unique_hrgn region;
    if (!frame_->shape.empty()) {
        const auto factor = static_cast<double>(dpi()) / 96;
        const auto pixel = [factor](double value) {
            const auto rounded = std::round(value * factor);
            // GDI regions use signed 27-bit coordinates.
            THROW_HR_IF(E_INVALIDARG, !std::isfinite(rounded) || rounded < -(1 << 26) || rounded >= (1 << 26));
            return static_cast<int>(rounded);
        };
        for (const auto& r : frame_->shape) {
            THROW_HR_IF(E_INVALIDARG, r.width <= 0 || r.height <= 0);
            wil::unique_hrgn part{CreateRectRgn(pixel(r.x), pixel(r.y),
                pixel(double(r.x) + r.width), pixel(double(r.y) + r.height))};
            THROW_LAST_ERROR_IF_NULL(part.get());
            if (!region) { region = std::move(part); }
            else { THROW_LAST_ERROR_IF(CombineRgn(region.get(), region.get(), part.get(), RGN_OR) == ERROR); }
        }
        // A window region starts at the outer corner, including the invisible sizing frame
        // outside the work area when maximized.
        if (maximized) {
            RECT box{};
            POINT origin{};
            THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(handle, &box));
            THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &origin));
            THROW_LAST_ERROR_IF(OffsetRgn(region.get(), origin.x - box.left, origin.y - box.top) == ERROR);
        }
    }
    // The frame is still the one before while a size is prepared. WM_SIZE follows.
    frame_->shapePending = next_.has_value();
    if (next_) { return; }
    // SetWindowRgn can send sizing messages before it returns.
    const auto previous = std::exchange(frame_->shapeMaximized, maximized);
    if (!SetWindowRgn(handle, region.get(), TRUE)) {
        frame_->shapeMaximized = previous;
        THROW_LAST_ERROR();
    }
    region.release();   // Windows owns it from here.
}

}
