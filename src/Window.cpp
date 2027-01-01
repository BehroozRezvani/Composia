#include <composia/Window.hpp>
#include <composia/Application.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include "WindowHelpers.hpp"
#include <UIAutomation.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <climits>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

namespace composia {
struct Window::TextRendering {
    HMONITOR monitor{};
    D2D1_TEXT_ANTIALIAS_MODE mode{D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE};
    wil::com_ptr<IDWriteRenderingParams> params;
};

void Window::apply_text_smoothing(ScopedSurfaceDraw& draw) {
    const auto monitor = MonitorFromWindow(hwnd(), MONITOR_DEFAULTTONEAREST);
    if (!textRendering_ || textRendering_->monitor != monitor) {
        auto settings = std::make_unique<TextRendering>();
        settings->monitor = monitor;
        BOOL smooth{};
        UINT type{};
        if (SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smooth, 0)) {
            if (!smooth) { settings->mode = D2D1_TEXT_ANTIALIAS_MODE_ALIASED; }
            else if (SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0) && type == FE_FONTSMOOTHINGCLEARTYPE &&
                SUCCEEDED(draw.text_factory()->CreateMonitorRenderingParams(monitor, settings->params.put())) &&
                settings->params->GetPixelGeometry() != DWRITE_PIXEL_GEOMETRY_FLAT && settings->params->GetClearTypeLevel() > 0) {
                settings->mode = D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE;
            }
        }
        textRendering_ = std::move(settings);
    }
    draw.context()->SetTextRenderingParams(textRendering_->mode == D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE ? textRendering_->params.get() : nullptr);
    draw.context()->SetTextAntialiasMode(textRendering_->mode);
}

