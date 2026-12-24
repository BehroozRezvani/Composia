#pragma once

#include "LensModel.hpp"
#include "Theme.hpp"
#include <composia/HostedVisual.hpp>
#include <composia/SwapChainSurface.hpp>
#include <functional>
#include <memory>

namespace lens {

// The magnified picture and its input. The picture is a swap chain in a hosted visual, so the
// element tree never repaints for a new frame.
class Viewport final : public composia::Element {
public:
    struct Events {
        std::function<void()> resized, viewChanged, hoverChanged, freeze, save;
        std::function<void(ColorFormat)> copy;
    };
    static constexpr float cornerRadius = 10, frame = 2;

    Viewport(const LensTheme&, LensModel&, const composia::composition::Compositor&, const composia::SwapChainSurface&, Events);
    [[nodiscard]] composia::layout::Size picture_size() const noexcept;   // In DIPs, inside the frame.
    void show_picture(bool);
    void sync();                       // The accessible value.
    void release() noexcept;           // Before the swap chain goes.

private:
    enum class Drag { none, press, pan, split };
    [[nodiscard]] FloatPoint inner(composia::layout::Point p) const noexcept { return {p.x - frame, p.y - frame}; }
    [[nodiscard]] FloatSize inner_size() const noexcept;
    void on_layout_updated() override;
    void paint(composia::ScopedSurfaceDraw&) override;
    [[nodiscard]] std::optional<composia::Cursor> cursor_at(composia::layout::Point) const override;
    void on_hover_changed(bool) override;
    void on_capture_lost() noexcept override { drag_ = Drag::none; }
    void on_focus_changed(bool) override { invalidate(); }
    bool on_pointer(const composia::PointerEvent&) override;
    bool on_key(const composia::KeyEvent&) override;

    const LensTheme& theme_;
    LensModel& model_;
    Events events_;
    composia::composition::ContainerVisual stage_;
    composia::composition::SpriteVisual picture_;
    composia::composition::CompositionRoundedRectangleGeometry clip_;
    std::shared_ptr<composia::HostedVisual> host_;
    Drag drag_{};
    FloatPoint press_{}, last_{};
};
}
