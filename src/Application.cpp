#include <composia/Application.hpp>
#include <composia/CompositionWindowTarget.hpp>
#include "WindowHelpers.hpp"
#include "Logging.hpp"
#include "TestHooks.hpp"
#include <DispatcherQueue.h>
#include <dcomp.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <stdexcept>
#include <utility>

namespace composia {

struct Application::CallbackState {
    std::atomic_bool accepting{true};
    winrt::Windows::System::DispatcherQueue queue{nullptr};
    std::exception_ptr error;
};

// UISettings reports color and text size changes, which no window message announces reliably.
struct Application::AppearanceWatch {
    winrt::Windows::UI::ViewManagement::UISettings settings{nullptr};
    winrt::Windows::UI::ViewManagement::UISettings::ColorValuesChanged_revoker colors;
    winrt::Windows::UI::ViewManagement::UISettings::TextScaleFactorChanged_revoker textScale;
};

Application::Apartment::Apartment() { winrt::init_apartment(winrt::apartment_type::single_threaded); }

// Leaving the thread's last apartment can unload COM servers, so C++/WinRT's cached activation
// factories go first; a later Application on this thread would otherwise use factories from
// unloaded code.
Application::Apartment::~Apartment() {
    winrt::clear_factory_cache();
    winrt::uninit_apartment();
}

Application::Application(bool forceWarp) {
    const DispatcherQueueOptions options{sizeof(DispatcherQueueOptions), DQTYPE_THREAD_CURRENT, DQTAT_COM_STA};
    THROW_IF_FAILED(CreateDispatcherQueueController(options,
        reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(dispatcher_))));
    try {
        callbacks_ = std::make_shared<CallbackState>();
        callbacks_->queue = dispatcher_.DispatcherQueue();
        controller_ = winrt::Windows::UI::Composition::Core::CompositorController{};
        compositor_ = controller_.Compositor();
        commitNeeded_ = controller_.CommitNeeded([this, state = std::weak_ptr{callbacks_}](const auto&, const auto&) {
            // Framework requests can arrive off-thread; composition is committed on the UI queue.
            if (const auto callbacks = state.lock()) {
                (void)enqueue(callbacks, [this] { if (!closing_ && !closed_) { commit(); } });
            }
        });
        graphics_ = std::make_unique<GraphicsDevice>(compositor_, forceWarp);
        graphicsConnection_ = graphics_->on_recreated([this](auto) { notify_graphics_recreated(); });
        appearance_ = Appearance::current();
        watch_appearance();
    } catch (...) {
        shutdown();
        throw;
    }
}

Application::~Application() { shutdown(); }

void Application::shutdown() noexcept {
    try {
        close();
    } catch (...) {
        detail::log(LogLevel::warning, "event=application_shutdown_failed detail=call_close_to_observe_errors");
    }
}

void Application::verify_thread() const {
    if (GetCurrentThreadId() != thread_) { throw std::logic_error("Composia operation requires the UI thread"); }
}

void Application::verify_open() const {
    verify_thread();
    if (closing_ || closed_) { throw std::logic_error("Application is closing"); }
}

GraphicsDevice& Application::graphics() const {
    verify_thread();
    if (!graphics_) { throw std::logic_error("Application graphics are closed"); }
    return *graphics_;
}

bool Application::post(std::function<void()> callback) { return enqueue(callbacks_, std::move(callback)); }

void Application::retire(std::unique_ptr<Window> window) {
    verify_thread();
    if (!window || !window->dispatching()) { return; }   // Destroyed as it leaves.
    window->retiring_ = true;
    retired_.push_back(std::move(window));
}

