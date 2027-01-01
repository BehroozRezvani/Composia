#pragma once

#include <composia/Native.hpp>
#include <composia/Input.hpp>
#include <composia/Layout.hpp>
#include <composia/Signal.hpp>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

struct IRawElementProviderSimple;

namespace composia {

class Application;
class ScopedSurfaceDraw;

// Receives the notifications a child control sends to its parent Window: WM_COMMAND, WM_NOTIFY,
// WM_CTLCOLOR*, WM_DRAWITEM, WM_HSCROLL, and WM_VSCROLL. Register one for a control's HWND with
// Window::set_notification_handler. The parent asks the handler of the control named by the
// message, or of its nearest ancestor that has one, after on_message and before its default
// processing. NativeControl is built on this.
class NotificationHandler {
public:
    // The message result, or nullopt to leave the message to the parent's default processing.
    virtual std::optional<LRESULT> notification(UINT message, WPARAM wparam, LPARAM lparam) = 0;

protected:
    ~NotificationHandler() = default;
};

// An owning HWND with exception-safe message dispatch. The base tracks pointer hover, pointer
// capture, keyboard focus, and the enabled state, so controls and application windows do not
// repeat that plumbing; raw messages stay available through on_message. Derived classes receive
// state changes through virtual hooks, and any other code can subscribe to them as signals.
class Window {
public:
    enum class Content { native, composition };
    enum class Frame { standard, borderless, resizable_borderless, extended };
    enum class Corners { round, round_small, square, system };
    enum class Border { system, none };
    enum class Backdrop { none, mica, acrylic };
    // How a window is made beyond its size, given at creation: Windows takes some of it only then
    // (an owner, WS_EX_NOREDIRECTIONBITMAP), and a change later redraws the frame.
    struct Options {
        // Replaces the default styles: WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN for a top-level window
        // (WS_POPUP for one without a frame, without the sizing and minimize styles for a dialog),
        // WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | WS_VISIBLE for a child, which keeps WS_CHILD.
        std::optional<DWORD> style;
        // Added to what the window needs: WS_EX_CONTROLPARENT for a top-level window, and
        // WS_EX_NOREDIRECTIONBITMAP for composition content.
        DWORD extendedStyle{};
        // A top-level window's owner, which it stays above and is minimized and destroyed with.
        HWND owner{};
        Content content{Content::native};
        // For a top-level window. A borderless frame gives the whole client area to the
        // application. An extended frame includes the title bar in the client but keeps
        // the system caption buttons. It supplies its own DWM margin (shadow is ignored).
        // Choose either a frame or a raw style.
        Frame frame{Frame::standard};
        // Requests to the desktop compositor for a top-level window. Windows can ignore them.
        Corners corners{Corners::system};
        bool shadow{};
        // The thin outer line is independent of the caption and resize edges.
        Border border{Border::system};
    };
    // Composition windows get their required redirection style at creation. Use a shared
    // CompositionWindowTarget to host resizable panes; native controls keep their own HWNDs.
    Window(Application&, std::wstring_view title, int widthDip, int heightDip, Content, HWND parent = nullptr);
    // Extra styles are applied at creation; some, such as WS_EX_NOREDIRECTIONBITMAP, cannot be added later.
    Window(Application&, std::wstring_view title, int widthDip, int heightDip, HWND parent = nullptr, DWORD extendedStyle = 0);
    Window(Application&, std::wstring_view title, int widthDip, int heightDip, const Options&, HWND parent = nullptr);
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void show(int command = SW_SHOWNORMAL);
    // Schedules a repaint of the whole client area, or of a DIP rectangle rounded out to whole
    // pixels. Requests coalesce. A synchronized resize can call on_paint directly, before
    // WM_PAINT. In either case on_paint reads the area from paint_rect().
    void invalidate();
    void invalidate(layout::Rect);
    void set_bounds(layout::Rect);
    // The smallest client size of a top-level window that the user can size, in DIPs at the DPI of
    // its monitor. Windows keeps to it from the next change of size on. {} leaves it to Windows. A
    // native menu bar counts with one row.
    // An on_message that returns a result for WM_GETMINMAXINFO decides instead.
    void set_minimum_size(layout::Size client);
    // Moves a top-level window to the middle of another (its owner, say), kept on that window's
    // monitor's work area. Centers on that monitor's work area if other is minimized, and
    // recenters once if moving across monitors changes the window's DPI.
    void center_on(HWND other);
    void rethrow_callback_error();
    [[nodiscard]] HWND hwnd() const noexcept { return hwnd_.get(); }
    [[nodiscard]] UINT dpi() const noexcept;
    [[nodiscard]] SIZE client_pixels() const;
    [[nodiscard]] bool top_level() const noexcept { return topLevel_; }
    // True while the window handles a message or an active tree/window operation (window procedure,
    // nested modal loop, synchronized update, hosted Tab traversal, or direct tree layout, focus,
    // input, hit-test, or snapshot calls). Application::retire waits for this to end.
    [[nodiscard]] bool dispatching() const noexcept { return dispatchDepth_ != 0; }
    // Whether keyboard focus is shown (a focus ring): from a key press anywhere in this window's
    // top-level window until a mouse button is pressed there, as the web's :focus-visible. A child
    // window shares its top-level window's. Native controls show their own focus.
    [[nodiscard]] bool focus_visible() const noexcept;
    [[nodiscard]] Application& application() const noexcept { return application_; }
    // The client pixels being repainted while on_paint runs; nullopt at any other time.
    [[nodiscard]] std::optional<RECT> paint_rect() const noexcept { return paintRect_; }