namespace {
constexpr wchar_t windowClass[] = L"Composia.Window";
constexpr wchar_t doubleClickClass[] = L"Composia.ElementWindow";
constexpr wchar_t handlerProperty[] = L"Composia.NotificationHandler";

// The Composia window behind an HWND of this thread, or null.
Window* window_from(HWND hwnd) noexcept {
    if (!hwnd || GetWindowThreadProcessId(hwnd, nullptr) != GetCurrentThreadId()) { return nullptr; }
    wchar_t name[std::size(doubleClickClass)+1]{};
    if (!GetClassNameW(hwnd, name, static_cast<int>(std::size(name))) ||
        (std::wcscmp(name, windowClass) && std::wcscmp(name, doubleClickClass))) { return nullptr; }
    return reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

BOOL CALLBACK collect_window(HWND hwnd, LPARAM context) noexcept {
    try {
        reinterpret_cast<std::vector<HWND>*>(context)->push_back(hwnd);
        return TRUE;
    } catch (...) { return FALSE; }
}

// The control a notification names: lparam for WM_COMMAND, WM_CTLCOLOR*, and the scroll
// messages, the header for WM_NOTIFY, and the item for WM_DRAWITEM. Menus name no control.
HWND notification_source(UINT message, LPARAM lparam) noexcept {
    switch (message) {
    case WM_COMMAND:
    case WM_HSCROLL:
    case WM_VSCROLL:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORSCROLLBAR:
        return reinterpret_cast<HWND>(lparam);
    case WM_NOTIFY:
        return lparam ? reinterpret_cast<const NMHDR*>(lparam)->hwndFrom : nullptr;
    case WM_DRAWITEM: {
        const auto item = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
        return item && item->CtlType != ODT_MENU ? item->hwndItem : nullptr;
    }
    default:
        return nullptr;
    }
}

// Composite controls send notifications from inner windows, such as a combo box's edit field,
// so the search continues through the ancestors up to the parent window.
NotificationHandler* notification_handler(HWND parent, HWND control) noexcept {
    const auto thread = GetCurrentThreadId();
    for (auto current = control; current && current != parent; current = GetParent(current)) {
        if (GetWindowThreadProcessId(current, nullptr) != thread) { return nullptr; }
        if (const auto handler = static_cast<NotificationHandler*>(GetPropW(current, handlerProperty))) { return handler; }
    }
    return nullptr;
}
}

namespace {
Window::Options with_content(Window::Content content) {
    Window::Options options;
    options.content = content;
    return options;
}
Window::Options with_extended_style(DWORD extendedStyle) {
    Window::Options options;
    options.extendedStyle = extendedStyle;
    return options;
}
}

Window::Window(Application& application, std::wstring_view title, int widthDip, int heightDip, Content content, HWND parent)
    : Window(application, title, widthDip, heightDip, with_content(content), parent) {}

Window::Window(Application& application, std::wstring_view title, int widthDip, int heightDip, HWND parent, DWORD extendedStyle)
    : Window(application, title, widthDip, heightDip, parent, extendedStyle, false) {}

Window::Window(Application& application, std::wstring_view title, int widthDip, int heightDip, HWND parent, DWORD extendedStyle, bool doubleClicks)
    : Window(application, title, widthDip, heightDip, parent, with_extended_style(extendedStyle), doubleClicks) {}

Window::Window(Application& application, std::wstring_view title, int widthDip, int heightDip, const Options& options, HWND parent)
    : Window(application, title, widthDip, heightDip, parent, options, false) {}

Window::Window(Application& application, std::wstring_view title, int widthDip, int heightDip, HWND parent, const Options& options, bool doubleClicks)
    : application_(application), topLevel_(parent == nullptr),
      unredirected_(options.content == Content::composition || (options.extendedStyle & WS_EX_NOREDIRECTIONBITMAP) != 0) {
    application_.verify_open();
    THROW_HR_IF(E_INVALIDARG, parent && (options.corners != Corners::system || options.shadow || options.border != Border::system));
    if (options.frame != Frame::standard) {
        THROW_HR_IF(E_INVALIDARG, parent || options.style);
        frame_ = std::make_unique<CustomFrame>();
        frame_->extended = options.frame == Frame::extended;
        frame_->resizable = options.frame != Frame::borderless;
    }
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = window_proc;
    wc.style = doubleClicks ? CS_DBLCLKS : 0;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = doubleClicks ? doubleClickClass : windowClass;
    if (!RegisterClassExW(&wc)) {
        THROW_LAST_ERROR_IF(GetLastError() != ERROR_CLASS_ALREADY_EXISTS);
    }

    const auto initialDpi = parent ? GetDpiForWindow(parent) : options.owner ? GetDpiForWindow(options.owner) : GetDpiForSystem();
    DWORD style = options.style.value_or(parent ? WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS | WS_VISIBLE
                                                : WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN);
    if (parent) { style = (style | WS_CHILD) & ~WS_POPUP; }
    if (frame_ && !frame_->resizable) {
        style = WS_POPUP | WS_CLIPCHILDREN | (options.owner ? 0 : WS_MINIMIZEBOX | WS_SYSMENU);
    }
    DWORD extendedStyle = options.extendedStyle | (parent ? 0 : WS_EX_CONTROLPARENT) | (unredirected_ ? WS_EX_NOREDIRECTIONBITMAP : 0);
    RECT bounds{0, 0, MulDiv(widthDip, initialDpi, 96), MulDiv(heightDip, initialDpi, 96)};
    if (!frame_) { THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&bounds, style, FALSE, extendedStyle, initialDpi)); }
    const std::wstring ownedTitle{title};
    auto handle = CreateWindowExW(extendedStyle, wc.lpszClassName, ownedTitle.c_str(), style,
        parent ? 0 : CW_USEDEFAULT, parent ? 0 : CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
        parent ? parent : options.owner, nullptr, instance, this);
    hwnd_.reset(handle);
    // Unwinding after a throw skips ~Window; detach window_proc before ~unique_hwnd destroys the HWND.
    auto rollback = wil::scope_exit([&] noexcept {
        if (hwnd_) { SetWindowLongPtrW(hwnd_.get(), GWLP_USERDATA, 0); }
    });
    rethrow_callback_error();
    THROW_LAST_ERROR_IF_NULL(handle);
    const auto actualDpi = GetDpiForWindow(handle);
    if (actualDpi != initialDpi && actualDpi != 0) {
        bounds = {0, 0, MulDiv(widthDip, actualDpi, 96), MulDiv(heightDip, actualDpi, 96)};
        if (!frame_) { THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&bounds, style, FALSE, extendedStyle, actualDpi)); }
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, 0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        rethrow_callback_error();
    }
    if (options.border == Border::none) {
        const COLORREF color = DWMWA_COLOR_NONE;
        (void)DwmSetWindowAttribute(handle, DWMWA_BORDER_COLOR, &color, sizeof(color));
    }
    if (options.corners != Corners::system) {
        const auto corners = options.corners == Corners::round ? DWMWCP_ROUND
            : options.corners == Corners::round_small ? DWMWCP_ROUNDSMALL : DWMWCP_DONOTROUND;
        (void)DwmSetWindowAttribute(handle, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    }
    if (extended_frame()) {
        extend_frame(handle);
    } else if (options.shadow) {
        const MARGINS margins{0, 0, 0, 1};
        (void)DwmExtendFrameIntoClientArea(handle, &margins);
    }
    reportedEnabled_ = enabled();
    application_.attach(*this);
    rollback.release();
    // Pick the default once, after creation and its possible DPI correction.
    // A trip through full screen can temporarily remove WS_THICKFRAME.
    synchronized_ = topLevel_ && options.content == Content::composition && (style & WS_THICKFRAME);
}

Window::~Window() {
    *alive_ = false;
    const bool served = automationProvider_ != nullptr;
    // Subscribers such as an Accessible may outlive this object; they must let go of it first.
    try { notify_destroy(); } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    application_.detach(*this);
    if (hwnd_) {
        update_non_rude(hwnd_.get(), false);
        // Lets UI Automation release what it holds for this window.
        if (served) { (void)UiaReturnRawElementProvider(hwnd_.get(), 0, 0, nullptr); }
        SetWindowLongPtrW(hwnd_.get(), GWLP_USERDATA, 0);
    }
    set_automation_provider(nullptr);
}

HWND Window::require_hwnd() const {
    application_.verify_thread();
    THROW_HR_IF(HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE), !hwnd_);
    return hwnd();
}

