#include <composia/Application.hpp>
#include <composia/Button.hpp>
#include <composia/NativeControl.hpp>
#include "support/TestSupport.hpp"
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

// Window and application lifetime: several top-level windows, closed windows and parents, the
// message loop's exit code, and errors escaping message handlers.
using namespace composia;
using testing::require;

namespace {
constexpr UINT actionMessage = WM_APP + 1;
const HRESULT invalidHandle = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);

class TestWindow final : public Window {
public:
    explicit TestWindow(Application& app) : Window(app, L"Window lifetime test", 320, 240) {}
    std::function<void()> action;
    std::function<void()> timer;
    std::function<void()> paint;
    std::function<void()> moved;
    std::function<void()> recreated;
    bool dispatchedAfterClose{};

private:
    void on_graphics_recreated() override { if (recreated) { recreated(); } }
    void on_paint() override { if (paint) { paint(); } }
    std::optional<LRESULT> on_message(UINT message, WPARAM, LPARAM) override {
        if (!hwnd()) { dispatchedAfterClose = true; }
        if (message == actionMessage && action) { action(); return 0; }
        if (message == WM_TIMER && timer) { timer(); return 0; }
        if (message == WM_WINDOWPOSCHANGED && moved) { moved(); }
        return std::nullopt;
    }
};

