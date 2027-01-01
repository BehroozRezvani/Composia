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
    require(!GetPropW(handle, L"NonRudeHWND"), "Non-maximized custom frame set NonRudeHWND");
    window.show(SW_MAXIMIZE);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    RECT client{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &client));
    MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(&client), 2);
    require(IsZoomed(handle) && EqualRect(&client, &monitor.rcWork) && hit(0, 0) == HTCLIENT &&
        GetPropW(handle, L"NonRudeHWND") != nullptr,
        "Maximizing left a sizing border, covered the taskbar, or omitted NonRudeHWND");
    require(shape_follows_client(), "The maximized window clipped the wrong part of its client area");
    window.show(SW_RESTORE);
    require(!IsZoomed(handle) && hit(0, 0) == HTTOPLEFT && shape_follows_client() &&
        !GetPropW(handle, L"NonRudeHWND"), "Restoring lost the resize border, shape, or kept NonRudeHWND");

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

int extended(const testing::Options& options) {
    Application app{options.warp};
    Window::Options settings;
    settings.frame = Window::Frame::extended;
    struct Root : Element {
        Root() : Element(ElementLayout{ElementLayout::Kind::stack}) {}
        bool hitDuringPaint{};
        bool on_context_menu(const ContextMenuEvent&) override { return true; }
        void paint(ScopedSurfaceDraw&) override {
            // Asking Windows which window is under a point can send this synchronously.
            const auto hwnd = host_window()->hwnd();
            POINT p{120, 40};
            THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(hwnd, &p));
            SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
            if (!hitDuringPaint) { SendMessageW(hwnd, WM_THEMECHANGED, 0, 0); }
            hitDuringPaint = true;
        }
    };
    struct Host : ElementWindow {
        using ElementWindow::ElementWindow;
        using ElementWindow::on_message;   // Check routing without opening a modal system menu.
    };
    auto root = std::make_shared<Root>();
    auto bar = std::make_shared<Element>();
    auto row = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, layout::Axis::horizontal});
    row->set_hit_testable(false);
    auto command = std::make_shared<Element>();
    command->set_focusable(true);
    command->set_preferred_size({80, 32});
    row->add(command);
    bar->add(row);
    root->add(bar);
    Host window{app, L"Title bar", 540, 240, root, settings};
    const auto handle = window.hwnd();
    require(testing::rejects(E_INVALIDARG, [&] { window.set_shape({}); }) &&
        testing::rejects(E_INVALIDARG, [&] { window.set_title_bar(std::make_shared<Element>()); }),
        "An extended frame accepted a shape or a foreign title bar");
    window.set_title_bar(bar);
    window.elements().set_background(0xeeeeee);
    window.show(SW_SHOWNOACTIVATE);
    const auto hit = [&](LONG x, LONG y) {
        return SendMessageW(handle, WM_NCHITTEST, 0, MAKELPARAM(x, y));
    };
    const auto check = [&] {
        UpdateWindow(handle);
        // The buttons can still answer hit tests until Windows processes the
        // first non-client paint and reports the resulting frame change.
        app.commit();
        THROW_IF_FAILED(DwmFlush());
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { DispatchMessageW(&message); }
        window.rethrow_callback_error();
        const auto metrics = window.title_bar_metrics();
        require(metrics.height > metrics.padding.top && metrics.padding.right > 0, "No room for native caption buttons");
        TITLEBARINFOEX info{};
        info.cbSize = sizeof(info);
        SendMessageW(handle, WM_GETTITLEBARINFOEX, 0, reinterpret_cast<LPARAM>(&info));
        const auto content = window.screen_bounds(*row);
        const auto control = window.screen_bounds(*command);
        const auto middle = (control.top + control.bottom) / 2;
        require(hit((control.left + control.right) / 2, middle) == HTCLIENT &&
            hit(content.right - 10, middle) == HTCAPTION && hit(content.left + 10, content.bottom + 10) == HTCLIENT,
            "A title bar child, drag region or the body took the wrong input");
        require(content.right <= info.rgrect[2].left, "Title bar content overlaps caption buttons");
        const auto menu = [&](LPARAM p) {
            return window.on_message(WM_CONTEXTMENU, reinterpret_cast<WPARAM>(handle), p).has_value();
        };
        require(!menu(MAKELPARAM(content.right - 10, middle)) && menu(MAKELPARAM(control.left + 8, middle)),
            "The application took the system menu or lost a client context menu");
        POINT pixel{(info.rgrect[3].left + info.rgrect[3].right) / 2, middle};
        THROW_IF_WIN32_BOOL_FALSE(ScreenToClient(handle, &pixel));
        const auto& surface = window.composition_target().surface();
        require(!testing::surface_pixel(app, surface, pixel.x, pixel.y).a &&
            testing::surface_pixel(app, surface, 20, pixel.y).a == 255,
            "Opaque title bar content concealed a native caption button or lost its background");
        for (auto [index, code] : {std::pair{2, HTMINBUTTON}, {3, HTMAXBUTTON}, {5, HTCLOSE}}) {
            const auto& rect = info.rgrect[index];
            require(!IsRectEmpty(&rect) && hit((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2) == code,
                "Windows did not handle a native caption button");
        }
    };
    check();
    require(root->hitDuringPaint, "Missing reentrant hit test");
    require(window.elements().focus(command.get()), "Title bar child could not take focus");
    window.show(SW_HIDE);
    window.show(SW_SHOWNOACTIVATE);
    check();
    window.show(SW_MAXIMIZE);
    check();
    require(GetPropW(handle, L"NonRudeHWND") != nullptr, "Maximized extended frame did not set NonRudeHWND");
    // Removing WS_OVERLAPPEDWINDOW leaves WS_MAXIMIZE set. Full screen must
    // still reach past the work area to the bounds of the whole monitor.
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
    const auto zoom = GetWindowLongPtrW(handle, GWL_STYLE);
    const auto place = [&](LONG_PTR style, const RECT& r) {
        SetWindowLongPtrW(handle, GWL_STYLE, style);
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED));
    };
    RECT previous{}, client{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(handle, &previous));
    place(zoom & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW), monitor.rcMonitor);
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &client));
    MapWindowPoints(handle, nullptr, reinterpret_cast<POINT*>(&client), 2);
    require(EqualRect(&client, &monitor.rcMonitor) && !window.title_bar_metrics().height &&
        !GetPropW(handle, L"NonRudeHWND"),
        "Full screen from maximized stopped at the work area or kept NonRudeHWND");
    place(zoom, previous);
    check();
    require(GetPropW(handle, L"NonRudeHWND") != nullptr, "Returning from full screen to maximized lost NonRudeHWND");
    window.show(SW_RESTORE);
    require(!GetPropW(handle, L"NonRudeHWND"), "Restoring an extended frame kept NonRudeHWND");
    app.graphics().recreate();
    check();
    const auto style = GetWindowLongPtrW(handle, GWL_STYLE);
    const auto change = [&](LONG_PTR value) {
        SetWindowLongPtrW(handle, GWL_STYLE, value);
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, 0, 0, 0, 0,
            SWP_FRAMECHANGED | SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    };
    change(style & ~static_cast<LONG_PTR>(WS_CAPTION));
    POINT origin{};
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &origin));
    require(hit(origin.x, origin.y) == HTTOPLEFT, "Removing the caption disabled sizing");
    change(style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
    require(!window.title_bar_metrics().height && hit(origin.x + 240, origin.y + 12) == HTCLIENT,
        "Full screen retained the caption");
    change(style);
    check();
    root->remove(*bar);
    std::weak_ptr<Element> released = bar;
    bar.reset();
    require(released.expired(), "The window kept the title bar alive");
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, 0, 0, 580, 280, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    origin = {};
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(handle, &origin));
    require(hit(origin.x + 100, origin.y + MulDiv(20, window.dpi(), 96)) == HTCAPTION,
        "Removing the title bar left no drag region");
    window.set_title_bar({});
    window.set_frame_hit_test([&](layout::Point) {
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(handle));
        return HTCLIENT;
    });
    SendMessageW(handle, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(handle), MAKELPARAM(origin.x + 150, origin.y + 80));
    require(!window.hwnd(), "Context-menu hit test did not close the window");
    window.rethrow_callback_error();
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
    const auto borderlessStyle = static_cast<DWORD>(GetWindowLongPtrW(window.hwnd(), GWL_STYLE));
    require((borderlessStyle & (WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU)) == (WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU) &&
            (borderlessStyle & (WS_CAPTION | WS_THICKFRAME)) == 0,
        "Unowned Frame::borderless missed taskbar minimize/system-menu styles or gained a caption/sizing border");
    {
        auto ownedSettings = settings;
        ownedSettings.owner = native.hwnd();
        ElementWindow ownedBorderless{app, L"Owned borderless", 160, 80, std::make_shared<Element>(), ownedSettings};
        const auto ownedStyle = static_cast<DWORD>(GetWindowLongPtrW(ownedBorderless.hwnd(), GWL_STYLE));
        require((ownedStyle & WS_POPUP) != 0 && (ownedStyle & (WS_MINIMIZEBOX | WS_SYSMENU | WS_CAPTION | WS_THICKFRAME)) == 0,
            "Owned Frame::borderless gained unexpected taskbar/caption styles");
    }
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
    // Plain Frame::borderless also toggles NonRudeHWND on maximize/restore, without overwriting an app-owned property.
    require(!GetPropW(window.hwnd(), L"NonRudeHWND"), "Restored borderless window set NonRudeHWND");
    window.show(SW_MAXIMIZE);
    require(GetPropW(window.hwnd(), L"NonRudeHWND") != nullptr, "Maximized borderless window did not set NonRudeHWND");
    window.show(SW_RESTORE);
    require(!GetPropW(window.hwnd(), L"NonRudeHWND"), "Restoring borderless window kept NonRudeHWND");
    const auto appMarker = reinterpret_cast<HANDLE>(2);
    THROW_IF_WIN32_BOOL_FALSE(SetPropW(window.hwnd(), L"NonRudeHWND", appMarker));
    window.show(SW_MAXIMIZE);
    window.show(SW_RESTORE);
    require(GetPropW(window.hwnd(), L"NonRudeHWND") == appMarker, "Window cleared an application-managed NonRudeHWND property");
    (void)RemovePropW(window.hwnd(), L"NonRudeHWND");
    // Replacing NonRudeHWND while maximized must also be preserved on restore.
    window.show(SW_MAXIMIZE);
    require(GetPropW(window.hwnd(), L"NonRudeHWND") == reinterpret_cast<HANDLE>(TRUE), "Maximized borderless window did not install NonRudeHWND");
    THROW_IF_WIN32_BOOL_FALSE(SetPropW(window.hwnd(), L"NonRudeHWND", appMarker));
    window.show(SW_RESTORE);
    require(GetPropW(window.hwnd(), L"NonRudeHWND") == appMarker, "Restore removed an application replacement of NonRudeHWND");
    (void)RemovePropW(window.hwnd(), L"NonRudeHWND");
    // Destructor-driven teardown while maximized must clear Composia's NonRudeHWND yet preserve an app replacement.
    for (const bool replace : {false, true}) {
        HANDLE propOnDestroy = reinterpret_cast<HANDLE>(-1);
        bool sawDestroy{};
        auto maxWin = std::make_unique<ElementWindow>(app, L"Maximized teardown", 240, 120, std::make_shared<Element>(), settings);
        const HWND maxHwnd = maxWin->hwnd();
        maxWin->show(SW_MAXIMIZE);
        require(GetPropW(maxHwnd, L"NonRudeHWND") == reinterpret_cast<HANDLE>(TRUE), "Maximized window did not set NonRudeHWND");
        if (replace) { THROW_IF_WIN32_BOOL_FALSE(SetPropW(maxHwnd, L"NonRudeHWND", appMarker)); }
        struct DestroyObserver {
            HWND target{};
            HANDLE* propOut{};
            bool* saw{};
            static DestroyObserver*& active() noexcept { static DestroyObserver* current{}; return current; }
            static LRESULT CALLBACK proc(int code, WPARAM wparam, LPARAM lparam) {
                auto* self = active();
                if (code == HC_ACTION && self) {
                    const auto& msg = *reinterpret_cast<const CWPSTRUCT*>(lparam);
                    if (msg.hwnd == self->target && msg.message == WM_NCDESTROY) {
                        *self->saw = true;
                        *self->propOut = GetPropW(msg.hwnd, L"NonRudeHWND");
                        if (*self->propOut) { RemovePropW(msg.hwnd, L"NonRudeHWND"); }
                    }
                }
                return CallNextHookEx(nullptr, code, wparam, lparam);
            }
        } observer{maxHwnd, &propOnDestroy, &sawDestroy};
        DestroyObserver::active() = &observer;
        const auto hook = SetWindowsHookExW(WH_CALLWNDPROC, &DestroyObserver::proc, nullptr, GetCurrentThreadId());
        THROW_LAST_ERROR_IF_NULL(hook);
        const auto unhook = wil::scope_exit([&] { UnhookWindowsHookEx(hook); DestroyObserver::active() = nullptr; });
        maxWin.reset();
        require(sawDestroy && propOnDestroy == (replace ? appMarker : nullptr),
            "Destructor teardown of a maximized custom frame left Composia's NonRudeHWND or removed an app replacement");
    }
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
    return testing::run(argc, argv, {{"frame", frame}, {"extended", extended}, {"transparent", transparent}, {"backdrop", backdrop}});
}