    // Keyboard focus. focused() is true while this HWND has the focus. When a top-level window is
    // activated again, it returns the focus to the window inside it that last had it.
    void focus();
    [[nodiscard]] bool focused() const noexcept;
    // Enabled state. enabled() is false when this window or any ancestor is disabled, and
    // on_enabled reports changes from either source.
    void set_enabled(bool);
    [[nodiscard]] bool enabled() const noexcept;
    // Pointer capture. Capture ends through release_pointer, WM_CANCELMODE, or another window
    // taking it; the latter two notify on_capture_lost.
    void capture_pointer();
    void release_pointer() noexcept;
    [[nodiscard]] bool pointer_captured() const noexcept { return captured_; }
    // True while the pointer is over the client area, including while this window has captured
    // it; on_hover reports changes.
    [[nodiscard]] bool hovered() const noexcept { return hovered_; }
    // DIP conversions at the window's DPI; the scale is 1 once the window is destroyed.
    [[nodiscard]] float scale() const noexcept;
    [[nodiscard]] layout::Point to_dips(POINT clientPixels) const noexcept;
    [[nodiscard]] layout::Point pointer_position(LPARAM) const noexcept;       // Client-relative mouse messages.
    [[nodiscard]] layout::Point pointer_position_from_screen(LPARAM) const;    // WM_MOUSEWHEEL and other screen-relative messages.
    [[nodiscard]] layout::Rect client_bounds() const;

    // The state changes behind the virtual hooks, for code that does not derive from the window,
    // such as a parent watching a Button or an object drawn into this window. Each signal fires
    // after its hook. Keep the Connection for as long as the callback should run.
    Connection on_hover_changed(std::function<void(bool hovered)> callback) { return hoverChanged_.connect(std::move(callback)); }
    Connection on_focus_changed(std::function<void(bool focused)> callback) { return focusChanged_.connect(std::move(callback)); }
    Connection on_enabled_changed(std::function<void(bool enabled)> callback) { return enabledChanged_.connect(std::move(callback)); }
    Connection on_pointer_capture_lost(std::function<void()> callback) { return captureLost_.connect(std::move(callback)); }
    // Runs once when the native window is about to be destroyed: by DestroyWindow, with its
    // parent, or by this object's destructor. hwnd() is still valid during the callback.
    Connection on_destroy(std::function<void()> callback) { return destroying_.connect(std::move(callback)); }