int closed_window(const testing::Options&) {
    Application app{true};
    // Each signal can close the HWND before the message reaches the application.
    for (const auto message : {WM_LBUTTONDOWN, WM_SETFOCUS, WM_ENABLE, WM_CANCELMODE}) {
        TestWindow window{app};
        const auto close = [&] { THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd())); };
        auto hover = window.on_hover_changed([&](bool inside) { if (inside && message == WM_LBUTTONDOWN) { close(); } });
        auto focus = window.on_focus_changed([&](bool focused) { if (focused && message == WM_SETFOCUS) { close(); } });
        auto enabled = window.on_enabled_changed([&](bool value) { if (!value && message == WM_ENABLE) { close(); } });
        auto capture = window.on_pointer_capture_lost(close);
        if (message == WM_CANCELMODE) { window.capture_pointer(); }
        if (message == WM_ENABLE) { window.set_enabled(false); }
        else { SendMessageW(window.hwnd(), message, 0, MAKELPARAM(5, 5)); }
        window.rethrow_callback_error();
        require(!window.hwnd() && !window.dispatchedAfterClose, "A closed window received the interrupted message");
    }
    {
        TestWindow window{app};
        window.show(SW_SHOWNOACTIVATE);
        window.paint = [&] {
            require(window.paint_rect().has_value(), "The paint did not start with an update rectangle");
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        };
        window.invalidate();
        SendMessageW(window.hwnd(), WM_PAINT, 0, 0);
        window.rethrow_callback_error();
        require(!window.hwnd() && !window.paint_rect(), "A window closed during paint retained its paint rectangle");
        TestWindow other{app};
        app.update(other, [] {});  // A surviving wrapper must not keep the application in a paint.
    }
    {
        auto window = std::make_unique<TestWindow>(app);
        const auto handle = window->hwnd();
        auto destroy = window->on_destroy([&] { window.reset(); });
        DestroyWindow(handle);
        require(!window && !IsWindow(handle), "Destroy notification did not release the window");
    }
    {
        TestWindow window{app};
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        require(!window.hwnd() && window.dpi() == 0 && window.scale() == 1.0f, "Destroyed HWND was retained");
        require(!window.focused() && !window.enabled() && !window.hovered(), "A destroyed window reported live state");
        const auto rejects = [&](auto&& operation) { return testing::rejects(invalidHandle, operation); };
        require(rejects([&] { window.invalidate(); }), "Closed window accepted invalidation");
        require(rejects([&] { window.invalidate({0, 0, 10, 10}); }), "Closed window accepted area invalidation");
        require(rejects([&] { window.show(); }), "Closed window accepted showing");
        require(rejects([&] { window.set_bounds({0, 0, 100, 100}); }), "Closed window accepted bounds");
        require(rejects([&] { (void)window.client_pixels(); }), "Closed window returned client pixels");
        require(rejects([&] { (void)window.client_bounds(); }), "Closed window returned client bounds");
        require(rejects([&] { window.focus(); }), "Closed window accepted focus");
        require(rejects([&] { window.set_enabled(false); }), "Closed window accepted an enabled-state change");
        require(rejects([&] { window.capture_pointer(); }), "Closed window captured the pointer");
        require(rejects([&] { window.set_minimum_size({100, 100}); }), "Closed window accepted a minimum size");
        require(rejects([&] { window.center_on(GetDesktopWindow()); }), "Closed window accepted center_on");
        window.release_pointer();  // Harmless without a capture.
        require(app.run() == 0, "A closed window kept the application running");
    }
    app.close();
    // Constructing a window after shutdown, or unwinding after CreateWindowExW when a late
    // constructor step fails, must not dispatch WM_DESTROY into destroyed Window members.
    {
        struct HookState {
            Application* app{};
            bool closeOnCreate{};
            bool closed{};
            HWND hwnd{};
            unsigned creates{};
            unsigned destroys{};
            bool userDataOnDestroy{};
            std::exception_ptr error{};
        };
        static HookState* state{};
        const auto runWithHook = [&](Application& target, bool closeOnCreate) {
            HookState local{&target, closeOnCreate};
            state = &local;
            const auto resetState = wil::scope_exit([] { state = nullptr; });
            wil::unique_hhook hook{SetWindowsHookExW(WH_CALLWNDPROC, [](int code, WPARAM wparam, LPARAM lparam) -> LRESULT {
                if (code == HC_ACTION && state) {
                    const auto& msg = *reinterpret_cast<const CWPSTRUCT*>(lparam);
                    if (msg.message == WM_CREATE && !state->hwnd) {
                        wchar_t className[32]{};
                        if (GetClassNameW(msg.hwnd, className, static_cast<int>(std::size(className))) &&
                            std::wstring_view{className} == L"Composia.Window" &&
                            GetWindowLongPtrW(msg.hwnd, GWLP_USERDATA) != 0) {
                            state->hwnd = msg.hwnd;
                            ++state->creates;
                            if (state->closeOnCreate && !state->closed) {
                                state->closed = true;
                                try { state->app->close(); }
                                catch (...) { state->error = std::current_exception(); }
                            }
                        }
                    } else if (msg.message == WM_DESTROY && msg.hwnd == state->hwnd) {
                        ++state->destroys;
                        if (GetWindowLongPtrW(msg.hwnd, GWLP_USERDATA) != 0) { state->userDataOnDestroy = true; }
                    }
                }
                return CallNextHookEx(nullptr, code, wparam, lparam);
            }, nullptr, GetCurrentThreadId())};
            THROW_LAST_ERROR_IF_NULL(hook.get());
            require(testing::throws<std::logic_error>([&] { Window rejected{target, L"Rejected", 100, 100}; }),
                "Window construction did not throw on a closed Application");
            if (local.error) { std::rethrow_exception(local.error); }
            return local;
        };
        const auto afterClose = runWithHook(app, false);
        require(!afterClose.creates && !afterClose.destroys && !afterClose.userDataOnDestroy,
            "Closed Application created an HWND or ran WM_DESTROY into Window::window_proc");
        Application closing{true};
        const auto unwound = runWithHook(closing, true);
        require(unwound.creates == 1 && unwound.closed && unwound.destroys == 1 && !unwound.userDataOnDestroy,
            "Constructor rollback left GWLP_USERDATA set during WM_DESTROY");
    }
    return 0;
}

int closed_parent(const testing::Options&) {
    Application app{true};
    {
        TestWindow parent{app};
        Button button{parent, L"Child"};
        require(!button.top_level() && GetParent(button.hwnd()) == parent.hwnd(), "Button was not created as a child");
        require(&button.application() == &app, "The child does not report its application");
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(parent.hwnd()));
        require(!parent.hwnd() && !button.hwnd() && !button.enabled(), "Parent destruction left a live child");
        const auto rejects = [&](auto&& operation) { return testing::rejects(invalidHandle, operation); };
        require(rejects([&] { button.invalidate(); }), "Destroyed child accepted invalidation");
        require(rejects([&] { button.set_enabled(true); }), "Destroyed child accepted an enabled-state change");
        require(rejects([&] { button.invoke(); }), "Destroyed child accepted invocation");
        require(rejects([&] { Button orphan{parent, L"Orphan"}; }), "Button accepted a destroyed parent");
        require(app.run() == 0, "Rejected child creation left a top-level window");
    }
    app.close();
    return 0;
}