void Application::release_retired(Window& window) noexcept {
    const auto found = std::ranges::find_if(retired_, [&](const auto& held) { return held.get() == &window; });
    if (found == retired_.end()) { return; }
    auto doomed = std::move(*found);
    retired_.erase(found);
    try { doomed.reset(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
}

bool Application::enqueue(const std::shared_ptr<CallbackState>& state, std::function<void()> callback) {
    if (!state || !state->accepting.load()) { return false; }
    return state->queue.TryEnqueue([state, callback = std::move(callback)] {
        if (!state->accepting.load()) { return; }
        try { callback(); }
        catch (...) { if (!state->error) { state->error = std::current_exception(); } }
    });
}

void Application::close() {
    verify_thread();
    if (closed_) { return; }
    // Retired windows stay attached until the outermost dispatch releases them.
    if (!windows_.empty()) { throw std::logic_error("Destroy window objects before closing Application"); }
    if (closing_) { throw std::logic_error("Application shutdown is already in progress"); }
    closing_ = true;
    const auto clearClosing = wil::scope_exit([&] { closing_ = false; });
    if (callbacks_) { callbacks_->accepting.store(false); }
    if (controller_ && commitNeeded_.value) { controller_.CommitNeeded(std::exchange(commitNeeded_, {})); }
    appearanceWatch_.reset();
    std::optional<WPARAM> quitCode;
    const auto restoreQuit = wil::scope_exit([&] { if (quitCode) { PostQuitMessage(static_cast<int>(*quitCode)); } });
    if (dispatcher_) {
        if (!shutdownAction_) { shutdownAction_ = dispatcher_.ShutdownQueueAsync(); }
        while (shutdownAction_.Status() == winrt::Windows::Foundation::AsyncStatus::Started) {
            const auto wait = MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            THROW_LAST_ERROR_IF(wait == WAIT_FAILED);
            MSG message{};
            for (int count = 0; count != 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++count) {
                if (message.message == WM_QUIT) { quitCode = message.wParam; }
                else { TranslateMessage(&message); DispatchMessageW(&message); }
            }
        }
        shutdownAction_.GetResults();
    }
    graphicsConnection_.disconnect();
    if (controller_) { controller_.Close(); controller_ = nullptr; compositor_ = nullptr; }
    graphics_.reset();
    dispatcher_ = nullptr;
    closed_ = true;
    detail::log(LogLevel::info, "event=application_shutdown");
    rethrow_callback_error();
}

void Application::commit() {
    verify_open();
    if (!updateDepth_) {
        controller_.Commit();
        graphics_->committed();
    }
}

namespace {
// Returns as the compositor begins a frame. A native change and a commit that follow at once can
// then appear together. The limit is for a display that is off. Windows 10 has no such clock. The
// library stays loaded, as the compositor needs it as well.
void await_frame() noexcept {
    static const auto wait = std::bit_cast<decltype(&DCompositionWaitForCompositorClock)>(GetProcAddress(
        LoadLibraryExW(L"dcomp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "DCompositionWaitForCompositorClock"));
    if (wait) { wait(0, nullptr, 20); }
    detail::frame_awaited();
}
}

void Application::update(Window& root, const std::function<void()>& layout) { update(root, layout, false); }

void Application::update(Window& root, const std::function<void()>& layout, bool atFrame) {
    verify_open();
    if (!updateDepth_ && std::ranges::any_of(windows_, [](const Window* window) { return window->painting_; })) {
        throw std::logic_error("Start layout updates from input or resize handlers, not painting");
    }
    THROW_HR_IF(E_INVALIDARG, &root.application() != this);
    (void)root.client_pixels();
    const auto hwnd = root.hwnd();
    // Another window resized by the handler joins this update with its size already applied.
    const bool preparing = root.next_.has_value();
    const auto queue = [&](HWND handle) {
        if (std::ranges::find(updateRoots_, handle) == updateRoots_.end()) { updateRoots_.push_back(handle); }
    };
    queue(hwnd);
    ++updateDepth_;
    auto leave = wil::scope_exit([&] {
        if (--updateDepth_ == 0) { updateRoots_.clear(); }
    });
    // A synchronous handler in layout can retire the root before returning.
    const auto target = &root;
    layout();
    if (std::ranges::find(windows_, target) != windows_.end() && target->hwnd() == hwnd) {
        target->invalidate();
    }
    if (updateDepth_ != 1) { return; }
    // Keep commits deferred while synchronous paints call back into the application.
    std::vector<HWND> earlier, resizedPanes;
    for (unsigned pass = 0; !updateRoots_.empty(); ++pass) {
        if (pass == 16) { throw std::logic_error("Layout invalidated itself during every paint"); }
        const auto generation = graphics().generation();
        const auto roots = std::exchange(updateRoots_, {});
        for (const auto handle : roots) {
            if (!IsWindow(handle) || GetWindowThreadProcessId(handle, nullptr) != thread_) { continue; }
            // An earlier painter may have resized this root again. The paint below
            // already sees its final size, so it needs no second turn for that change.
            if (preparing && !updateRoots_.empty()) { std::erase(updateRoots_, handle); }
            const auto prepares = [handle](const Window* window) { return window->next_ && window->hwnd() == handle; };
            // Paint shared roots that joined a resize directly too. Calling UpdateWindow
            // and then painting its pending region could consume a second animation frame.
            const bool ahead = std::ranges::any_of(windows_, prepares) ||
                (preparing && CompositionWindowTarget::hosts_children(handle));
            paint_window(handle, ahead);
            struct Context { Application* app; bool ahead; std::exception_ptr error; } context{this, ahead, {}};
            EnumChildWindows(handle, [](HWND child, LPARAM data) -> BOOL {
                const auto context = reinterpret_cast<Context*>(data);
                try {
                    if (GetWindowThreadProcessId(child, nullptr) == GetCurrentThreadId() && IsWindowVisible(child)) {
                        context->app->paint_window(child, context->ahead && CompositionWindowTarget::hosts_children(child));
                    }
                    return TRUE;
                } catch (...) { context->error = std::current_exception(); return FALSE; }
            }, reinterpret_cast<LPARAM>(&context));
            if (context.error) { std::rethrow_exception(context.error); }
            rethrow_callback_error();
            // A painter can request another frame for itself or a sibling. During resize,
            // leave that work to WM_PAINT. Explicit updates drain pending paints instead.
            if (preparing) {
                // A later sibling may have resized a pane already painted. Catch up just
                // that pane once, without consuming other painters' next frames.
                for (const auto window : windows_) {
                    if (window->top_level() || !window->paintPending_ || window->painting_) { continue; }
                    const auto pane = window->hwnd();
                    if (pane && IsChild(handle, pane) && IsWindowVisible(pane) &&
                        CompositionWindowTarget::pane_needs_resize(pane) &&
                        std::ranges::find(resizedPanes, pane) == resizedPanes.end()) {
                        queue(pane);
                        resizedPanes.push_back(pane);
                    }
                }
                continue;
            }
            const bool pending = std::ranges::any_of(windows_, [handle](const Window* window) {
                const auto hwnd = window->hwnd();
                return window->paintPending_ && !window->painting_ && hwnd && IsWindowVisible(hwnd) &&
                    (hwnd == handle || IsChild(handle, hwnd)) && CompositionWindowTarget::hosts_children(hwnd);
            });
            if (pending) { queue(handle); }
        }
        // A later painter can replace the device used by every earlier root. Remember
        // completed batches only when painting itself brought another root into the update.
        if (generation != graphics().generation()) {
            for (const auto handle : earlier) { queue(handle); }
            for (const auto handle : roots) { queue(handle); }
            earlier.clear();
        } else if (!updateRoots_.empty()) {
            earlier.insert(earlier.end(), roots.begin(), roots.end());
        }
    }
    if (atFrame) { await_frame(); }
    leave.release();
    --updateDepth_;
    commit();
}

// Content for the next size of a window is an update of its own. One in progress comes first:
// Windows then applies the size, and that update paints the window as well.
bool Application::can_prepare(Window& window) {
    if (closing_ || closed_) { return false; }
    if (updateDepth_) {
        if (std::ranges::find(updateRoots_, window.hwnd()) == updateRoots_.end()) { updateRoots_.push_back(window.hwnd()); }
        return false;
    }
    return std::ranges::none_of(windows_, [](const Window* other) { return other->painting_; });
}

void Application::paint_window(HWND handle, bool ahead) {
    // Windows clips WM_PAINT to the client area as it is. Content for the next size is painted whole.
    if (!ahead) { UpdateWindow(handle); }
    rethrow_callback_error();
    // Win32 can defer a transparent child's WM_PAINT behind its siblings. Its composition
    // surface still needs its pending content before the shared tree is committed.
    if ((!ahead && !CompositionWindowTarget::hosts_children(handle)) || !IsWindowVisible(handle)) { return; }
    const auto found = std::ranges::find_if(windows_, [handle](const Window* window) { return window->hwnd() == handle; });
    if (found == windows_.end()) { return; }
    const auto window = *found;
    if (!window->paintPending_ || window->painting_) { return; }
    RECT region{};
    if (ahead) {
        const auto [width, height] = window->client_pixels();
        window->paintRect_ = {0, 0, width, height};
    } else if (GetUpdateRect(handle, &region, FALSE)) { window->paintRect_ = region; }
    ValidateRect(handle, nullptr);
    window->paintPending_ = false;
    window->painting_ = true;
    // As in a message: a window that its own layout or painter retires stays until this is over.
    const auto alive = window->alive_;
    ++window->dispatchDepth_;
    const auto finished = wil::scope_exit([&] {
        if (!*alive) { return; }
        window->paintRect_.reset();
        window->painting_ = false;
        if (--window->dispatchDepth_ == 0 && window->retiring_) { release_retired(*window); }
    });
    window->on_paint();
}

void Application::render(const std::function<void()>& draw) {
    verify_open();
    for (int attempt = 0; attempt != 2; ++attempt) {
        try {
            draw();
            return;
        } catch (...) {
            HRESULT error{};
            try { throw; }
            catch (const winrt::hresult_error& exception) { error = exception.code(); }
            catch (const wil::ResultException& exception) { error = exception.GetErrorCode(); }
            catch (...) { throw; }
            if (attempt != 0 || !graphics().is_device_loss(error)) {
                throw;
            }
            detail::log(LogLevel::warning, "event=draw_device_loss hresult=" + detail::hex(error));
            graphics().recreate();
        }
    }
}

void Application::attach(Window& window) {
    verify_open();
    windows_.push_back(&window);
}
void Application::detach(Window& window) noexcept { std::erase(windows_, &window); }

Window* Application::top_window(HWND hwnd) const noexcept {
    const auto root = hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
    if (!root) { return nullptr; }
    const auto found = std::ranges::find_if(windows_, [root](const Window* window) { return window->top_level() && window->hwnd() == root; });
    return found == windows_.end() ? nullptr : *found;
}

Window* Application::find(HWND hwnd) const noexcept {
    const auto found = std::ranges::find_if(windows_, [hwnd](const Window* window) { return window->hwnd() == hwnd; });
    return !hwnd || found == windows_.end() ? nullptr : *found;
}

void Application::focus_cue(HWND target, bool visible) noexcept {
    auto* top = top_window(target);
    if (!top || top->focusVisible_ == visible) { return; }
    top->focusVisible_ = visible;
    const auto root = top->hwnd();
    // The windows the change reaches may come and go as they repaint.
    const auto windows = windows_;
    for (auto* window : windows) {
        if (std::ranges::find(windows_, window) == windows_.end() || !window->hwnd()) { continue; }
        if (GetAncestor(window->hwnd(), GA_ROOT) != root) { continue; }
        try { window->on_focus_visible(visible); }
        catch (...) { report_error(std::current_exception()); }
    }
}

void Application::note_focus_cue(const MSG& message) noexcept {
    switch (message.message) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        focus_cue(message.hwnd, true);
        break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
    case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK: case WM_XBUTTONDBLCLK:
        focus_cue(message.hwnd, false);
        break;
    default: break;
    }
}

void Application::report_error(std::exception_ptr error) noexcept {
    if (!callbackError_) { callbackError_ = std::move(error); }
}

void Application::rethrow_callback_error() {
    if (callbackError_) { std::rethrow_exception(std::exchange(callbackError_, nullptr)); }
    if (callbacks_ && callbacks_->error) { std::rethrow_exception(std::exchange(callbacks_->error, nullptr)); }
}

bool Application::has_windows() const noexcept {
    return std::ranges::any_of(windows_, [](const Window* window) { return window->top_level() && window->hwnd(); });
}

// Records which window inside each top-level window has the focus, so activation can return it.
void Application::remember_focus() const noexcept {
    const auto focus = GetFocus();
    if (!focus) { return; }
    const auto root = GetAncestor(focus, GA_ROOT);
    for (const auto window : windows_) {
        if (window->top_level() && window->hwnd() == root) {
            window->remember_focus(focus);
            return;
        }
    }
}

void Application::notify_graphics_recreated() {
    const auto snapshot = windows_;
    std::exception_ptr firstError;
    for (auto window : snapshot) {
        if (std::ranges::find(windows_, window) != windows_.end() && window->hwnd()) {
            const Window::DispatchScope dispatch{window};
            try {
                window->release_graphics_resources();
                if (window->hwnd() && !window->retiring_) { window->on_graphics_recreated(); }
                if (std::ranges::find(windows_, window) != windows_.end() && window->hwnd() && !window->retiring_) {
                    window->invalidate();
                }
            } catch (...) { if (!firstError) { firstError = std::current_exception(); } }
        }
    }
    if (firstError) { std::rethrow_exception(firstError); }
}

// UISettings raises its events on a worker thread; the refresh runs on the UI thread, while the
// application still accepts callbacks.
void Application::watch_appearance() noexcept {
    try {
        auto watch = std::make_unique<AppearanceWatch>();
        watch->settings = winrt::Windows::UI::ViewManagement::UISettings{};
        const auto changed = [state = std::weak_ptr{callbacks_}, this](const auto&, const auto&) {
            if (const auto alive = state.lock()) { (void)enqueue(alive, [this] { refresh_appearance(); }); }
        };
        watch->colors = watch->settings.ColorValuesChanged(winrt::auto_revoke, changed);
        watch->textScale = watch->settings.TextScaleFactorChanged(winrt::auto_revoke, changed);
        appearanceWatch_ = std::move(watch);
    } catch (...) {
        detail::log(LogLevel::warning, "event=appearance_events_unavailable");
    }
}

// Reads the appearance again and, when it changed, tells every window and then the subscribers.
void Application::refresh_appearance() {
    if (closing_ || closed_) { return; }
    const auto now = Appearance::current();
    if (now == appearance_) { return; }
    appearance_ = now;
    detail::log(LogLevel::info, std::string{"event=appearance_changed dark="} + (now.dark ? "1" : "0") +
        " high_contrast=" + (now.highContrast ? "1" : "0"));
    const auto snapshot = windows_;
    std::exception_ptr firstError;
    const auto live = [&](Window* window) { return std::ranges::find(windows_, window) != windows_.end() && window->hwnd(); };
    for (auto window : snapshot) {
        if (!live(window)) { continue; }
        try {
            window->on_appearance_changed();
            if (live(window)) { window->invalidate(); }
        } catch (...) { if (!firstError) { firstError = std::current_exception(); } }
    }
    try { appearanceChanged_.emit(appearance_); }
    catch (...) { if (!firstError) { firstError = std::current_exception(); } }
    if (firstError) { std::rethrow_exception(firstError); }
}

std::vector<Window*> Application::windows_around(HWND target) const {
    std::vector<Window*> chain;
    for (auto hwnd = target; hwnd; hwnd = GetParent(hwnd)) {
        const auto found = std::ranges::find(windows_, hwnd, &Window::hwnd);
        if (found != windows_.end()) { chain.push_back(*found); }
        if (!(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD)) { break; }
    }
    return chain;
}

bool Application::offer_key(HWND target, const KeyEvent& key, std::uint64_t press, KeyStage stage) {
    for (auto* window : windows_around(target)) {
        // A handler can destroy windows, this one included.
        if (std::ranges::find(windows_, window) != windows_.end() && window->hwnd() && (window->*stage)(key, press)) { return true; }
    }
    return false;
}

bool Application::wants_unhandled_key(HWND target, const MSG* message) const {
    // This was settled before the key previews, which can connect the first handler.
    if (message && message == key_.message) { return key_.late; }
    return std::ranges::any_of(windows_around(target), &Window::has_unhandled_key_handlers);
}

bool Application::types_late(const MSG& message) const {
    // Alt alone shows the underlined letters of a dialog. A native control gets its keys as ever.
    if (message.wParam == VK_MENU || !find(message.hwnd) || !wants_unhandled_key(message.hwnd, nullptr)) { return false; }
    UINT wants{};
    switch (message.wParam) {
    case VK_TAB: wants = DLGC_WANTTAB; break;
    case VK_RETURN: case VK_ESCAPE: break;
    case VK_CANCEL: case VK_EXECUTE: wants = DLGC_WANTCHARS; break;
    case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN: wants = DLGC_WANTARROWS; break;
    default: return true;
    }
    // The dialog manager uses the others, unless the window asks for them.
    return message.message == WM_SYSKEYDOWN ||
        (SendMessageW(message.hwnd, WM_GETDLGCODE, message.wParam, reinterpret_cast<LPARAM>(&message)) & (wants | DLGC_WANTMESSAGE));
}

bool Application::offer_unhandled(HWND hwnd, WPARAM wparam, LPARAM lparam) {
    const auto* message = key_.message;
    const bool ours = message && message->hwnd == hwnd && message->wParam == wparam && message->lParam == lparam;
    if (ours && !key_.late) { return false; }
    // A key from elsewhere, such as the message loop of a dialog, comes after every connection.
    const auto press = ours ? key_.press : presses_ + 1;
    if (!offer_key(hwnd, detail::key_press(wparam, lparam), press, &Window::unhandled_key)) { return false; }
    if (ours) { key_.used = true; }
    return true;
}

int Application::run() {
    verify_open();
    for (;;) {
        rethrow_callback_error();
        if (!has_windows()) { return 0; }
        commit();
        HANDLE handles[2]{graphics().removed_event(), graphics().adapters_changed_event()};
        const DWORD count = handles[1] ? 2u : 1u;
        // MsgWaitForMultipleObjectsEx with MWMO_INPUTAVAILABLE returns queued input immediately
        // without inspecting handles, so check signaled graphics events non-blockingly first.
        auto wait = WaitForMultipleObjects(count, handles, FALSE, 0);
        if (wait == WAIT_TIMEOUT) {
            wait = MsgWaitForMultipleObjectsEx(count, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        THROW_LAST_ERROR_IF(wait == WAIT_FAILED);
        if (wait == WAIT_OBJECT_0) {
            detail::log(LogLevel::warning, "event=device_removed hresult=" + detail::hex(graphics().d3d_device()->GetDeviceRemovedReason()));
            graphics().recreate();
        } else if (count == 2 && wait == WAIT_OBJECT_0 + 1) {
            (void)graphics().try_recover_hardware();
        }
        MSG message{};
        for (int dispatched = 0; dispatched != 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++dispatched) {
            if (message.message == WM_QUIT) {
                rethrow_callback_error();
                return static_cast<int>(message.wParam);
            }
            // Counted before any handler runs: one that is connected now starts with the next press.
            const bool pressed = message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN;
            if (pressed) { ++presses_; }
            // A handler can run a message loop of its own.
            const auto outer = std::exchange(key_, {pressed ? &message : nullptr, presses_, pressed && types_late(message), false});
            const auto restore = wil::scope_exit([&] { key_ = outer; });
            // Keys and presses in native controls count for the focus cue too.
            note_focus_cue(message);
            // Key previews come first, so an accelerator works wherever the focus is.
            bool handled = pressed &&
                offer_key(message.hwnd, detail::key_press(message.wParam, message.lParam), key_.press, &Window::preview_key);
            if (!handled && key_.late) {
                DispatchMessageW(&message);
                // Translating also changes what a dead key does to the next one.
                if (!key_.used) { TranslateMessage(&message); }
                handled = true;
            }
            for (const auto window : windows_) {
                if (handled) { break; }
                const auto root = window->hwnd();
                if (window->top_level() && root && (message.hwnd == root || IsChild(root, message.hwnd))) {
                    // A retained control can receive keyboard input on the dialog root itself.
                    // IsDialogMessage handles that HWND as a dialog even when it wants text.
                    if (root == message.hwnd && (message.message == WM_KEYDOWN ||
                        message.message == WM_KEYUP || message.message == WM_CHAR)) {
                        const auto code = SendMessageW(root, WM_GETDLGCODE, message.wParam,
                            reinterpret_cast<LPARAM>(&message));
                        const auto wants = message.wParam == VK_TAB ? DLGC_WANTTAB :
                            (message.wParam == VK_RETURN || message.wParam == VK_ESCAPE) ? DLGC_WANTMESSAGE :
                            DLGC_WANTCHARS;
                        if (code & (wants | DLGC_WANTMESSAGE)) { break; }
                    }
                    handled = IsDialogMessageW(root, &message) != FALSE;
                    break;
                }
            }
            if (!handled) { TranslateMessage(&message); DispatchMessageW(&message); }
            commit();
            remember_focus();
            rethrow_callback_error();
        }
    }
}

}
