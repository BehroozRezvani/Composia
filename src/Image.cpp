#include <composia/Image.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace composia {

Image::Image(unsigned width, unsigned height, std::vector<std::uint32_t> pixels, std::wstring description, float dpi)
    : size_{width, height}, pixels_(std::move(pixels)) {
    constexpr unsigned limit = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!width || !height || width > limit || height > limit ||
        pixels_.size() != std::size_t{width} * height || !std::isfinite(dpi) || dpi <= 0) {
        throw std::invalid_argument("Invalid image dimensions, pixels or resolution");
    }
    natural_ = {width * 96.f / dpi, height * 96.f / dpi};
    if (!std::isfinite(natural_.width) || !std::isfinite(natural_.height)) {
        throw std::invalid_argument("Image exceeds the DIP coordinate range");
    }
    if (!description.empty()) { set_accessibility({.name = std::move(description), .controlType = UIA_ImageControlTypeId}); }
}

void Image::set_stretch(Stretch value) {
    if (value == stretch_) { return; }
    stretch_ = value;
    invalidate_measure();
}

layout::Size Image::measure_content(layout::Size available) const {
    const auto preferred = Element::measure_content(available);
    auto size = natural_;
    if (stretch_ == Stretch::uniform) {
        const float scale = std::min({1.f, available.width / size.width, available.height / size.height});
        size = {size.width * scale, size.height * scale};
    }
    return {preferred.width ? preferred.width : size.width, preferred.height ? preferred.height : size.height};
}

void Image::on_detaching() noexcept {
    bitmap_.reset();
    deviceToken_ = 0;
}

void Image::on_graphics_recreated() noexcept {
    bitmap_.reset();
    deviceToken_ = 0;
}

void Image::paint(ScopedSurfaceDraw& draw) {
    auto* dc = draw.context().get();
    const auto token = draw.device_token();
    if (token != deviceToken_ || !bitmap_) {
        const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        wil::com_ptr<ID2D1Bitmap1> next;
        THROW_IF_FAILED(dc->CreateBitmap(size_, pixels_.data(), size_.width * 4, properties, next.put()));
        bitmap_ = std::move(next);
        deviceToken_ = token;
    }
    const auto b = bounds();
    auto size = natural_;
    if (stretch_ == Stretch::fill) { size = {b.width, b.height}; }
    else if (stretch_ != Stretch::none) {
        const auto sx = b.width / size.width, sy = b.height / size.height;
        const auto scale = stretch_ == Stretch::uniform ? std::min(sx, sy) : std::max(sx, sy);
        size = {size.width * scale, size.height * scale};
    }
    const float x = (b.width - size.width) / 2, y = (b.height - size.height) / 2;
    float dpiX = 96.f, dpiY = 96.f;
    dc->GetDpi(&dpiX, &dpiY);
    const bool shrinking = size.width * (dpiX / 96.f) < static_cast<float>(size_.width) ||
        size.height * (dpiY / 96.f) < static_cast<float>(size_.height);
    dc->DrawBitmap(bitmap_.get(), {x, y, x + size.width, y + size.height}, 1.f,
        shrinking ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC : D2D1_INTERPOLATION_MODE_LINEAR);
}

}