int secondary_close(const testing::Options&) {
    Application app{true};
    TestWindow primary{app};
    TestWindow secondary{app};
    require(primary.top_level() && secondary.top_level(), "Windows without a parent are not top-level");
    bool primaryClosed = false;
    primary.timer = [&] {
        KillTimer(primary.hwnd(), 1);
        primaryClosed = true;
        DestroyWindow(primary.hwnd());
    };
    THROW_LAST_ERROR_IF(SetTimer(primary.hwnd(), 1, 40, nullptr) == 0);
    THROW_IF_WIN32_BOOL_FALSE(PostMessageW(secondary.hwnd(), WM_CLOSE, 0, 0));
    require(app.run() == 0, "Unexpected exit code");
    require(primaryClosed, "Closing a secondary window terminated the application");
    return 0;
}

int secondary_error(const testing::Options&) {
    Application app{true};
    TestWindow primary{app};
    TestWindow secondary{app};
    TestWindow closing{app}, sibling{app};
    unsigned notified{}, stale{};
    primary.recreated = [] { throw std::runtime_error("graphics callback error"); };
    secondary.recreated = [&] { ++notified; throw std::logic_error("later failure"); };
    closing.recreated = [&] {
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(sibling.hwnd()));
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(closing.hwnd()));
    };
    sibling.recreated = [&] { ++stale; };
    require(testing::throws<std::runtime_error>([&] { app.graphics().recreate(); }) &&
            !closing.hwnd() && !sibling.hwnd() && notified == 1 && !stale, "Recovery lost the first error or notified the wrong windows");

    secondary.action = [] { throw std::runtime_error("secondary callback error"); };
    THROW_IF_WIN32_BOOL_FALSE(PostMessageW(secondary.hwnd(), actionMessage, 0, 0));
    bool propagated = false;
    try { (void)app.run(); }
    catch (const std::runtime_error& error) { propagated = std::string_view(error.what()) == "secondary callback error"; }
    require(propagated, "The secondary window's exception was not propagated");
    return 0;
}

// WM_QUIT ends the loop with its exit code while windows are still open.
int quit_code(const testing::Options&) {
    Application app{true};
    {
        TestWindow window{app};
        window.action = [] { PostQuitMessage(7); };
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), actionMessage, 0, 0));
        require(app.run() == 7, "run() did not return the WM_QUIT exit code");
        require(window.hwnd() != nullptr, "WM_QUIT destroyed the window");
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_CLOSE, 0, 0));
        require(app.run() == 0, "The loop did not resume after WM_QUIT");
    }
    app.close();
    return 0;
}