    // Key presses before anything else sees them. Application::run gives each WM_KEYDOWN and
    // WM_SYSKEYDOWN aimed at this window, or at any window inside it, to these handlers before
    // the dialog manager, the focused control or a retained tree. The innermost window's handlers
    // run first, in the order they were connected. One that is connected during a key press starts
    // with the next. A handler returns true to consume the key, which then reaches nothing else and
    // produces no character. Use it for accelerators, such as Ctrl+N anywhere in a window, or arrow
    // keys in a search field that move a list's selection. Keep the Connection for as long as the
    // handler should run.
    Connection on_key_preview(std::function<bool(const KeyEvent&)> handler);
    // Key presses that nothing used: aimed at this window, or at a Window inside it, whose focused
    // element or on_message left them, or that has no focused element. The innermost window's
    // handlers run first, in the order they were connected. A handler returns true to consume the
    // key, which then types no character, also not into a menu or dialog that the handler ran.
    // Application::run sees to that. Use it for shortcuts on plain keys, such as Space or M, which a
    // button or an editor with the focus needs itself. Native controls and the dialog manager keep
    // their keys: Tab without Ctrl, Alt by itself, and the arrows between native controls, do not
    // come here. With a handler, Enter and Escape in a window without a focused element come here
    // too, and no longer become the commands IDOK and IDCANCEL. Under Application::run, a handler
    // that is connected during a key press starts with the next one. Keep the Connection for as long
    // as the handler should run.
    Connection on_key_unhandled(std::function<bool(const KeyEvent&)> handler);

    // The UI Automation provider returned for WM_GETOBJECT (UiaRootObjectId); null leaves the
    // system's default HWND provider. The window holds a reference until the provider is replaced
    // or the HWND is destroyed. Accessible sets this.
    void set_automation_provider(IRawElementProviderSimple*) noexcept;
    [[nodiscard]] IRawElementProviderSimple* automation_provider() const noexcept { return automationProvider_; }

    // Routes a child control's notifications to handler; nullptr removes the route. The control
    // must belong to the calling thread. Remove the route before the handler is destroyed.
    static void set_notification_handler(HWND control, NotificationHandler* handler);

    // Draws the title bar and frame of a top-level window dark or light, through DWM; child
    // windows throw E_INVALIDARG. Composia does not follow the system by itself: pass
    // application().appearance().dark to follow it, from on_appearance_changed as well. Windows
    // repaints the frame when it next draws it, so call it before showing the window. With "Show
    // accent color on title bars" on, Windows draws the accent color instead.
    void set_dark_title_bar(bool dark);
    // Request a system backdrop behind a top-level window. False if Windows does not support
    // the request. Leave the parts that should show it transparent.
    [[nodiscard]] bool set_backdrop(Backdrop);

    // Space for the system buttons and sizing edges in the extended title bar, in client DIPs.
    // The height includes the top edge. All zero for other frames and in full screen
    // (WS_CAPTION removed). Refresh on resize. Draw the title and icon yourself.
    struct TitleBarMetrics {
        float height{};
        layout::Insets padding{};
    };
    [[nodiscard]] TitleBarMetrics title_bar_metrics() const;

    // For a borderless or extended frame. Given a client point in DIPs, return HTCAPTION for dragging
    // or HTCLIENT for ordinary input. Only for resizable_borderless, return HTMAXBUTTON
    // over the application's own maximize/restore button to offer Snap Layouts. Resize
    // edges and native caption buttons take precedence. An extended frame defaults to
    // dragging in the title bar.
    using FrameHitTest = std::function<LRESULT(layout::Point)>;
    void set_frame_hit_test(FrameHitTest);
    // The union of the rectangles in client DIPs clips a borderless window and lets clicks
    // outside it reach windows underneath. An empty span restores the full window.
    void set_shape(std::span<const layout::Rect>);