void Window::show(int command) { ShowWindow(require_hwnd(), command); }
void Window::invalidate() {
    THROW_IF_WIN32_BOOL_FALSE(InvalidateRect(require_hwnd(), nullptr, FALSE));
    paintPending_ = true;
}

void Window::invalidate(layout::Rect bounds) {
    const auto handle = require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !std::isfinite(bounds.x) || !std::isfinite(bounds.y) || !std::isfinite(bounds.width) ||
        !std::isfinite(bounds.height) || bounds.width < 0 || bounds.height < 0);
    if (bounds.width == 0 || bounds.height == 0) { return; }
    const auto factor = static_cast<double>(dpi()) / 96.0;
    const auto pixel = [](double value) {
        return static_cast<LONG>(std::clamp(value, static_cast<double>(INT_MIN), static_cast<double>(INT_MAX)));
    };
    const RECT area{pixel(std::floor(bounds.x * factor)), pixel(std::floor(bounds.y * factor)),
        pixel(std::ceil((static_cast<double>(bounds.x) + bounds.width) * factor)),
        pixel(std::ceil((static_cast<double>(bounds.y) + bounds.height) * factor))};
    THROW_IF_WIN32_BOOL_FALSE(InvalidateRect(handle, &area, FALSE));
    paintPending_ = true;
}

void Window::center_on(HWND other) {
    const auto handle = require_hwnd();
    if (!topLevel_ || !other) { return; }
    RECT self{}, around{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(handle, &self));
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(other, MONITOR_DEFAULTTONEAREST), &monitor));
    if (IsIconic(other)) {
        around = monitor.rcWork;
    } else {
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(other, &around));
    }
    const auto& work = monitor.rcWork;
    const auto position_for = [&](const RECT& box) noexcept -> POINT {
        const auto w = box.right - box.left, h = box.bottom - box.top;
        return {
            std::clamp(around.left + (around.right - around.left - w) / 2, work.left, std::max(work.left, work.right - w)),
            std::clamp(around.top + (around.bottom - around.top - h) / 2, work.top, std::max(work.top, work.bottom - h))
        };
    };
    const auto alive = alive_;
    auto prior = std::exchange(callbackError_, nullptr);
    const auto restore = wil::scope_exit([&] noexcept {
        if (*alive && prior) { callbackError_ = std::move(prior); }
    });
    const auto move = [&](POINT to) {
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, to.x, to.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
        if (!*alive) { return false; }
        if (callbackError_) {
            auto error = callbackError_;
            std::rethrow_exception(error);
        }
        return hwnd() == handle;
    };
    const auto beforeDpi = dpi();
    const auto beforeDpiChanges = dpiChanges_;
    if (!move(position_for(self))) { return; }
    if (dpi() != beforeDpi || dpiChanges_ != beforeDpiChanges) {
        THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(handle, &self));
        const auto recentered = position_for(self);
        if (recentered.x != self.left || recentered.y != self.top) { (void)move(recentered); }
    }
}

void Window::set_bounds(layout::Rect bounds) { detail::place(require_hwnd(), bounds); }
void Window::set_minimum_size(layout::Size client) {
    (void)require_hwnd();
    const auto valid = [](float dips) { return dips >= 0 && dips <= 1 << 24; };
    THROW_HR_IF(E_INVALIDARG, !topLevel_ || !valid(client.width) || !valid(client.height));
    minimum_ = client;
}

UINT Window::dpi() const noexcept { return GetDpiForWindow(hwnd()); }

SIZE Window::client_pixels() const {
    const auto handle = require_hwnd();
    if (next_) { return *next_; }
    RECT rect{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &rect));
    return {rect.right - rect.left, rect.bottom - rect.top};
}

Connection Window::connect(KeyHandlers& handlers, std::function<bool(const KeyEvent&)> handler) const {
    if (!handler) { throw std::invalid_argument("Keys need a handler"); }
    std::erase_if(handlers, [](const auto& each) { return !each->active; });
    auto slot = std::make_shared<KeyHandler>(KeyHandler{application_.presses_, std::move(handler)});
    Connection connection;
    connection.disconnect_ = [weak = std::weak_ptr{slot}] noexcept {
        if (const auto current = weak.lock()) {
            current->active = false;
            if (!current->calls) { current->handler = nullptr; }
        }
    };
    handlers.push_back(std::move(slot));
    return connection;
}
Connection Window::on_key_preview(std::function<bool(const KeyEvent&)> handler) { return connect(keyPreviews_, std::move(handler)); }
Connection Window::on_key_unhandled(std::function<bool(const KeyEvent&)> handler) { return connect(unhandledKeys_, std::move(handler)); }

bool Window::offer(const KeyHandlers& handlers, const KeyEvent& key, std::uint64_t press) {
    // Handlers connected during a key press take effect from the next one.
    const auto snapshot = handlers;
    for (const auto& each : snapshot) {
        if (!each->active || each->since >= press) { continue; }
        ++each->calls;
        const auto finish = wil::scope_exit([&] noexcept {
            if (--each->calls == 0 && !each->active) { each->handler = nullptr; }
        });
        if (each->handler(key)) { return true; }
    }
    return false;
}
bool Window::preview_key(const KeyEvent& key, std::uint64_t press) { return offer(keyPreviews_, key, press); }
bool Window::unhandled_key(const KeyEvent& key, std::uint64_t press) { return offer(unhandledKeys_, key, press); }
bool Window::has_unhandled_key_handlers() const noexcept {
    return std::ranges::any_of(unhandledKeys_, [](const auto& each) { return each->active; });
}