// An exception from a handler that ran outside the loop, such as a paint forced by UpdateWindow,
// stays with the window for rethrow_callback_error, and reaches the application's run().
int callback_rethrow(const testing::Options&) {
    Application app{true};
    {
        TestWindow window{app};
        window.rethrow_callback_error();  // Nothing failed yet.
        window.paint = [] { throw std::runtime_error("paint failure"); };
        window.show(SW_SHOWNOACTIVATE);
        window.invalidate();
        UpdateWindow(window.hwnd());
        const auto rethrows = [&] {
            try { window.rethrow_callback_error(); }
            catch (const std::runtime_error& error) { return std::string_view{error.what()} == "paint failure"; }
            return false;
        };
        require(rethrows() && rethrows(), "The window did not keep its handler's exception");
        window.paint = {};
        require(testing::throws<std::runtime_error>([&] { (void)app.run(); }), "The handler's exception did not reach run()");
        // A later exception from the same window must reach run() as itself, not as the first error.
        window.paint = [] { throw std::runtime_error("second failure"); };
        window.invalidate();
        UpdateWindow(window.hwnd());
        window.paint = {};
        std::string second;
        try { (void)app.run(); } catch (const std::runtime_error& error) { second = error.what(); }
        require(second == "second failure", "A window's second exception was reported as its first");
        // A successful center_on must not rethrow a prior handled error, while a move error still throws.
        TestWindow other{app};
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(other.hwnd(), nullptr, 120, 120, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        window.center_on(other.hwnd());
        require(rethrows(), "center_on cleared the window's kept exception");
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(other.hwnd(), nullptr, 240, 180, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        window.moved = [] { throw std::runtime_error("move failure"); };
        std::string movedError;
        try { window.center_on(other.hwnd()); } catch (const std::runtime_error& error) { movedError = error.what(); }
        window.moved = {};
        require(movedError == "move failure" && rethrows(), "center_on misreported a move error or lost the kept error");
        std::string appMovedError;
        try { (void)app.run(); } catch (const std::runtime_error& error) { appMovedError = error.what(); }
        require(appMovedError == "move failure", "center_on's move error did not reach run()");
        DestroyWindow(window.hwnd());
        DestroyWindow(other.hwnd());
    }
    app.close();
    return 0;
}
}

// Key presses reach the previews of the target window and its ancestors, innermost first,
// before the dialog manager and the control; a consumed key produces no character.
int key_preview(const testing::Options&) {
    Application app{true};
    {
        TestWindow window{app};
        Window pane{app, L"Pane", 200, 100, window.hwnd()};
        NativeControl edit{pane, L"EDIT", WS_VISIBLE | WS_TABSTOP};
        std::vector<std::pair<char, unsigned>> seen;
        bool control{};
        auto inner = pane.on_key_preview([&](const KeyEvent& key) {
            seen.emplace_back('p', key.key);
            return key.key == 'A';
        });
        const auto text = [&] {
            wchar_t buffer[16]{};
            GetWindowTextW(edit.hwnd(), buffer, 16);
            return std::wstring{buffer};
        };
        auto outer = window.on_key_preview([&](const KeyEvent& key) {
            seen.emplace_back('w', key.key);
            if (key.key != 'N') { return false; }
            control = key.control;
            return true;
        });
        const auto press = [&](unsigned key) {
            const auto scan = static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(edit.hwnd(), WM_KEYDOWN, key, 1 | (scan << 16)));
        };
        const auto hold_control = [](bool held) {
            BYTE keys[256]{};
            keys[VK_CONTROL] = held ? 0x80 : 0;
            THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys));
        };
        int step{};
        window.action = [&] {
            if (step++ == 0) { hold_control(false); return; }
            // TranslateMessage queues the character behind this message; look after it arrives.
            if (step == 2) { THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), actionMessage, 0, 0)); return; }
            require(text() == L"b", "A consumed key produced a character, or a free one none");
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        };
        window.show(SW_SHOWNOACTIVATE);
        hold_control(true);
        press('N');
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), actionMessage, 0, 0));
        press('A');
        press('B');
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), actionMessage, 0, 0));
        require(app.run() == 0, "Message loop");
        const std::vector<std::pair<char, unsigned>> expected{{'p', 'N'}, {'w', 'N'}, {'p', 'A'}, {'p', 'B'}, {'w', 'B'}};
        require(seen == expected, "Previews ran out of order, or after a consuming handler");
        require(control, "The preview did not report the held Ctrl key");
        hold_control(false);
    }
    {
        // Disconnecting key preview or unhandled handlers releases captured objects once active calls finish.
        TestWindow window{app};
        auto previewHeld = std::make_shared<int>(1);
        auto unhandledHeld = std::make_shared<int>(2);
        const std::weak_ptr<int> previewWeak = previewHeld;
        const std::weak_ptr<int> unhandledWeak = unhandledHeld;
        auto previewConn = window.on_key_preview([held = std::move(previewHeld)](const KeyEvent&) { return *held == 99; });
        auto unhandledConn = window.on_key_unhandled([held = std::move(unhandledHeld)](const KeyEvent&) { return *held == 99; });
        previewConn.disconnect();
        unhandledConn.disconnect();
        require(previewWeak.expired() && unhandledWeak.expired(),
            "Disconnecting key handlers retained captured objects");

        // Nested self-disconnect during both preview and unhandled key dispatch must keep the
        // capture alive until the outermost call returns, then release it immediately.
        auto nestedPreviewHeld = std::make_shared<int>(3);
        const std::weak_ptr<int> nestedPreviewWeak = nestedPreviewHeld;
        int previewDepth{};
        bool previewAliveInner{}, previewAliveOuter{};
        Connection previewSelf;
        previewSelf = window.on_key_preview([&, held = std::move(nestedPreviewHeld)](const KeyEvent& e) {
            if (e.key != 'X' && e.key != 'Y') { return false; }
            ++previewDepth;
            if (e.key == 'X') {
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'Y', 1));
                require(app.run() == 0, "Nested preview message loop");
                previewAliveOuter = !nestedPreviewWeak.expired();
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'U', 1));
                THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), actionMessage, 0, 0));
            } else {
                previewSelf.disconnect();
                previewAliveInner = !nestedPreviewWeak.expired();
                PostQuitMessage(0);
            }
            return true;
        });
        auto nestedUnhandledHeld = std::make_shared<int>(4);
        const std::weak_ptr<int> nestedUnhandledWeak = nestedUnhandledHeld;
        int unhandledDepth{};
        bool unhandledAliveInner{}, unhandledAliveOuter{};
        Connection unhandledSelf;
        unhandledSelf = window.on_key_unhandled([&, held = std::move(nestedUnhandledHeld)](const KeyEvent& e) {
            if (e.key != 'U' && e.key != 'V') { return false; }
            ++unhandledDepth;
            if (e.key == 'U') {
                SendMessageW(window.hwnd(), WM_KEYDOWN, 'V', 1);
                unhandledAliveOuter = !nestedUnhandledWeak.expired();
            } else {
                unhandledSelf.disconnect();
                unhandledAliveInner = !nestedUnhandledWeak.expired();
            }
            return true;
        });
        window.show(SW_SHOWNOACTIVATE);
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window.hwnd(), WM_KEYDOWN, 'X', 1));
        window.action = [&] {
            require(previewDepth == 2 && previewAliveInner && previewAliveOuter && nestedPreviewWeak.expired(),
                "Nested self-disconnecting key preview dropped capture too early or leaked it");
            require(unhandledDepth == 2 && unhandledAliveInner && unhandledAliveOuter && nestedUnhandledWeak.expired(),
                "Nested self-disconnecting key unhandled dropped capture too early or leaked it");
            THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(window.hwnd()));
        };
        require(app.run() == 0, "Message loop for key capture release");
    }
    app.close();
    return 0;
}

