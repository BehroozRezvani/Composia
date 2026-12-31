#include <composia/CompositionWindowTarget.hpp>
#include <composia/Application.hpp>
#include <composia/GraphicsDevice.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include "TestHooks.hpp"
#include <windows.ui.composition.interop.h>
#include <commctrl.h>
#include <optional>

namespace composia {
namespace {
constexpr wchar_t hostProperty[] = L"Composia.CompositionHost";

// With ordinary surfaces, Composition can copy past the backing texture
// when retaining pixels across draws in two windows. A virtual surface keeps
// its own updated regions, even when another window changes size.
composition::CompositionDrawingSurface window_surface(const composition::CompositionGraphicsDevice& device, SIZE pixels) {
    return device.CreateVirtualDrawingSurface({pixels.cx, pixels.cy},
        winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
}

HWND checked_window(Window& window, CompositionWindowTarget::Hosting hosting) {
    (void)window.client_pixels();
    const auto hwnd = window.hwnd();
    if (hosting == CompositionWindowTarget::Hosting::shared) {
        THROW_HR_IF_MSG(E_INVALIDARG, !(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP),
            "Shared composition requires Window::Content::composition at window creation");
        THROW_HR_IF_MSG(E_INVALIDARG, GetPropW(hwnd, hostProperty) != nullptr, "This window already has a shared composition target");
        if (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) {
            THROW_HR_IF_MSG(E_INVALIDARG, !CompositionWindowTarget::hosts_children(GetParent(hwnd)),
                "Create the parent's shared composition target before its children");
        }
    }
    return hwnd;
}
}

struct CompositionWindowTarget::Host {
    CompositionWindowTarget& owner;
    Application& application;
    Window& window;
    HWND hwnd{}, parent{};
    bool attachedToParent{}, addedTransparent{};
    bool sizing{}, fitting{};

    Host(CompositionWindowTarget& target, Window& window) : owner(target), application(window.application()), window(window), hwnd(window.hwnd()) {
        auto rollback = wil::scope_exit([&] { detach(); });
        parent = (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) ? GetParent(hwnd) : nullptr;
        THROW_IF_WIN32_BOOL_FALSE(SetPropW(hwnd, hostProperty, this));
        THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(hwnd, window_proc, 0, reinterpret_cast<DWORD_PTR>(this)));
        if (parent) {
            const auto host = static_cast<Host*>(GetPropW(parent, hostProperty));
            owner.target_.Root(nullptr);
            owner.frame_.RelativeSizeAdjustment({0, 0});
            owner.frame_.Clip(application.compositor().CreateInsetClip());
            host->owner.frame_.Children().InsertAtTop(owner.frame_);
            attachedToParent = true;
            const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            addedTransparent = !(style & WS_EX_TRANSPARENT);
            SetLastError(0);
            const auto previous = SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_TRANSPARENT);
            THROW_LAST_ERROR_IF(!previous && GetLastError());
        }
        refresh();
        reorder();
        rollback.release();
    }

    ~Host() { detach(); }

    void detach() noexcept {
        if (hwnd) {
            RemoveWindowSubclass(hwnd, window_proc, 0);
            RemovePropW(hwnd, hostProperty);
            if (addedTransparent) { SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~WS_EX_TRANSPARENT); }
            hwnd = nullptr;
        }
        try {
            owner.frame_.IsVisible(false);
            if (attachedToParent) {
                if (const auto visual = owner.frame_.Parent()) { visual.Children().Remove(owner.frame_); }
                attachedToParent = false;
            }
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    }