    // On by default for top-level windows created with Content::composition and WS_THICKFRAME,
    // including ordinary ElementWindows. Fixed windows and popups do not wait by default.
    // On a visible window, on_resize and painting then run before Windows applies the size.
    // client_pixels() and client_bounds() already give it, while GetClientRect and the position
    // on screen are still the ones before. Each size waits for a frame, 20 ms at most. Windows 10
    // has no such clock. The first showing is not prepared, nor is a size that changes inside
    // Application::update, which paints and commits it at the end as usual. Pass false to keep
    // the old WM_SIZE timing. Only a top-level window created with WS_EX_NOREDIRECTIONBITMAP
    // (as Content::composition sets) accepts this call. Other windows throw E_INVALIDARG.
    void set_synchronized_resize(bool);
    [[nodiscard]] bool synchronized_resize() const noexcept { return synchronized_; }
    // Runs a change that passes through several sizes, such as from full screen to a maximized
    // window. Each is still prepared, but only the first one waits, so all can fit between two
    // frames. Call it outside Application::update.
    void group_resizes(const std::function<void()>& change);

protected:
    Window(Application&, std::wstring_view, int widthDip, int heightDip, HWND parent, DWORD extendedStyle, bool doubleClicks);
    Window(Application&, std::wstring_view, int widthDip, int heightDip, HWND parent, const Options&, bool doubleClicks);
    // The window in this top-level window that has the focus, or gets it back when that is activated.
    [[nodiscard]] HWND focus_inside() const noexcept;
    // The window that this one last got the focus from. Null when it came from another application.
    [[nodiscard]] HWND focus_source() const noexcept { return focusSource_; }
    // Another number each time this window or one around it is shown.
    [[nodiscard]] unsigned showing() const noexcept;
    [[nodiscard]] HWND require_hwnd() const;
    [[nodiscard]] bool extended_frame() const noexcept { return frame_ && frame_->extended; }
    virtual void on_graphics_recreated() {}
    // Runs when the system appearance changes (see Application::appearance), before the window
    // is invalidated.
    virtual void on_appearance_changed() {}
    // During synchronized resize, use client_bounds() or client_pixels(). GetClientRect
    // still describes the previous size. Read the final screen position at WM_WINDOWPOSCHANGED.
    virtual void on_resize() {}
    virtual void on_paint() {}
    virtual void on_hover(bool) {}
    virtual void on_focus(bool) {}
    virtual void on_capture_lost() {}
    virtual void on_enabled(bool) {}
    // The top-level window's focus_visible() changed: repaint whatever shows the focus.
    virtual void on_focus_visible(bool) {}
    virtual std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) { return std::nullopt; }

private:
    friend class Application;
    friend class Element;
    friend struct ElementAutomation;
    friend class ElementTree;
    friend class ElementWindow;
    friend class HostedWindow;
    friend class ScopedSurfaceDraw;
    struct DispatchScope {
        Window* window{};
        std::shared_ptr<bool> alive;
        explicit DispatchScope(Window* w) noexcept : window(w), alive(w ? w->alive_ : nullptr) {
            if (window) { ++window->dispatchDepth_; }
        }
        ~DispatchScope() noexcept;
        DispatchScope(const DispatchScope&) = delete;
        DispatchScope& operator=(const DispatchScope&) = delete;
    };
    void apply_text_smoothing(ScopedSurfaceDraw&);
    struct TextRendering;
    std::unique_ptr<TextRendering> textRendering_;
    struct CustomFrame {
        bool resizable{}, extended{}, overMaximize{}, shapeMaximized{}, nonRude{};
        bool shapePending{};   // Set while a size was prepared, whose frame it depends on.
        std::optional<TitleBarMetrics> metrics;
        std::shared_ptr<FrameHitTest> hit;
        std::vector<layout::Rect> shape;
    };
    std::unique_ptr<CustomFrame> frame_;
    [[nodiscard]] bool maximized_custom_frame(HWND) const noexcept;
    LRESULT frame_hit(HWND, LPARAM) const;
    void extend_frame(HWND) const;
    void update_non_rude(HWND, bool want) noexcept;
    void translate_caption_input(HWND, UINT&, WPARAM&, LPARAM&);
    void apply_shape();
    void prepare_resize(const RECT& client);
    static LRESULT CALLBACK window_proc(HWND, UINT, WPARAM, LPARAM) noexcept;
    LRESULT dispatch(HWND, UINT, WPARAM, LPARAM);
    void track(UINT, WPARAM, LPARAM);
    void update_hover(bool inside);
    void notify_capture_lost();
    void refresh_enabled();
    void propagate_enabled();
    void remember_focus(HWND) noexcept;
    bool restore_focus();
    void notify_destroy();
    virtual void release_graphics_resources() noexcept {}
    bool preview_key(const KeyEvent&, std::uint64_t press);
    bool unhandled_key(const KeyEvent&, std::uint64_t press);
    [[nodiscard]] bool has_unhandled_key_handlers() const noexcept;