// A dialog made with its owner and style at creation, centred on its owner, which a ModalScope
// disables while it is open.
int dialog_options(const testing::Options&) {
    Application app;
    {
        TestWindow owner{app};
        owner.show(SW_SHOWNORMAL);
        Window::Options options;
        options.style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        options.extendedStyle = WS_EX_TOOLWINDOW;
        options.owner = owner.hwnd();
        Window dialog{app, L"Dialog", 160, 100, options};
        const auto style = static_cast<DWORD>(GetWindowLongPtrW(dialog.hwnd(), GWL_STYLE));
        const auto extended = static_cast<DWORD>(GetWindowLongPtrW(dialog.hwnd(), GWL_EXSTYLE));
        require(dialog.top_level() && GetWindow(dialog.hwnd(), GW_OWNER) == owner.hwnd(), "The owner was not set at creation");
        require((style & WS_POPUP) && !(style & WS_THICKFRAME) && (extended & WS_EX_TOOLWINDOW) && (extended & WS_EX_CONTROLPARENT),
            "The styles were not the ones asked for, with what the window needs");
        dialog.center_on(owner.hwnd());
        RECT a{}, b{};
        GetWindowRect(owner.hwnd(), &a);
        GetWindowRect(dialog.hwnd(), &b);
        const auto middle = [](const RECT& r) { return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; };
        require(std::abs(middle(a).x - middle(b).x) <= 1 && std::abs(middle(a).y - middle(b).y) <= 1, "center_on did not centre the dialog");
        {
            ModalScope modal{owner.hwnd()};
            require(modal.active() && !IsWindowEnabled(owner.hwnd()), "ModalScope did not disable the owner");
            ModalScope moved = std::move(modal);
            require(!modal.active() && moved.active() && !IsWindowEnabled(owner.hwnd()), "Moving the scope enabled the owner");
        }
        require(IsWindowEnabled(owner.hwnd()) != FALSE, "The scope's end left the owner disabled");
        EnableWindow(owner.hwnd(), FALSE);
        {
            ModalScope modal{owner.hwnd()};
            require(!modal.active(), "A scope took over an owner disabled already");
        }
        require(!IsWindowEnabled(owner.hwnd()), "A scope enabled an owner it had not disabled");
        EnableWindow(owner.hwnd(), TRUE);
        // A child keeps WS_CHILD whatever style it is given.
        Window::Options childOptions;
        childOptions.style = WS_VISIBLE;
        Window child{app, L"Child", 20, 20, childOptions, owner.hwnd()};
        require(!child.top_level() && (GetWindowLongPtrW(child.hwnd(), GWL_STYLE) & WS_CHILD), "A child lost WS_CHILD");
    }
    app.close();
    return 0;
}

