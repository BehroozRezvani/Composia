#include <composia/ElementWindow.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include "support/TestSupport.hpp"
#include <array>
#include <cmath>
#include <dwmapi.h>

using namespace composia;
using testing::require;

namespace {
void check_frame(HWND hwnd, Window::Border border, DWM_WINDOW_CORNER_PREFERENCE corners) {
    // Some versions of DWM accept a border colour but cannot read it back.
    COLORREF color{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &color, sizeof(color)))) {
        require((color == DWMWA_COLOR_NONE) == (border == Window::Border::none), "Unexpected window border preference");
    }
    DWM_WINDOW_CORNER_PREFERENCE actual{};
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &actual, sizeof(actual)))) {
        require(actual == corners, "The corner preference did not reach DWM");
    }
}

int frame(const testing::Options& options) {
    Application app{options.warp};
    Window::Options settings;
    settings.content = Window::Content::composition;
    settings.frame = Window::Frame::resizable_borderless;
    Window window{app, L"Workspace", 480, 240, settings};
    Window standard{app, L"Ordinary frame", 240, 120};
    require(testing::rejects(E_INVALIDARG, [&] { standard.set_frame_hit_test({}); }) &&
        testing::rejects(E_INVALIDARG, [&] { standard.set_shape({}); }), "A standard frame accepted a custom region");
    const auto handle = window.hwnd();
    check_frame(handle, Window::Border::system, DWMWCP_DEFAULT);
    const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    require((style & WS_THICKFRAME) && (style & WS_MAXIMIZEBOX) && (style & WS_SYSMENU),
        "A resizable frame lost its sizing or system commands");
    const auto size = window.client_pixels();
    require(size.cx == MulDiv(480, window.dpi(), 96) && size.cy == MulDiv(240, window.dpi(), 96),
        "The native frame changed the requested size");
    const auto hit = [&](LONG x, LONG y) {
        POINT point{x, y};
        THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &point));
        return SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y));
    };
    // Screen coordinates can be negative on monitors above or to the left of the primary.
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, -size.cx, -size.cy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
    unsigned tests{};
    window.set_frame_hit_test([&](layout::Point p) {
        ++tests;
        return p.y < 40 ? HTCAPTION : HTCLIENT;
    });
    const auto moved = window.client_pixels();
    const auto x = moved.cx - 1, y = moved.cy - 1;
    require(hit(0, 0) == HTTOPLEFT && hit(x, 0) == HTTOPRIGHT && hit(0, y) == HTBOTTOMLEFT && hit(x, y) == HTBOTTOMRIGHT &&
        hit(0, y / 2) == HTLEFT && hit(x, y / 2) == HTRIGHT && hit(x / 2, 0) == HTTOP && hit(x / 2, y) == HTBOTTOM &&
        hit(-1, 0) == HTNOWHERE && !tests, "A resize edge, corner or outside point reached the caption");
    require(hit(x / 2, MulDiv(36, window.dpi(), 96)) == HTCAPTION && hit(x / 2, y / 2) == HTCLIENT,
        "The caption did not follow client DIPs");
    window.set_frame_hit_test([&](layout::Point) {
        window.set_frame_hit_test({});
        return HTCAPTION;
    });
    require(hit(x / 2, y / 2) == HTCAPTION && hit(x / 2, y / 2) == HTCLIENT, "Replacing a frame hit test failed");

    window.center_on(GetDesktopWindow());
    const auto shape_follows_client = [&] {
        RECT box{}, shape{};
        POINT origin{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(handle, &box));
        THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &origin));
        return GetWindowRgnBox(handle, &shape) == SIMPLEREGION &&
            shape.left == origin.x - box.left && shape.top == origin.y - box.top;
    };
    window.set_shape(std::array{layout::Rect{0, 0, 180, 90}});
    window.show(SW_MAXIMIZE);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    RECT client{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &client));
    MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(&client), 2);
    require(IsZoomed(handle) && EqualRect(&client, &monitor.rcWork) && hit(0, 0) == HTCLIENT,
        "Maximizing left a sizing border or covered the taskbar");
    require(shape_follows_client(), "The maximized window clipped the wrong part of its client area");
    window.show(SW_RESTORE);
    require(!IsZoomed(handle) && hit(0, 0) == HTTOPLEFT && shape_follows_client(), "Restoring lost the resize border or shape");

    // Full screen removes the sizing style. The outer pixels belong to the content until it returns.
    const auto resizable = GetWindowLongPtrW(handle, GWL_STYLE);
    SetWindowLongPtrW(handle, GWL_STYLE, resizable & ~WS_THICKFRAME);
    window.set_frame_hit_test([](layout::Point p) { return p.x < 40 ? HTCAPTION : HTCLIENT; });
    const auto full = window.client_pixels();
    require(hit(0, 0) == HTCAPTION && hit(0, full.cy - 1) == HTCAPTION && hit(full.cx - 1, 0) == HTCLIENT &&
        hit(full.cx - 1, full.cy / 2) == HTCLIENT && hit(full.cx / 2, full.cy - 1) == HTCLIENT && hit(-1, 0) == HTNOWHERE,
        "A window without the sizing style kept its resize edges");
    SetWindowLongPtrW(handle, GWL_STYLE, resizable);
    require(hit(0, 0) == HTTOPLEFT, "The sizing style did not bring the resize edges back");
    window.rethrow_callback_error();

    require(testing::rejects(E_INVALIDARG, [&] { Window child{app, L"Child", 64, 64, settings, handle}; }),
        "A child accepted a custom frame");
    settings.style = WS_POPUP;
    require(testing::rejects(E_INVALIDARG, [&] { Window mixed{app, L"Mixed", 64, 64, settings}; }),
        "A raw style silently replaced a custom frame");
    THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(handle));
    const auto closed = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    require(testing::rejects(closed, [&] { window.set_frame_hit_test({}); }) &&
        testing::rejects(closed, [&] { window.set_shape({}); }), "A closed window accepted a custom region");
    return 0;
}