    void refresh(std::optional<bool> visible = std::nullopt) {
        THROW_HR_IF_MSG(E_INVALIDARG, static_cast<bool>(parent) != static_cast<bool>(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD),
            "A shared composition window cannot change between child and top-level");
        THROW_HR_IF_MSG(E_INVALIDARG, parent && (GetParent(hwnd) != parent || !hosts_children(parent)),
            "A shared composition pane cannot be reparented or outlive its parent target");
        owner.frame_.IsVisible(visible.value_or((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE) != 0));
        RECT bounds{};
        THROW_IF_WIN32_BOOL_FALSE(GetClientRect(hwnd, &bounds));
        if (bounds.right != owner.pixels_.cx || bounds.bottom != owner.pixels_.cy || window.dpi() != owner.dpi_) { window.invalidate(); }
        if (!parent) { return; }
        POINT origin{};
        MapWindowPoints(hwnd, parent, &origin, 1);
        owner.frame_.Offset({static_cast<float>(origin.x), static_cast<float>(origin.y), 0});
        owner.frame_.Size({static_cast<float>(bounds.right), static_cast<float>(bounds.bottom)});
        RECT region{};
        const auto kind = GetWindowRgnBox(hwnd, &region);
        THROW_HR_IF_MSG(E_INVALIDARG, kind == COMPLEXREGION, "Shared composition panes support rectangular HWND regions only");
        if (kind == ERROR) { region = bounds; }
        else {
            RECT window{};
            THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(hwnd, &window));
            POINT client{};
            THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(hwnd, &client));
            OffsetRect(&region, window.left - client.x, window.top - client.y);
            if (!IntersectRect(&region, &region, &bounds)) { SetRectEmpty(&region); }
        }
        const auto clip = owner.frame_.Clip().as<composition::InsetClip>();
        clip.LeftInset(static_cast<float>(region.left));
        clip.TopInset(static_cast<float>(region.top));
        clip.RightInset(static_cast<float>(bounds.right - region.right));
        clip.BottomInset(static_cast<float>(bounds.bottom - region.bottom));
    }

    void reorder() {
        if (!parent) { return; }
        const auto host = static_cast<Host*>(GetPropW(parent, hostProperty));
        THROW_HR_IF(E_INVALIDARG, !host);
        const auto children = host->owner.frame_.Children();
        const auto first = GetWindow(parent, GW_CHILD);
        for (auto child = first ? GetWindow(first, GW_HWNDLAST) : nullptr; child; child = GetWindow(child, GW_HWNDPREV)) {
            if (const auto sibling = static_cast<Host*>(GetPropW(child, hostProperty))) {
                children.Remove(sibling->owner.frame_);
                children.InsertAtTop(sibling->owner.frame_);
            }
        }
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR data) noexcept {
        const auto self = reinterpret_cast<Host*>(data);
        if (message == WM_NCDESTROY) {
            self->detach();
            return DefSubclassProc(hwnd, message, wparam, lparam);
        }
        if (message == WM_WINDOWPOSCHANGING) { reinterpret_cast<WINDOWPOS*>(lparam)->flags |= SWP_NOCOPYBITS; }
        if (message == WM_ENTERSIZEMOVE) { self->sizing = true; }
        if (message == WM_EXITSIZEMOVE) {
            self->sizing = false;
            if (self->fitting) {
                try {
                    // Restore the explicit DIP size for visual capture and expressions
                    // before the application hears that the drag has ended.
                    self->owner.resize(self->owner.pixels_, self->owner.dpi_);
                    self->application.commit();
                } catch (...) { self->application.report_error(std::current_exception()); }
            }
        }
        const auto result = DefSubclassProc(hwnd, message, wparam, lparam);
        if (GetPropW(hwnd, hostProperty) != self) { return result; }
        try {
            // A hidden parent's child can get WM_SHOWWINDOW before WS_VISIBLE changes, without a later position update.
            if (message == WM_SHOWWINDOW) { self->refresh(wparam != 0); }
            else if (message == WM_WINDOWPOSCHANGED || message == WM_DPICHANGED_AFTERPARENT) { self->refresh(); }
            if (message == WM_WINDOWPOSCHANGED && !(reinterpret_cast<const WINDOWPOS*>(lparam)->flags & SWP_NOZORDER)) { self->reorder(); }
        } catch (...) { self->application.report_error(std::current_exception()); }
        return result;
    }
};

bool CompositionWindowTarget::hosts_children(HWND hwnd) noexcept {
    return hwnd && GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId() && GetPropW(hwnd, hostProperty);
}

bool CompositionWindowTarget::pane_needs_resize(HWND hwnd) {
    const auto host = static_cast<Host*>(GetPropW(hwnd, hostProperty));
    if (!host || !host->parent) { return false; }
    const auto pixels = host->window.client_pixels();
    return pixels.cx != host->owner.pixels_.cx || pixels.cy != host->owner.pixels_.cy || host->window.dpi() != host->owner.dpi_;
}

CompositionWindowTarget::CompositionWindowTarget(Window& window, Hosting hosting)
    : CompositionWindowTarget(window.application().compositor(), window.application().graphics(), checked_window(window, hosting)) {
    if (hosting == Hosting::shared) {
        ensure_frame();
        host_ = std::make_unique<Host>(*this, window);
    }
}

CompositionWindowTarget::CompositionWindowTarget(const composition::Compositor& compositor,
    GraphicsDevice& graphics, HWND hwnd) : device_(graphics.composition_device()), hwnd_(hwnd) {
    THROW_IF_FAILED(compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>()
        ->CreateDesktopWindowTarget(hwnd, FALSE,
            reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target_))));
    root_ = compositor.CreateContainerVisual();
    target_.Root(root_);
    surface_ = window_surface(device_, {1, 1});
    brush_ = compositor.CreateSurfaceBrush(surface_);
    brush_.Stretch(composition::CompositionStretch::Fill);
    canvas_ = compositor.CreateSpriteVisual();
    canvas_.Brush(brush_);
    root_.Children().InsertAtBottom(canvas_);
}

CompositionWindowTarget::~CompositionWindowTarget() {
    host_.reset();
    try {
        target_.Root(nullptr);
        target_.Close();
    } catch (...) {
        LOG_CAUGHT_EXCEPTION();
    }
}