// The smallest size of a window counts its client area, whatever frame it has, and an override comes first.
int minimum_size(const testing::Options&) {
    Application app{true};
    {
        struct Sized final : Window {
            using Window::Window;
            std::optional<POINT> own;
            std::optional<LRESULT> on_message(UINT message, WPARAM, LPARAM lparam) override {
                if (message != WM_GETMINMAXINFO || !own) { return std::nullopt; }
                reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = *own;
                return 0;
            }
        };
        const auto shrink = [](const Window& window, int width, int height) {
            THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window.hwnd(), nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
            return window.client_pixels();
        };
        Window::Options borderless;
        borderless.frame = Window::Frame::resizable_borderless;
        for (const auto& options : {Window::Options{}, borderless}) {
            Sized window{app, L"Minimum", 400, 300, options};
            const auto pixels = [&](float dips) { return static_cast<LONG>(std::ceil(dips * window.scale())); };
            const auto usual = shrink(window, 1, 1);
            require(usual.cx < pixels(300) && usual.cy < pixels(200), "Windows keeps to a larger size than the test");
            window.set_minimum_size({300, 200});
            const auto least = shrink(window, 1, 1);
            require(least.cx == pixels(300) && least.cy == pixels(200), "The client area did not keep its smallest size");
            if (options.frame == Window::Frame::standard) {
                wil::unique_hmenu bar{CreateMenu()};
                THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(bar.get(), MF_STRING, 1, L"File"));
                THROW_IF_WIN32_BOOL_FALSE(SetMenu(window.hwnd(), bar.get()));
                const auto below = shrink(window, 1, 1);
                THROW_IF_WIN32_BOOL_FALSE(SetMenu(window.hwnd(), nullptr));
                require(below.cx == least.cx && below.cy == least.cy, "A menu bar took its height from the smallest size");
            }
            const auto larger = shrink(window, pixels(500), pixels(400));
            require(larger.cx > least.cx && larger.cy > least.cy, "A smallest size kept the window small");
            window.set_minimum_size({0, 220});
            const auto high = shrink(window, 1, 1);
            require(high.cx == usual.cx && high.cy == pixels(220), "A smallest height changed the width");
            window.own = POINT{pixels(400), pixels(350)};
            const auto own = shrink(window, 1, 1);
            require(own.cx > least.cx && own.cy > high.cy, "The window's own answer did not come first");
            window.own.reset();
            window.set_minimum_size({});
            const auto cleared = shrink(window, 1, 1);
            require(cleared.cx == usual.cx && cleared.cy == usual.cy, "Clearing the smallest size left it");
            for (const layout::Size size : {layout::Size{-1, 10}, layout::Size{10, std::numeric_limits<float>::quiet_NaN()},
                                            layout::Size{std::numeric_limits<float>::infinity(), 10}}) {
                require(testing::rejects(E_INVALIDARG, [&] { window.set_minimum_size(size); }), "An impossible smallest size was accepted");
            }
            Window child{app, L"Child", 20, 20, window.hwnd()};
            require(testing::rejects(E_INVALIDARG, [&] { child.set_minimum_size({10, 10}); }), "A child took a smallest size");
        }
    }
    app.close();
    return 0;
}