void Window::focus() { SetFocus(require_hwnd()); }
bool Window::focused() const noexcept { return hwnd_ && GetFocus() == hwnd_.get(); }
void Window::set_enabled(bool value) { EnableWindow(require_hwnd(), value); }
bool Window::enabled() const noexcept { return detail::effectively_enabled(hwnd_.get()); }

void Window::capture_pointer() {
    const auto alive = alive_;
    const auto handle = require_hwnd();
    SetCapture(handle);
    if (*alive) { captured_ = GetCapture() == handle; }
}

void Window::release_pointer() noexcept {
    if (!captured_) { return; }
    captured_ = false;
    if (hwnd_ && GetCapture() == hwnd_.get()) { ReleaseCapture(); }
}

float Window::scale() const noexcept {
    const auto value = dpi();
    return value ? static_cast<float>(value) / 96.0f : 1.0f;
}

layout::Point Window::to_dips(POINT pixels) const noexcept {
    const auto factor = scale();
    return {static_cast<float>(pixels.x) / factor, static_cast<float>(pixels.y) / factor};
}

layout::Point Window::pointer_position(LPARAM lparam) const noexcept {
    return to_dips({static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))});
}

layout::Point Window::pointer_position_from_screen(LPARAM lparam) const {
    POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
    THROW_IF_WIN32_BOOL_FALSE(ScreenToClient(require_hwnd(), &point));
    return to_dips(point);
}

layout::Rect Window::client_bounds() const {
    const auto pixels = client_pixels();
    const auto factor = scale();
    return {0, 0, static_cast<float>(pixels.cx) / factor, static_cast<float>(pixels.cy) / factor};
}

void Window::set_automation_provider(IRawElementProviderSimple* provider) noexcept {
    if (provider) { provider->AddRef(); }
    if (automationProvider_) { automationProvider_->Release(); }
    automationProvider_ = provider;
}

void Window::set_dark_title_bar(bool dark) {
    const auto handle = require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !topLevel_);
    const BOOL value = dark ? TRUE : FALSE;
    // Windows 10 before version 2004 knows DWMWA_USE_IMMERSIVE_DARK_MODE as 19.
    if (FAILED(DwmSetWindowAttribute(handle, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value)))) {
        THROW_IF_FAILED(DwmSetWindowAttribute(handle, 19, &value, sizeof(value)));
    }
}

bool Window::set_backdrop(Backdrop backdrop) {
    const auto handle = require_hwnd();
    THROW_HR_IF(E_INVALIDARG, !topLevel_);
    // A redirection bitmap covers the material even when DWM accepts the request.
    if (!unredirected_) { return false; }
    const auto type = backdrop == Backdrop::mica ? DWMSBT_MAINWINDOW
        : backdrop == Backdrop::acrylic ? DWMSBT_TRANSIENTWINDOW : DWMSBT_NONE;
    return SUCCEEDED(DwmSetWindowAttribute(handle, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type)));
}

void Window::set_synchronized_resize(bool enabled) {
    (void)require_hwnd();
    THROW_HR_IF_MSG(E_INVALIDARG, !topLevel_, "Set synchronized resize on the top-level window, not a child pane");
    THROW_HR_IF_MSG(E_INVALIDARG, !unredirected_, "Synchronized resize needs Window::Content::composition at creation");
    synchronized_ = enabled;
    if (!enabled) { next_.reset(); prepared_.reset(); }
}

void Window::group_resizes(const std::function<void()>& change) {
    (void)require_hwnd();
    if (grouped_) { change(); return; }
    grouped_ = true;
    frameAwaited_ = false;
    const auto done = wil::scope_exit([this, alive = alive_] { if (*alive) { grouped_ = false; } });
    change();
}

void Window::set_notification_handler(HWND control, NotificationHandler* handler) {
    if (!handler) {
        if (control) { RemovePropW(control, handlerProperty); }
        return;
    }
    THROW_HR_IF(E_INVALIDARG, !control || GetWindowThreadProcessId(control, nullptr) != GetCurrentThreadId());
    THROW_IF_WIN32_BOOL_FALSE(SetPropW(control, handlerProperty, handler));
}

void Window::rethrow_callback_error() {
    if (callbackError_) {
        std::rethrow_exception(callbackError_);
    }
}

Window::DispatchScope::~DispatchScope() noexcept {
    if (window && *alive && --window->dispatchDepth_ == 0 && window->retiring_) {
        window->application_.release_retired(*window);
    }
}