void CompositionWindowTarget::ensure_frame() {
    if (frame_) { return; }
    const auto frame = root_.Compositor().CreateContainerVisual();
    frame.RelativeSizeAdjustment({1, 1});
    target_.Root(nullptr);
    auto rollback = wil::scope_exit([&] {
        try {
            if (root_.Parent() == frame) { frame.Children().Remove(root_); }
            target_.Root(root_);
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    });
    frame.Children().InsertAtTop(root_);
    target_.Root(frame);
    frame_ = frame;
    rollback.release();
}

void CompositionWindowTarget::set_background(winrt::Windows::UI::Color color) {
    ensure_frame();
    if (!background_) {
        const auto compositor = frame_.Compositor();
        background_ = compositor.CreateColorBrush(color);
        const auto fill = compositor.CreateSpriteVisual();
        fill.RelativeSizeAdjustment({1, 1});
        fill.Brush(background_);
        frame_.Children().InsertAtBottom(fill);
    } else { background_.Color(color); }
}

void CompositionWindowTarget::resize(SIZE pixels, UINT dpi) {
    size_content(pixels, dpi, false);
}

void CompositionWindowTarget::size_content(SIZE pixels, UINT dpi, bool followFrame) {
    if (pixels.cx <= 0 || pixels.cy <= 0 || dpi == 0) {
        return;
    }
    if (pixels.cx != pixels_.cx || pixels.cy != pixels_.cy) {
        detail::checkpoint(detail::FailurePoint::surfaceResize, DXGI_ERROR_DEVICE_REMOVED);
        // A resized virtual surface can still report its original Size() to
        // ScopedSurfaceDraw. Bind one at the new pixel size to the same brush.
        auto next = window_surface(device_, pixels);
        brush_.Surface(next);
        surface_ = std::move(next);
        pixels_ = pixels;
        complete_ = false;  // Resizing discards the content.
    }
    if (dpi != dpi_) {
        dpi_ = dpi;
        complete_ = false;
    }
    const auto scale = static_cast<float>(dpi) / 96.0f;
    logicalSize_ = {static_cast<float>(pixels.cx) / scale, static_cast<float>(pixels.cy) / scale};
    // A commit and the HWND can still land a frame apart. Let the compositor fit the
    // canvas to the live frame in between. Its parent measures pixels, the root DIPs.
    const auto size = followFrame ? numerics::float2{} : logicalSize_;
    if (host_ && (followFrame || host_->fitting)) {
        const float dips = followFrame ? 1.0f / scale : 0;
        const float fill = followFrame ? 1.0f : 0;
        root_.RelativeSizeAdjustment({dips, dips});
        canvas_.RelativeSizeAdjustment({fill, fill});
        host_->fitting = followFrame;
    }
    root_.Size(size);
    root_.Scale({scale, scale, 1.0f});
    canvas_.Size(size);
}

bool CompositionWindowTarget::render(Window& window, const Painter& paint) {
    const auto requested = window.paint_rect();
    return render_at_size(window, window.client_pixels(), requested ? &*requested : nullptr, paint);
}

bool CompositionWindowTarget::render_at_size(Window& window, SIZE pixels, const RECT* requested, const Painter& paint) {
    THROW_HR_IF(E_INVALIDARG, window.hwnd() != hwnd_);
    if (pixels.cx <= 0 || pixels.cy <= 0 || IsIconic(window.hwnd())) {
        return false;
    }
    auto& application = window.application();
    bool painted{};
    application.render([&] {
        const auto dpi = window.dpi();
        // Extra visuals can use the root's explicit Size in expressions such as center_in_parent.
        const bool fit = host_ && host_->sizing && !host_->parent && window.synchronized_resize() &&
            root_.Children().Count() == 1;
        size_content(pixels, dpi, fit);
        auto& graphics = application.graphics();
        std::optional<RECT> update;
        // Composition keeps the content outside an update, so a partial repaint is enough while
        // the surface holds a complete frame from the current device, unless a virtual surface
        // update awaits the same commit (see GraphicsDevice::virtual_update_pending).
        if (requested && complete_ && generation_ == graphics.generation() && !graphics.virtual_update_pending()) {
            const RECT whole{0, 0, pixels.cx, pixels.cy};
            RECT area{};
            if (!IntersectRect(&area, requested, &whole)) { return; }
            if (!EqualRect(&area, &whole)) { update = area; }
        }
        complete_ = false;
        std::optional<ScopedSurfaceDraw> draw;
        if (update) { draw.emplace(surface_, graphics, dpi, *update); }
        else { draw.emplace(surface_, graphics, dpi); }
        draw->window_ = &window;
        const auto title = window.title_bar_metrics();
        D2D1_MATRIX_3X2_F transform{};
        if (title.height > 0) { draw->context()->GetTransform(&transform); }
        paint(*draw, logicalSize_);
        if (title.height > 0) {
            // The system caption is behind the Composition canvas. An opaque
            // application background must not paint over the native buttons.
            auto* dc = draw->context().get();
            dc->SetTransform(transform);
            dc->PushAxisAlignedClip({logicalSize_.x - title.padding.right, 0, logicalSize_.x, title.height},
                D2D1_ANTIALIAS_MODE_ALIASED);
            dc->Clear(D2D1::ColorF(0, 0.0f));
            dc->PopAxisAlignedClip();
        }
        draw->finish();
        complete_ = true;
        generation_ = graphics.generation();
        painted = true;
    });
    return painted;
}

}