int backdrop(const testing::Options& options) {
    Application app{options.warp};
    Window native{app, L"Native content", 240, 120};
    require(!native.set_backdrop(Window::Backdrop::mica), "A redirection bitmap concealed the backdrop");
    Window::Options settings;
    settings.frame = Window::Frame::borderless;
    settings.shadow = true;
    settings.corners = Window::Corners::round_small;
    ElementWindow window{app, L"Material", 240, 120, std::make_shared<Element>(), settings};
    check_frame(window.hwnd(), Window::Border::system, DWMWCP_ROUNDSMALL);
    const auto check = [&](Window::Backdrop backdrop, DWM_SYSTEMBACKDROP_TYPE expected) {
        const bool applied = window.set_backdrop(backdrop);
        DWM_SYSTEMBACKDROP_TYPE actual{};
        if (SUCCEEDED(DwmGetWindowAttribute(window.hwnd(), DWMWA_SYSTEMBACKDROP_TYPE, &actual, sizeof(actual)))) {
            require(applied && actual == expected, "The backdrop did not reach DWM");
        }
    };
    check(Window::Backdrop::mica, DWMSBT_MAINWINDOW);
    check(Window::Backdrop::acrylic, DWMSBT_TRANSIENTWINDOW);
    check(Window::Backdrop::none, DWMSBT_NONE);
    Window child{app, L"Pane", 40, 20, window.hwnd()};
    settings.frame = Window::Frame::standard;
    require(testing::rejects(E_INVALIDARG, [&] { Window pane{app, L"Pane", 40, 20, settings, window.hwnd()}; }),
        "A child accepted top-level frame effects");
    Window::Options hidden;
    hidden.border = Window::Border::none;
    require(testing::rejects(E_INVALIDARG, [&] { Window pane{app, L"Pane", 40, 20, hidden, window.hwnd()}; }),
        "A child accepted a border preference");
    require(testing::rejects(E_INVALIDARG, [&] { (void)child.set_backdrop(Window::Backdrop::mica); }),
        "A child accepted a system backdrop");
    THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
    require(testing::rejects(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE),
        [&] { (void)window.set_backdrop(Window::Backdrop::none); }), "A closed window accepted a backdrop");
    return 0;
}

class Swatch final : public Element {
    void paint(ScopedSurfaceDraw& draw) override {
        draw.context()->FillRectangle({40, 0, 80, 100}, draw.solid_brush(0xff0000, 0.5f));
    }
};

int transparent(const testing::Options& options) {
    Application app{options.warp};
    for (auto kind : {Window::Frame::borderless, Window::Frame::resizable_borderless}) {
        Window::Options settings;
        settings.frame = kind;
        settings.border = Window::Border::none;
        settings.corners = Window::Corners::round;
        ElementWindow window{app, L"Swatch", 240, 100, std::make_shared<Swatch>(), settings};
        const auto handle = window.hwnd();
        check_frame(handle, Window::Border::none, DWMWCP_ROUND);
        require(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP, "The frame lost composition");
        if (kind == Window::Frame::borderless) {
            const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
            require((style & WS_POPUP) && !(style & (WS_CAPTION | WS_THICKFRAME)), "The fixed window kept a frame");
        }
        window.show(SW_SHOWNOACTIVATE);
        const auto check = [&] {
            UpdateWindow(handle);
            window.rethrow_callback_error();
            const auto pixel = [&](int x) {
                return testing::surface_pixel(app, window.composition_target().surface(),
                    MulDiv(x, window.dpi(), 96), MulDiv(20, window.dpi(), 96));
            };
            const auto half = pixel(60);
            require(!pixel(20).a && std::abs(half.a - 128) <= 1 && half.r == half.a && !half.b && !half.g,
                "The frame filled a transparent gap or changed premultiplied alpha");
        };
        check();
        app.graphics().recreate();
        check();

        const std::array areas{layout::Rect{0, 0, 40, 60}, layout::Rect{80, 0, 40, 60}};
        window.set_shape(areas);
        wil::unique_hrgn region{CreateRectRgn(0, 0, 0, 0)};
        const auto inside = [&](int x) { return PtInRegion(region.get(), MulDiv(x, window.dpi(), 96), 10); };
        require(GetWindowRgn(handle, region.get()) == COMPLEXREGION && inside(20) && !inside(60) && inside(100),
            "The window shape filled the gap between two rectangles");
        require(testing::rejects(E_INVALIDARG, [&] { window.set_shape(std::array{layout::Rect{0, 0, -1, 1}}); }) &&
            GetWindowRgn(handle, region.get()) == COMPLEXREGION, "A failed shape change lost the previous shape");
        window.set_shape({});
        require(GetWindowRgn(handle, region.get()) == ERROR, "Clearing the shape left a region");
    }
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"frame", frame}, {"transparent", transparent}, {"backdrop", backdrop}});
}