LRESULT CALLBACK Window::window_proc(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) {
        return DefWindowProcW(handle, message, wparam, lparam);
    }
    if (message == WM_NCDESTROY) {
        if (self->frame_ && self->frame_->nonRude) {
            if (GetPropW(handle, L"NonRudeHWND") == reinterpret_cast<HANDLE>(TRUE)) {
                RemovePropW(handle, L"NonRudeHWND");
            }
            self->frame_->nonRude = false;
        }
        SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
        // An external DestroyWindow must not leave an owning wrapper with a stale handle.
        if (self->hwnd_.get() == handle) {
            (void)self->hwnd_.release();
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    }
    // A handler may destroy the window; nothing here touches it after that.
    const auto alive = self->alive_;
    ++self->dispatchDepth_;
    LRESULT result{};
    try {
        result = self->dispatch(handle, message, wparam, lparam);
        if (message == WM_NCCALCSIZE && wparam && *alive) {
            self->prepare_resize(reinterpret_cast<const NCCALCSIZE_PARAMS*>(lparam)->rgrc[0]);
        }
    } catch (...) {
        if (*alive) {
            auto error = std::current_exception();
            if (!self->callbackError_) {
                self->callbackError_ = error;
            }
            self->application_.report_error(std::move(error));
        }
        // The result stays 0, or the frame's answer if only preparing the new size failed.
    }
    if (*alive && --self->dispatchDepth_ == 0 && self->retiring_) { self->application_.release_retired(*self); }
    return result;
}

// Windows gives the window its new frame as soon as WM_NCCALCSIZE returns. Content that is committed
// by then can reach the screen in the same frame.
void Window::prepare_resize(const RECT& client) {
    const auto handle = hwnd_.get();
    RECT now{};
    const SIZE next{client.right - client.left, client.bottom - client.top};
    if (!synchronized_ || !handle || !GetClientRect(handle, &now) || (next.cx == now.right && next.cy == now.bottom)) { return; }
    next_.reset();
    prepared_.reset();
    if (next.cx <= 0 || next.cy <= 0 || !IsWindowVisible(handle) || IsIconic(handle) || !application_.can_prepare(*this)) { return; }
    const auto alive = alive_;
    next_ = next;
    const auto done = wil::scope_exit([&] { if (*alive) { next_.reset(); } });
    application_.update(*this, [this] { on_resize(); }, !grouped_ || !frameAwaited_);
    if (!*alive) { return; }
    frameAwaited_ = true;
    if (next_) { prepared_ = {next, dpi()}; }
}

void Window::update_hover(bool inside) {
    if (hovered_ == inside) { return; }
    hovered_ = inside;
    const auto alive = alive_.get();
    on_hover(inside);
    if (*alive && hwnd_) { hoverChanged_.emit(inside); }
}

void Window::notify_capture_lost() {
    const auto alive = alive_.get();
    on_capture_lost();
    if (*alive && hwnd_) { captureLost_.emit(); }
}

void Window::refresh_enabled() {
    const bool now = enabled();
    if (now == reportedEnabled_) { return; }
    reportedEnabled_ = now;
    const DispatchScope dispatch{this};   // A child may be notified outside its own dispatch.
    on_enabled(now);
    if (*dispatch.alive && hwnd_) { enabledChanged_.emit(now); }
}

// WM_ENABLE reaches only the window whose own state changed, but enabled() also depends on the
// ancestors, so every Composia window below it is refreshed too.
void Window::propagate_enabled() {
    std::vector<HWND> descendants;
    EnumChildWindows(hwnd_.get(), collect_window, reinterpret_cast<LPARAM>(&descendants));
    std::exception_ptr firstError;
    const auto refresh = [&](Window& window) {
        try { window.refresh_enabled(); }
        catch (...) { if (!firstError) { firstError = std::current_exception(); } }
    };
    refresh(*this);
    for (const auto child : descendants) {
        // A callback may have destroyed later windows; window_from rejects those handles.
        if (const auto window = window_from(child)) { refresh(*window); }
    }
    if (firstError) { std::rethrow_exception(firstError); }
}

void Window::remember_focus(HWND focus) noexcept {
    if (!focus || !hwnd_ || (focus != hwnd_.get() && !IsChild(hwnd_.get(), focus))) { return; }
    lastFocus_ = focus;
    lastPane_ = nullptr;
    if (focus == hwnd_.get()) { return; }
    // The nearest of our windows around it, while that can be told: a native control can be gone later.
    for (auto around = GetAncestor(focus, GA_PARENT); around && around != hwnd_.get(); around = GetAncestor(around, GA_PARENT)) {
        if (application_.find(around)) { lastPane_ = around; return; }
    }
}

HWND Window::focus_inside() const noexcept {
    const auto root = GetAncestor(hwnd_.get(), GA_ROOT);
    if (const auto focus = GetFocus(); focus && GetAncestor(focus, GA_ROOT) == root) { return focus; }
    const auto* top = topLevel_ ? this : application_.top_window(hwnd_.get());
    return top ? top->lastFocus_ : nullptr;
}

unsigned Window::showing() const noexcept {
    unsigned count{};
    for (auto hwnd = hwnd_.get(); hwnd; hwnd = GetAncestor(hwnd, GA_PARENT)) {
        if (const auto* window = application_.find(hwnd)) { count += window->showings_; }
    }
    return count;
}