// A window retired from inside its own handler lives until that handler returns, a modal loop it
// ran included. A window retired at any other time goes at once.
int retire(const testing::Options&) {
    Application app{true};
    struct Watched final : Window {
        explicit Watched(Application& application, bool& destroyed) : Window(application, L"Retired", 100, 100), destroyed_(destroyed) {}
        ~Watched() override { destroyed_ = true; }
        std::function<void()> action;
        std::function<void()> moved;
        bool& destroyed_;
        void on_paint() override { if (action) { action(); } }
        std::optional<LRESULT> on_message(UINT message, WPARAM, LPARAM) override {
            if (message == actionMessage && action) { action(); return 0; }
            if (message == WM_WINDOWPOSCHANGED && moved) { moved(); }
            return std::nullopt;
        }
    };
    bool destroyed{};
    auto window = std::make_unique<Watched>(app, destroyed);
    auto* raw = window.get();
    bool aliveAfterRetire{}, dispatching{};
    raw->action = [&] {
        dispatching = raw->dispatching();
        app.retire(std::move(window));
        // A nested loop, as a message box would run: the window must outlive it.
        SendMessageW(raw->hwnd(), WM_NULL, 0, 0);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { DispatchMessageW(&message); }
        aliveAfterRetire = !destroyed && raw->hwnd() != nullptr;
    };
    SendMessageW(raw->hwnd(), actionMessage, 0, 0);
    require(dispatching && aliveAfterRetire, "A window retired by its own handler did not outlive the handler");
    require(destroyed, "A retired window was not destroyed once its handler returned");

    bool idleDestroyed{};
    auto idle = std::make_unique<Watched>(app, idleDestroyed);
    require(!idle->dispatching(), "An idle window said it was dispatching");
    app.retire(std::move(idle));
    require(idleDestroyed, "A window retired while idle was not destroyed at once");

    bool layoutDestroyed{};
    auto root = std::make_unique<Watched>(app, layoutDestroyed);
    root->action = [&] { app.retire(std::move(root)); };
    app.update(*root, [&] { SendMessageW(root->hwnd(), actionMessage, 0, 0); });
    require(layoutDestroyed, "Layout did not tolerate a root retired by a synchronous handler");

    // Shutdown must not release a window underneath BeginPaint or a nested message.
    bool lateDestroyed{};
    auto late = std::make_unique<Watched>(app, lateDestroyed);
    auto* lateRaw = late.get();
    bool refused{};
    lateRaw->action = [&] {
        app.retire(std::move(late));
        refused = testing::throws<std::logic_error>([&] { app.close(); }) && !lateDestroyed;
        if (refused) { SendMessageW(lateRaw->hwnd(), WM_NULL, 0, 0); }
    };
    SendMessageW(lateRaw->hwnd(), WM_PAINT, 0, 0);
    require(refused && lateDestroyed, "Shutdown freed the window inside its paint handler or leaked it");

    // Retiring a window during center_on (including when the handler also throws) must not read
    // freed window state after SetWindowPos returns, and the thrown error must still reach run().
    for (const bool alsoThrow : {false, true}) {
        bool centeredDestroyed{};
        TestWindow anchor{app};
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(anchor.hwnd(), nullptr, 240, 180, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        auto centered = std::make_unique<Watched>(app, centeredDestroyed);
        auto* centeredRaw = centered.get();
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(centeredRaw->hwnd(), nullptr, 40, 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        centeredRaw->moved = [&] {
            if (centered) {
                app.retire(std::move(centered));
                if (alsoThrow) { throw std::runtime_error("retired move"); }
            }
        };
        centeredRaw->center_on(anchor.hwnd());
        require(centeredDestroyed, "A window retired during center_on was not destroyed");
        if (alsoThrow) {
            PostQuitMessage(0);
            std::string caught;
            try { (void)app.run(); } catch (const std::runtime_error& error) { caught = error.what(); }
            require(caught == "retired move", "An exception from a retired window during center_on did not reach run()");
            MSG quit{};
            (void)PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
        }
    }

    // Centering on a minimized owner centers on that monitor's work area rather than the parked icon corner.
    {
        TestWindow owner{app};
        owner.show(SW_SHOWNOACTIVATE);
        const HMONITOR ownerMonitor = MonitorFromWindow(owner.hwnd(), MONITOR_DEFAULTTONEAREST);
        owner.show(SW_MINIMIZE);
        require(IsIconic(owner.hwnd()), "Test owner did not minimize");
        TestWindow dialog{app};
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(dialog.hwnd(), nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        dialog.center_on(owner.hwnd());
        require(MonitorFromWindow(dialog.hwnd(), MONITOR_DEFAULTTONEAREST) == ownerMonitor,
            "center_on a minimized owner moved to the wrong monitor");
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(ownerMonitor, &monitor));
        RECT box{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(dialog.hwnd(), &box));
        const auto& work = monitor.rcWork;
        const auto w = box.right - box.left, h = box.bottom - box.top;
        const auto expectedX = std::clamp(work.left + (work.right - work.left - w) / 2, work.left, std::max(work.left, work.right - w));
        const auto expectedY = std::clamp(work.top + (work.bottom - work.top - h) / 2, work.top, std::max(work.top, work.bottom - h));
        require(box.left == expectedX && box.top == expectedY,
            "center_on a minimized owner did not center on the monitor work area");
    }

    // When moving in center_on triggers WM_DPICHANGED and resizes the window, center_on recenters once
    // for the new size and still isolates prior errors and retirement across the second move.
    {
        TestWindow owner{app};
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(owner.hwnd(), nullptr, 300, 220, 400, 300, SWP_NOZORDER | SWP_NOACTIVATE));
        RECT around{};
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(owner.hwnd(), &around));
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(owner.hwnd(), MONITOR_DEFAULTTONEAREST), &monitor));
        const auto& work = monitor.rcWork;
        for (const int mode : {0, 1, 2}) {
            bool destroyed{};
            auto dialog = std::make_unique<Watched>(app, destroyed);
            auto* raw = dialog.get();
            THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(raw->hwnd(), nullptr, 20, 20, 120, 100, SWP_NOZORDER | SWP_NOACTIVATE));
            // Seed a prior handled error so center_on must isolate it across both moves.
            raw->action = [&] { raw->action = {}; throw std::runtime_error("prior move error"); };
            SendMessageW(raw->hwnd(), actionMessage, 0, 0);
            PostQuitMessage(0);
            try { (void)app.run(); } catch (const std::runtime_error&) {}
            MSG quit{};
            (void)PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);

            int stage{};
            raw->moved = [&] {
                if (stage == 0) {
                    stage = 1;
                    RECT suggested{around.left + 10, around.top + 10, around.left + 270, around.top + 190};
                    SendMessageW(raw->hwnd(), WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&suggested));
                } else if (stage == 1) {
                    // WM_DPICHANGED's own SetWindowPos; the next move is center_on's recentering pass.
                    stage = 2;
                } else if (stage == 2 && mode > 0) {
                    stage = 3;
                    app.retire(std::move(dialog));
                    if (mode == 2) { throw std::runtime_error("second move error"); }
                }
            };
            raw->center_on(owner.hwnd());
            if (mode == 0) {
                RECT box{};
                THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(raw->hwnd(), &box));
                const auto w = box.right - box.left, h = box.bottom - box.top;
                const auto expectedX = std::clamp(around.left + (around.right - around.left - w) / 2, work.left, std::max(work.left, work.right - w));
                const auto expectedY = std::clamp(around.top + (around.bottom - around.top - h) / 2, work.top, std::max(work.top, work.bottom - h));
                require(w == 260 && h == 180 && box.left == expectedX && box.top == expectedY,
                    "center_on did not recenter after WM_DPICHANGED resized the window");
                std::string preserved;
                try { raw->rethrow_callback_error(); } catch (const std::runtime_error& e) { preserved = e.what(); }
                require(preserved == "prior move error", "center_on lost a prior callback error after recentering");
            } else {
                require(destroyed, "Window retired during center_on recentering was not destroyed");
                if (mode == 2) {
                    PostQuitMessage(0);
                    std::string caught;
                    try { (void)app.run(); } catch (const std::runtime_error& e) { caught = e.what(); }
                    require(caught == "second move error", "Exception thrown on center_on recentering did not reach run()");
                    (void)PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
                }
            }
        }
    }
    app.close();
    return 0;
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {
        {"retire", retire},
        {"dialog-options", dialog_options},
        {"minimum-size", minimum_size},
        {"closed", closed_window},
        {"closed-parent", closed_parent},
        {"secondary-close", secondary_close},
        {"secondary-error", secondary_error},
        {"quit-code", quit_code},
        {"callback-rethrow", callback_rethrow},
        {"key-preview", key_preview},
    });
}
