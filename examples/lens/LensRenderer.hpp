#pragma once

#include "Color.hpp"
#include "LensModel.hpp"

#include <composia/Native.hpp>
#include <d3d11.h>
#include <cstdint>
#include <optional>
#include <vector>

namespace lens {

struct GpuFrame {
    wil::com_ptr<ID3D11Texture2D> texture;
    wil::com_ptr<ID3D11ShaderResourceView> srv;
    IntSize size{};

    void reset() noexcept {
        srv.reset();
        texture.reset();
        size = {};
    }

    [[nodiscard]] bool valid() const noexcept { return texture && srv && !size.empty(); }
};

struct RenderParams {
    FloatPoint center{};
    IntPoint inspectPixel{};
    std::optional<IntPoint> hoverPixel{};
    float zoom{8.0f};        // DIPs per source pixel
    float dpiScale{1.0f};    // Physical pixels per DIP
    float splitRatio{0.5f};  // [0.05, 0.95]
    bool showGrid{true};
    bool compareMode{false};
    bool darkTheme{true};
    bool highContrast{false};
    std::uint32_t accentRgb{0x0078D4};
};

// GPU-only magnifier, pixel-grid, reticle, and A/B split-compare renderer.
// Compiled HLSL blobs survive graphics device loss; device objects rebuild lazily per generation.
class LensRenderer {
public:
    LensRenderer();

    void reset_device_resources() noexcept;

    // Copies the active content region of a captured GPU texture into dst entirely on the GPU.
    static void copy_subregion(ID3D11Device* device, ID3D11DeviceContext* context,
                               ID3D11Texture2D* source, IntSize contentSize, GpuFrame& dst);

    // Clones an existing GPU frame into a frozen slot texture entirely on the GPU.
    static void clone_frame(ID3D11Device* device, ID3D11DeviceContext* context,
                            const GpuFrame& source, GpuFrame& dst);

    // Reads a single 1x1 pixel through a reusable staging texture (4 bytes; never reads back the full frame).
    [[nodiscard]] std::optional<RgbColor> sample_pixel(ID3D11Device* device, ID3D11DeviceContext* context,
                                                       std::uint64_t generation, const GpuFrame& frame,
                                                       IntPoint pixel);

    // BGRA rows without padding, for saving a frame or noticing that a part of it changed.
    struct Pixels {
        std::vector<std::uint8_t> bytes;
        std::uint32_t stride{};
        bool operator==(const Pixels&) const = default;
    };
    // Reads back the part of a frame inside the rectangle, or all of it.
    [[nodiscard]] static Pixels read_frame(ID3D11Device* device, ID3D11DeviceContext* context, const GpuFrame& frame,
                                           RECT part = {0, 0, LONG_MAX, LONG_MAX});

    // Draws the magnified viewport, optional pixel grid, hover outline, inspected reticle, and A/B split bar.
    void draw(ID3D11Device* device, ID3D11DeviceContext* context, std::uint64_t generation,
              ID3D11RenderTargetView* target, SIZE targetPixels,
              const GpuFrame* primary, const GpuFrame* secondary, const RenderParams& params);

private:
    void ensure_device_resources(ID3D11Device* device, std::uint64_t generation);
    static void ensure_frame_texture(ID3D11Device* device, IntSize size, GpuFrame& dst);

    wil::com_ptr<ID3DBlob> vertexCode_;
    wil::com_ptr<ID3DBlob> pixelCode_;

    wil::com_ptr<ID3D11VertexShader> vertexShader_;
    wil::com_ptr<ID3D11PixelShader> pixelShader_;
    wil::com_ptr<ID3D11Buffer> constants_;
    wil::com_ptr<ID3D11RasterizerState> rasterizer_;
    wil::com_ptr<ID3D11Texture2D> stagingPixel_;
    std::uint64_t generation_{};
};

} // namespace lens