// Default activation focuses the top-level window itself. Instead, the window inside it that had
// the focus before deactivation gets it back, as the dialog manager does. If a native control can no
// longer have it, the pane around it does, which knows where to go on.
bool Window::restore_focus() {
    const auto takes = [this](HWND hwnd) { return IsChild(hwnd_.get(), hwnd) && IsWindowVisible(hwnd) && detail::effectively_enabled(hwnd); };
    auto target = lastFocus_;
    if (!target || target == hwnd_.get()) { return false; }
    if (!takes(target)) {
        for (target = lastPane_; target && !(application_.find(target) && takes(target)); target = GetAncestor(target, GA_PARENT)) {
            if (target == hwnd_.get()) { return false; }
        }
    }
    if (!target) { return false; }
    SetFocus(target);
    return GetFocus() == target;
}

void Window::notify_destroy() {
    if (destroyNotified_ || !hwnd_) { return; }
    destroyNotified_ = true;
    destroying_.emit();
}

// Keeps the hover, capture, focus, and enabled state current before on_message sees the message,
// so overrides can rely on it whether or not they handle the message themselves.
bool Window::focus_visible() const noexcept {
    const auto* top = topLevel_ ? this : application_.top_window(hwnd_.get());
    return top && top->focusVisible_;
}

void Window::track(UINT message, WPARAM wparam, LPARAM lparam) {
    // Also for messages that do not come through Application::run's loop, as when sent.
    MSG input{};
    input.hwnd = hwnd_.get();
    input.message = message;
    input.wParam = wparam;
    input.lParam = lparam;
    const auto* alive = alive_.get();   // window_proc holds this flag throughout dispatch.
    application_.note_focus_cue(input);
    if (!*alive || hwnd_.get() != input.hwnd) { return; }
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK: {
        // While this window has captured the pointer, these messages also arrive from outside the
        // client area, and Windows reports no leave until the capture ends.
        RECT client{};
        const POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
        const bool inside = hwnd_ && GetClientRect(hwnd_.get(), &client) && PtInRect(&client, point);
        if (inside && !tracking_ && !(frame_ && frame_->overMaximize)) {
            TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_.get(), 0};
            if (TrackMouseEvent(&tracking)) { tracking_ = true; }
        }
        update_hover(inside);
        break;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (!frame_ || !frame_->overMaximize) { update_hover(false); }
        break;
    case WM_SHOWWINDOW:
        if (!wparam && lparam != 0) {
            tracking_ = false;
            if (frame_) { frame_->overMaximize = false; }
            update_hover(false);
        }
        break;
    case WM_WINDOWPOSCHANGED:
        if (const auto* pos = reinterpret_cast<const WINDOWPOS*>(lparam); pos && (pos->flags & SWP_HIDEWINDOW)) {
            tracking_ = false;
            if (frame_) { frame_->overMaximize = false; }
            update_hover(false);
        }
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (message == WM_SETFOCUS) { focusSource_ = reinterpret_cast<HWND>(wparam); }
        on_focus(message == WM_SETFOCUS);
        if (*alive && hwnd_) { focusChanged_.emit(message == WM_SETFOCUS); }
        break;
    case WM_ACTIVATE:
        // Minimizing clears the focus before deactivating, so the message loop also records it.
        if (topLevel_ && LOWORD(wparam) == WA_INACTIVE) { remember_focus(GetFocus()); }
        break;
    case WM_CAPTURECHANGED:
        if (captured_ && reinterpret_cast<HWND>(lparam) != hwnd_.get()) {
            captured_ = false;
            notify_capture_lost();
        }
        break;
    case WM_CANCELMODE:
        if (captured_) {
            captured_ = false;  // The WM_CAPTURECHANGED that ReleaseCapture sends is not a second loss.
            ReleaseCapture();
            if (*alive && hwnd_) { notify_capture_lost(); }
        }
        break;
    case WM_ENABLE:
        propagate_enabled();
        break;
    case WM_WINDOWPOSCHANGING:
        // ShowWindow comes here too. A minimized window is still visible in this sense.
        if ((reinterpret_cast<const WINDOWPOS*>(lparam)->flags & SWP_SHOWWINDOW) &&
            !(GetWindowLongPtrW(hwnd_.get(), GWL_STYLE) & WS_VISIBLE)) { ++showings_; }
        // A handler that chooses a size while one is prepared runs again once Windows has applied that.
        if (!(reinterpret_cast<const WINDOWPOS*>(lparam)->flags & SWP_NOSIZE)) { next_.reset(); prepared_.reset(); }
        break;
    case WM_DPICHANGED:
        ++dpiChanges_;
        break;
    case WM_MOVE:
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        // A top-level move also moves its child canvases. Repaint the whole affected surface
        // when its monitor or tuning changes so old and new glyphs never share one frame.
        for (auto* window : application_.windows_) {
            if (!window->textRendering_ || !window->hwnd()) { continue; }
            if (message == WM_MOVE && (window != this && !IsChild(hwnd(), window->hwnd()))) { continue; }
            if (message == WM_MOVE && window->textRendering_->monitor == MonitorFromWindow(window->hwnd(), MONITOR_DEFAULTTONEAREST)) { continue; }
            window->textRendering_.reset();
            window->invalidate();
        }
        if (message != WM_SETTINGCHANGE) { break; }
        [[fallthrough]];
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        // Windows announces appearance changes to top-level windows. The application reads the
        // settings again and tells every window only if they changed.
        if (topLevel_) { application_.refresh_appearance(); }
        break;
    case WM_DESTROY: {
        hovered_ = tracking_ = false;
        lastFocus_ = lastPane_ = nullptr;
        if (captured_) {
            captured_ = false;
            ReleaseCapture();
        }
        if (!*alive) { return; }
        const auto releaseProvider = wil::scope_exit([this, alive, handle = input.hwnd, served = automationProvider_ != nullptr] {
            if (*alive && served) { (void)UiaReturnRawElementProvider(handle, 0, 0, nullptr); }
            if (*alive) { set_automation_provider(nullptr); }
        });
        notify_destroy();
        break;
    }
    }
}