    Application& application_;
    bool topLevel_{}, unredirected_{};
    bool focusVisible_{};   // A top-level window's focus cue.
    std::exception_ptr callbackError_;
    IRawElementProviderSimple* automationProvider_{};
    std::optional<RECT> paintRect_;
    layout::Size minimum_{};
    HWND lastFocus_{}, lastPane_{}, focusSource_{};
    unsigned showings_{};
    bool hovered_{}, tracking_{}, captured_{}, reportedEnabled_{true}, destroyNotified_{};
    bool paintPending_{}, painting_{};
    bool synchronized_{};
    unsigned sizeChanges_{};   // WM_SIZE can finish a DPI change inside SetWindowPos.
    unsigned dpiChanges_{};    // Advances on WM_DPICHANGED so center_on detects cross-DPI resizing.
    std::optional<SIZE> next_;    // The client size that is laid out and painted before Windows applies it.
    struct Prepared { SIZE pixels{}; UINT dpi{}; };
    std::optional<Prepared> prepared_;   // Painted and committed, for the WM_SIZE that follows.
    bool grouped_{}, frameAwaited_{};    // In group_resizes, and by a size in it.
    bool retiring_{};             // Application::retire holds it until its dispatch ends.
    unsigned dispatchDepth_{};
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);   // False once destroyed.
    Signal<bool> hoverChanged_, focusChanged_, enabledChanged_;
    Signal<> captureLost_, destroying_;
    struct KeyHandler {
        std::uint64_t since{};   // The last key press before it was connected.
        std::function<bool(const KeyEvent&)> handler;
        unsigned calls{};
        bool active{true};
    };
    using KeyHandlers = std::vector<std::shared_ptr<KeyHandler>>;
    Connection connect(KeyHandlers&, std::function<bool(const KeyEvent&)>) const;
    static bool offer(const KeyHandlers&, const KeyEvent&, std::uint64_t press);
    KeyHandlers keyPreviews_, unhandledKeys_;
    // Destroy the native window before the state and signals it uses, as a safeguard alongside clearing GWLP_USERDATA.
    wil::unique_hwnd hwnd_;
};

// Disables a window while a dialog it owns is open, as a modal dialog does, and enables it again
// when the scope ends or end() is called, unless it was disabled already. Movable.
class ModalScope {
public:
    ModalScope() noexcept = default;
    explicit ModalScope(HWND owner) noexcept {
        if (owner && IsWindowEnabled(owner)) {
            EnableWindow(owner, FALSE);
            owner_ = owner;
        }
    }
    ~ModalScope() { end(); }
    ModalScope(ModalScope&& other) noexcept : owner_(std::exchange(other.owner_, nullptr)) {}
    ModalScope& operator=(ModalScope&& other) noexcept {
        if (this != &other) {
            end();
            owner_ = std::exchange(other.owner_, nullptr);
        }
        return *this;
    }
    ModalScope(const ModalScope&) = delete;
    ModalScope& operator=(const ModalScope&) = delete;
    // Enables the owner now, before the dialog hides, so it takes the activation back.
    void end() noexcept {
        if (const auto owner = std::exchange(owner_, nullptr); owner && IsWindow(owner)) { EnableWindow(owner, TRUE); }
    }
    [[nodiscard]] bool active() const noexcept { return owner_ != nullptr; }

private:
    HWND owner_{};
};

}
