#pragma once

#include <composia/Element.hpp>
#include <utility>

namespace composia {

// A layout element that paints behind its children. The painter runs on the UI thread,
// clipped to local bounds in DIPs. As with Element::paint, leave the tree and painter
// unchanged during the call. Invalidate the panel when captured state changes.
class Panel final : public Element {
public:
    using Painter = std::function<void(ScopedSurfaceDraw&, layout::Size)>;
    explicit Panel(Painter painter, ElementLayout layout = {})
        : Element(layout), painter_(std::move(painter)) {}
    void set_painter(Painter painter) {
        painter_ = std::move(painter);
        invalidate();
    }
private:
    void paint(ScopedSurfaceDraw& draw) override {
        const auto b = bounds();
        if (painter_) { painter_(draw, {b.width, b.height}); }
    }
    Painter painter_;
};

}