bool Window::maximized_custom_frame(HWND handle) const noexcept {
    return frame_ && IsZoomed(handle) && (!frame_->resizable ||
        (GetWindowLongPtrW(handle, GWL_STYLE) & (WS_THICKFRAME | WS_CAPTION)) != 0);
}

void Window::update_non_rude(HWND handle, bool want) noexcept {
    if (!frame_ || want == frame_->nonRude) { return; }
    if (want) {
        // Leave an application-managed NonRudeHWND property untouched.
        if (GetPropW(handle, L"NonRudeHWND")) { return; }
        if (SetPropW(handle, L"NonRudeHWND", reinterpret_cast<HANDLE>(TRUE))) { frame_->nonRude = true; }
    } else {
        // Only remove the value Composia installed; leave an application replacement untouched.
        if (GetPropW(handle, L"NonRudeHWND") == reinterpret_cast<HANDLE>(TRUE)) {
            RemovePropW(handle, L"NonRudeHWND");
        }
        frame_->nonRude = false;
    }
}

LRESULT Window::dispatch(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
    // During CreateWindowEx the handle is not attached yet. Once attached, losing it
    // in a callback ends dispatch even when the C++ window is still alive.
    const auto* alive = alive_.get();
    const auto closed = [this, alive, initial = hwnd_.get()] {
        return !*alive || hwnd_.get() != initial;
    };
    if (extended_frame() && hwnd_) {
        // Let Windows own the caption buttons, including hover, leave and Snap.
        // In particular, do not translate HTMAXBUTTON to a client press.
        LRESULT result{};
        if (DwmDefWindowProc(handle, message, wparam, lparam, &result)) { return result; }
        if (closed()) { return 0; }
        const auto position = message == WM_WINDOWPOSCHANGED ? reinterpret_cast<WINDOWPOS*>(lparam) : nullptr;
        if (message == WM_DWMCOMPOSITIONCHANGED || message == WM_DPICHANGED ||
            message == WM_SETTINGCHANGE || message == WM_THEMECHANGED ||
            (position && (position->flags & (SWP_FRAMECHANGED | SWP_SHOWWINDOW))) ||
            (message == WM_SIZE && (wparam == SIZE_MAXIMIZED || wparam == SIZE_RESTORED))) {
            frame_->metrics.reset();
            extend_frame(handle);
            if (closed()) { return 0; }
        }
        if (message == WM_NCCALCSIZE || message == WM_STYLECHANGED) {
            frame_->metrics.reset();
        }
    } else if (frame_ && hwnd_) {
        translate_caption_input(handle, message, wparam, lparam);
        if (closed()) { return 0; }
    }
    track(message, wparam, lparam);
    if (closed()) { return 0; }
    if (auto result = on_message(message, wparam, lparam)) {
        return *result;
    }
    if (closed()) { return 0; }
    // Hosted controls handle their own notifications, color requests, and owner drawing.
    if (const auto source = notification_source(message, lparam)) {
        if (const auto handler = notification_handler(handle, source)) {
            if (const auto result = handler->notification(message, wparam, lparam)) { return *result; }
            if (closed()) { return 0; }
        }
    }
    if (frame_ && (message == WM_STYLECHANGED || message == WM_SIZE)) {
        update_non_rude(handle, maximized_custom_frame(handle));
    }
    switch (message) {
    case WM_NCCALCSIZE:
        if (frame_) {
            // Windows maximizes a sizing frame beyond the work area. Keep its invisible
            // margins outside the client, on the monitor of the proposed rectangle.
            // Full screen can keep WS_MAXIMIZE even though the sizing and
            // caption styles are gone. In that case the whole monitor is client.
            const bool maximizedFrame = maximized_custom_frame(handle);
            // Tell the Windows Shell not to treat a maximized custom frame as full screen so
            // an auto-hide taskbar can still appear; real full screen clears the property.
            update_non_rude(handle, maximizedFrame);
            if (maximizedFrame) {
                auto& bounds = wparam ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0] : *reinterpret_cast<RECT*>(lparam);
                MONITORINFO monitor{};
                monitor.cbSize = sizeof(monitor);
                RECT visible{};
                if (GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &monitor) &&
                    IntersectRect(&visible, &bounds, &monitor.rcWork)) {
                    // DWM locates the caption from the outer top. Moving the client
                    // origin down by the maximized border disables the system buttons.
                    if (frame_->extended) { visible.top = bounds.top; }
                    bounds = visible;
                }
            }
            return 0;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_GETDLGCODE:
        // The dialog manager would keep these keys from the handlers.
        if (const bool moves = wparam >= VK_LEFT && wparam <= VK_DOWN;
            (moves || wparam == VK_RETURN || wparam == VK_ESCAPE) &&
            application_.wants_unhandled_key(handle, reinterpret_cast<const MSG*>(lparam))) {
            return moves ? DLGC_WANTARROWS : DLGC_WANTMESSAGE;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (enabled() && application_.offer_unhandled(handle, wparam, lparam)) { return 0; }
        if (closed()) { return 0; }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_GETMINMAXINFO:
        if (minimum_.width > 0 || minimum_.height > 0) {
            const auto dpi = GetDpiForWindow(handle);
            const auto pixels = [dpi](float dips) { return static_cast<LONG>(std::ceil(static_cast<double>(dips) * dpi / 96)); };
            RECT bounds{0, 0, pixels(minimum_.width), pixels(minimum_.height)};
            if (!frame_) {
                THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&bounds, static_cast<DWORD>(GetWindowLongPtrW(handle, GWL_STYLE)),
                    GetMenu(handle) != nullptr, static_cast<DWORD>(GetWindowLongPtrW(handle, GWL_EXSTYLE)), dpi));
            }
            auto& least = reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize;
            if (minimum_.width > 0) { least.x = bounds.right - bounds.left; }
            if (minimum_.height > 0) { least.y = bounds.bottom - bounds.top; }
            return 0;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_NCHITTEST:
        if (frame_ && hwnd_) { return frame_hit(handle, lparam); }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_NCACTIVATE:
        return DefWindowProcW(handle, message, wparam, frame_ ? -1 : lparam);
    case WM_NCPAINT:
        // Suppressing non-client painting makes DWM stop handling the native
        // caption buttons once the extended frame is on screen.
        if (frame_ && !frame_->extended) { return 0; }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_SIZE: {
        const auto prepared = std::exchange(prepared_, std::nullopt);
        if (hwnd_ && wparam != SIZE_MINIMIZED) {
            ++sizeChanges_;
            if (frame_ && (frame_->shapePending ||
                (!frame_->shape.empty() && frame_->shapeMaximized != (IsZoomed(handle) != FALSE)))) {
                apply_shape();
                if (closed()) { return 0; }
            }
            const auto [width, height] = client_pixels();
            if (prepared && prepared->pixels.cx == width && prepared->pixels.cy == height && prepared->dpi == dpi()) {
                // Windows asks for all of it again.
                if (!paintPending_) { ValidateRect(handle, nullptr); }
                return 0;
            }
            on_resize();
        }
        return 0;
    }
    case WM_DPICHANGED: {
        const auto before = sizeChanges_;
        const auto rect = reinterpret_cast<RECT*>(lparam);
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, rect->left, rect->top,
            rect->right - rect->left, rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE));
        if (closed()) { return 0; }   // A resize handler may have closed the window.
        if (frame_ && !frame_->shape.empty()) { apply_shape(); }
        if (!closed() && sizeChanges_ == before) { on_resize(); }
        return 0;
    }
    case WM_DPICHANGED_AFTERPARENT:
        on_resize();
        return 0;
    case WM_ACTIVATE:
        if (topLevel_ && LOWORD(wparam) != WA_INACTIVE && !HIWORD(wparam) && (restore_focus() || closed())) { return 0; }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_NEXTDLGCTL: {
        // Multiline edit controls hand Tab to their parent this way; only dialogs answer it by default.
        const auto target = LOWORD(lparam) ? reinterpret_cast<HWND>(wparam)
            : GetNextDlgTabItem(GetAncestor(handle, GA_ROOT), GetFocus(), wparam != 0);
        if (target) {
            SetFocus(target);
            if (SendMessageW(target, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL) { SendMessageW(target, EM_SETSEL, 0, -1); }
        }
        return 0;
    }
    case WM_PAINT: {
        paintPending_ = false;
        painting_ = true;
        const auto finished = wil::scope_exit([&] { if (*alive) { painting_ = false; } });
        // An unredirected HWND can have an empty GDI paint clip even when a region of its
        // composition surface was invalidated. BeginPaint validates that region.
        RECT requested{};
        const bool haveRegion = unredirected_ && GetUpdateRect(handle, &requested, FALSE);
        PAINTSTRUCT paint{};
        BeginPaint(handle, &paint);
        const auto endPaint = wil::scope_exit([&] {
            if (*alive) { paintRect_.reset(); }
            if (!closed()) { EndPaint(handle, &paint); }
        });
        if (closed()) { return 0; }
        if (haveRegion) { paintRect_ = requested; }
        else if (!IsRectEmpty(&paint.rcPaint)) { paintRect_ = paint.rcPaint; }
        on_paint();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_GETOBJECT:
        if (automationProvider_ && static_cast<LONG>(lparam) == UiaRootObjectId) {
            return UiaReturnRawElementProvider(handle, wparam, lparam, automationProvider_);
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(handle, message, wparam, lparam);
    }
}

}
