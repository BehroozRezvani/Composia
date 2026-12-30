#pragma once

#include <composia/GraphicsDevice.hpp>
#include <windows.ui.composition.interop.h>
#include <utility>
#include <vector>

namespace composia {

class Window;

// One BeginDraw/EndDraw on a Composition drawing surface, balanced even when drawing throws. The
// Direct2D context draws in DIPs at the given DPI, starting at the surface's top-left corner;
// the offset of the surface's place in its atlas is already applied. Do not nest scopes on one
// graphics device, and do not call the context's own BeginDraw or EndDraw.
class ScopedSurfaceDraw {
public:
    // Updates the whole surface. Drawing is clipped to it, since it may share an atlas with others.
    ScopedSurfaceDraw(const composition::CompositionDrawingSurface&, const GraphicsDevice&, UINT dpi);
    // Updates only the given rectangle of surface pixels. Drawing is clipped to it, and the
    // surface keeps its content outside it.
    ScopedSurfaceDraw(const composition::CompositionDrawingSurface&, const GraphicsDevice&, UINT dpi, const RECT& update);
    // Ends an unfinished update; its errors are only logged.
    ~ScopedSurfaceDraw() noexcept;
    ScopedSurfaceDraw(const ScopedSurfaceDraw&) = delete;
    ScopedSurfaceDraw& operator=(const ScopedSurfaceDraw&) = delete;

    // Ends the update and throws its error, such as a device loss. Later calls do nothing, and
    // context() is null afterwards.
    void finish();
    // Start an opaque paint, before narrowing the update clip: clear it to RGB and use the
    // window monitor's text smoothing. Offscreen surfaces retain their grayscale mode.
    void clear_opaque(std::uint32_t rgb);
    // Valid until finish() or the end of the scope.
    [[nodiscard]] const wil::com_ptr<ID2D1DeviceContext6>& context() const noexcept { return context_; }
    [[nodiscard]] const wil::com_ptr<IDWriteFactory7>& text_factory() const noexcept { return textFactory_; }
    [[nodiscard]] const wil::com_ptr<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>& interop() const noexcept { return interop_; }
    // Where BeginDraw placed the update in the surface's atlas, in pixels, as Composition reports it.
    [[nodiscard]] POINT update_offset() const noexcept { return offset_; }
    // The area being updated, in the context's initial coordinates (surface DIPs): the update
    // rectangle, or the whole surface. Painters can skip anything outside it.
    [[nodiscard]] const D2D1_RECT_F& update_bounds() const noexcept { return bounds_; }
    // Process-wide token for the Direct2D device active when this scope opened; changes on
    // replacement or another GraphicsDevice without pinning ID2D1Device.
    [[nodiscard]] std::uint64_t device_token() const noexcept { return deviceToken_; }
    // A solid brush owned by this scope, created once per color and valid until finish(). It
    // belongs to the current device, so nothing outlives a device replacement. Do not change its
    // color; ask for another brush instead.
    [[nodiscard]] ID2D1SolidColorBrush* solid_brush(const D2D1_COLOR_F& color);
    [[nodiscard]] ID2D1SolidColorBrush* solid_brush(UINT32 rgb, float alpha = 1.0f) { return solid_brush(D2D1::ColorF(rgb, alpha)); }

private:
    friend class CompositionWindowTarget;
    Window* window_{};
    ScopedSurfaceDraw(const composition::CompositionDrawingSurface&, const GraphicsDevice&, UINT dpi, const RECT* update);
    void end_clip() noexcept;
    HRESULT end_draw() noexcept;
    wil::com_ptr<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop> interop_;
    wil::com_ptr<ID2D1DeviceContext6> context_;
    wil::com_ptr<IDWriteFactory7> textFactory_;
    std::vector<std::pair<D2D1_COLOR_F, wil::com_ptr<ID2D1SolidColorBrush>>> brushes_;
    D2D1_RECT_F bounds_{};
    POINT offset_{};
    std::uint64_t deviceToken_{};
    bool drawing_{};
    bool clipped_{};
    bool virtualSurface_{};
};

}
