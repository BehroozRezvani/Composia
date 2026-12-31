#pragma once

#include <composia/Appearance.hpp>
#include <composia/GraphicsDevice.hpp>
#include <composia/Window.hpp>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Composition.Core.h>
#include <functional>
#include <memory>
#include <vector>

namespace composia {

// The UI thread's application object: a single-threaded apartment, a dispatcher queue, the
// compositor, the graphics device, and the message loop that serves every Window. Create one on
// the UI thread before any window; every other Composia call belongs on that thread too, except
// post(). Application and Window operations called from another thread throw std::logic_error.
class Application {
public:
    // forceWarp selects the WARP software device instead of hardware; without it, a machine
    // without a usable hardware device falls back to WARP.
    explicit Application(bool forceWarp = false);
    // Closes the application if close() was not called; errors are then only logged.
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Runs the message loop until the last top-level window is destroyed, or until WM_QUIT, whose
    // exit code it returns. It recovers from graphics device removal, retries hardware when
    // adapters change after a software fallback (unless forceWarp), also while idle, and
    // rethrows the first exception that escaped a window's message handler or a posted callback.
    int run();
    // Runs a drawing operation; if it fails with device loss, replaces the graphics device and
    // runs it once more. Other failures, and a second device loss, propagate.
    void render(const std::function<void()>& draw);
    // Submits prepared composition changes without waiting for an idle queue. Does not paint;
    // use update() to finish layout and painting first. Deferred while an update is in progress.
    void commit();
    // Runs layout, invalidates root, paints pending regions in its same-thread subtree, and
    // commits once. Nested updates join the outer operation; commit() inside it is deferred.
    // Exceptions propagate without submitting the incomplete update. This is not rollback:
    // native HWND changes already happened. Callbacks must not pump messages or wait for input.
    // Other-thread controls (including a browser's windows) retain their own painting schedule.
    void update(Window& root, const std::function<void()>& layout);
    // Queues a callback on the UI thread from any thread. Returns false once the application is
    // closing. An exception from the callback is rethrown by run() or close().
    bool post(std::function<void()> callback);
    // Destroys a window now, or, while it is handling a message (one of its handlers destroying it,
    // say, or a modal loop a handler started), as soon as that handling is over. Hide it first if it
    // must not show meanwhile. close() rejects shutdown until dispatch returns. UI thread only.
    void retire(std::unique_ptr<Window> window);
    // Shuts down: drops callbacks not yet run, drains the dispatcher queue, then releases the
    // compositor and graphics device, and rethrows a callback error not yet reported. Destroy
    // every Window first. Calling it again does nothing.
    void close();
    [[nodiscard]] GraphicsDevice& graphics() const;
    [[nodiscard]] const composition::Compositor& compositor() const noexcept { return compositor_; }
    [[nodiscard]] const winrt::Windows::System::DispatcherQueueController& dispatcher() const noexcept { return dispatcher_; }
    // The system appearance as of the last change Windows reported. When a settings change
    // alters it, every window's on_appearance_changed runs and the window is invalidated, then the
    // on_appearance_changed subscribers run. Keep the Connection for as long as the callback should run.
    [[nodiscard]] const Appearance& appearance() const noexcept { return appearance_; }
    Connection on_appearance_changed(std::function<void(const Appearance&)> callback) { return appearanceChanged_.connect(std::move(callback)); }

private:
    friend class Window;
    friend class HostedWindow;
    friend class TextBox;
    friend class Timer;
    friend class PopupWindow;
    friend class CompositionWindowTarget;
    void attach(Window&);
    void detach(Window&) noexcept;
    // The Composia top-level window an HWND belongs to, or null.
    [[nodiscard]] Window* top_window(HWND) const noexcept;
    [[nodiscard]] Window* find(HWND) const noexcept;   // The window with this handle, or null.
    // Shows or hides the focus cue of the top-level window target is in (Window::focus_visible).
    void focus_cue(HWND target, bool visible) noexcept;
    // A key press shows it, a mouse button press hides it.
    void note_focus_cue(const MSG&) noexcept;
    void report_error(std::exception_ptr) noexcept;
    // A retired window whose dispatch ended: it goes now.
    void release_retired(Window&) noexcept;
    void rethrow_callback_error();
    bool has_windows() const noexcept;
    void remember_focus() const noexcept;
    void verify_thread() const;
    void verify_open() const;
    // Its window and each window that one is inside, innermost first.
    std::vector<Window*> windows_around(HWND) const;
    // Offers a key press to the handlers of one stage in each of these windows, if they were
    // connected before the press with this number.
    using KeyStage = bool (Window::*)(const KeyEvent&, std::uint64_t press);
    bool offer_key(HWND, const KeyEvent&, std::uint64_t press, KeyStage);
    // Whether the dialog manager should leave a message to the handlers of on_key_unhandled.
    bool wants_unhandled_key(HWND, const MSG*) const;
    // Whether a key press can end at on_key_unhandled, and so types only after that.
    bool types_late(const MSG&) const;
    // Offers a key press that a window left to on_key_unhandled. One that has typed already is not offered.
    bool offer_unhandled(HWND, WPARAM, LPARAM);
    void update(Window& root, const std::function<void()>& layout, bool atFrame);
    bool can_prepare(Window&);
    void paint_window(HWND, bool ahead = false);
    void notify_graphics_recreated();
    void refresh_appearance();
    void watch_appearance() noexcept;
    void shutdown() noexcept;

    // The thread's single-threaded apartment, for the Application's lifetime.
    struct Apartment {
        Apartment();
        ~Apartment();
    } apartment_;
    winrt::Windows::System::DispatcherQueueController dispatcher_{nullptr};
    winrt::Windows::UI::Composition::Core::CompositorController controller_{nullptr};
    winrt::event_token commitNeeded_{};
    composition::Compositor compositor_{nullptr};
    std::unique_ptr<GraphicsDevice> graphics_;
    std::vector<Window*> windows_;
    // The key press that run is at, if it is at one. It is late if it types only after its dispatch.
    struct { const MSG* message{}; std::uint64_t press{}; bool late{}, used{}; } key_;
    std::uint64_t presses_{};   // Key presses that run has come to.
    std::vector<std::unique_ptr<Window>> retired_;
    std::exception_ptr callbackError_;
    struct CallbackState;
    std::shared_ptr<CallbackState> callbacks_;
    static bool enqueue(const std::shared_ptr<CallbackState>&, std::function<void()> callback);
    struct AppearanceWatch;
    std::unique_ptr<AppearanceWatch> appearanceWatch_;
    Appearance appearance_;
    Signal<const Appearance&> appearanceChanged_;
    Connection graphicsConnection_;
    winrt::Windows::Foundation::IAsyncAction shutdownAction_{nullptr};
    DWORD thread_ = GetCurrentThreadId();
    bool closing_{};
    bool closed_{};
    unsigned updateDepth_{};
    std::vector<HWND> updateRoots_;
};

}
