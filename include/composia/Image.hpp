#pragma once

#include <composia/Element.hpp>
#include <composia/Native.hpp>
#include <d2d1_1.h>

namespace composia {

// A retained bitmap. Supply decoded rows of premultiplied 0xAARRGGBB pixels, top first.
// The element owns the pixels for device recovery. An empty description marks a decoration.
class Image final : public Element {
public:
    enum class Stretch { none, uniform, fill, uniformToFill };

    Image(unsigned width, unsigned height, std::vector<std::uint32_t> pixels,
          std::wstring description = {}, float dpi = 96);
    // Center the image in its slot. Uniform fits it, uniformToFill crops it.
    void set_stretch(Stretch);
private:
    layout::Size measure_content(layout::Size) const override;
    void paint(ScopedSurfaceDraw&) override;
    void on_detaching() noexcept override;
    void on_graphics_recreated() noexcept override;
    D2D1_SIZE_U size_;
    std::vector<std::uint32_t> pixels_;
    layout::Size natural_;
    Stretch stretch_{Stretch::uniform};
    std::uint64_t deviceToken_{};
    wil::com_ptr<ID2D1Bitmap1> bitmap_;
};

}
