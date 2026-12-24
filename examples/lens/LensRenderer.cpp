#include "LensRenderer.hpp"

#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace lens {
namespace {

constexpr char magnifierShader[] = R"(
Texture2D<float4> texA : register(t0);
Texture2D<float4> texB : register(t1);

cbuffer LensConstants : register(b0) {
    float4 viewportAndScale;  // x=vpW, y=vpH, z=pixelScale, w=splitX
    float4 centerAndInspect;  // x=centerX, y=centerY, z=inspectX, w=inspectY
    float4 texSizes;          // x=wA, y=hA, z=wB, w=hB
    float4 hoverAndDpi;       // x=hoverX, y=hoverY, z=hasHover, w=dpiScale
    float4 flags;             // x=showGrid, y=compareMode, z=highContrast, w=unused
    float4 checkerA;          // rgb, 1
    float4 checkerB;          // rgb, 1
    float4 accentColor;       // rgb, 1
};

float4 vs(uint id : SV_VertexID) : SV_POSITION {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float4 ps(float4 pos : SV_POSITION) : SV_TARGET {
    float2 px = pos.xy;
    float pixelScale = max(0.001, viewportAndScale.z);
    float dpi = max(1.0, hoverAndDpi.w);
    float2 srcPos = centerAndInspect.xy + (px - viewportAndScale.xy * 0.5) / pixelScale;
    int2 cell = int2(floor(srcPos));

    bool compare = flags.y > 0.5;
    bool useB = compare && (px.x >= viewportAndScale.w);
    int2 activeSize = useB ? int2(texSizes.zw) : int2(texSizes.xy);
    bool inBounds = (cell.x >= 0 && cell.y >= 0 && cell.x < activeSize.x && cell.y < activeSize.y);

    float3 color;
    if (inBounds) {
        if (useB) {
            color = texB.Load(int3(cell, 0)).rgb;
        } else {
            color = texA.Load(int3(cell, 0)).rgb;
        }
    } else {
        float checkSize = max(8.0, floor(10.0 * dpi + 0.5));
        int2 ck = int2(floor(px / checkSize));
        bool odd = ((ck.x + ck.y) & 1) != 0;
        color = odd ? checkerB.rgb : checkerA.rgb;
    }

    // Crisp 1-pixel adaptive grid when zoomed in.
    if (flags.x > 0.5 && inBounds && pixelScale >= 4.0) {
        float2 cellFrac = frac(srcPos);
        float2 edgeDist = min(cellFrac, 1.0 - cellFrac) * pixelScale;
        float minEdge = min(edgeDist.x, edgeDist.y);
        if (minEdge < 0.55) {
            float luma = dot(color, float3(0.2126, 0.7152, 0.0722));
            float3 lineColor = luma > 0.45 ? float3(0.0, 0.0, 0.0) : float3(1.0, 1.0, 1.0);
            float alpha = saturate((pixelScale - 3.5) / 5.0) * (flags.z > 0.5 ? 0.48 : 0.22);
            color = lerp(color, lineColor, alpha);
        }
    }

    int2 inspectCell = int2(floor(centerAndInspect.zw + 0.5));

    // Subtle hover cell highlight.
    if (hoverAndDpi.z > 0.5 && pixelScale >= 3.0) {
        int2 hoverCell = int2(floor(hoverAndDpi.xy + 0.5));
        if (cell.x == hoverCell.x && cell.y == hoverCell.y &&
            (cell.x != inspectCell.x || cell.y != inspectCell.y)) {
            float2 cellFrac = frac(srcPos);
            float2 edgeDist = min(cellFrac, 1.0 - cellFrac) * pixelScale;
            float border = max(1.0, 1.25 * dpi);
            if (min(edgeDist.x, edgeDist.y) < border) {
                float luma = dot(color, float3(0.2126, 0.7152, 0.0722));
                float3 hoverCol = luma > 0.55 ? float3(0.08, 0.08, 0.10) : float3(1.0, 1.0, 1.0);
                color = lerp(color, hoverCol, 0.65);
            }
        }
    }

    // Inspected pixel reticle (drawn outside the cell when zoomed so the target pixel stays unobstructed).
    if (pixelScale >= 5.0) {
        float2 cellMin = viewportAndScale.xy * 0.5 + (float2(inspectCell) - centerAndInspect.xy) * pixelScale;
        float2 cellMax = cellMin + float2(pixelScale, pixelScale);
        float2 d = max(cellMin - px, px - cellMax);
        float outer = max(d.x, d.y);
        float ring = max(1.5, 1.5 * dpi);
        float casing = max(1.0, 1.0 * dpi);
        if (outer > 0.0 && outer <= ring) {
            color = float3(1.0, 1.0, 1.0);
        } else if (outer > ring && outer <= ring + casing) {
            color = float3(0.05, 0.06, 0.08);
        }
    } else {
        float2 centerPx = viewportAndScale.xy * 0.5 + (float2(inspectCell) + 0.5 - centerAndInspect.xy) * pixelScale;
        float2 delta = abs(px - centerPx);
        float arm = 10.0 * dpi;
        float gap = max(2.5, pixelScale * 0.65);
        float core = max(0.9, 0.9 * dpi);
        float casing = core + max(1.0, 1.0 * dpi);
        bool onArm = (delta.x <= core && delta.y >= gap && delta.y <= arm) ||
                     (delta.y <= core && delta.x >= gap && delta.x <= arm);
        bool onCase = (delta.x <= casing && delta.y >= gap - 1.0 && delta.y <= arm + 1.0) ||
                      (delta.y <= casing && delta.x >= gap - 1.0 && delta.x <= arm + 1.0);
        if (onArm) {
            color = float3(1.0, 1.0, 1.0);
        } else if (onCase) {
            color = float3(0.05, 0.06, 0.08);
        }
    }

    // A/B split compare vertical divider & center grip pill.
    if (compare) {
        float distSplit = abs(px.x - viewportAndScale.w);
        float halfCore = max(1.0, 1.0 * dpi);
        float halfCase = halfCore + max(1.0, 1.0 * dpi);
        float gripHalfH = 18.0 * dpi;
        float gripHalfW = 4.5 * dpi;
        float dyCenter = abs(px.y - viewportAndScale.y * 0.5);
        if (dyCenter <= gripHalfH && distSplit <= gripHalfW) {
            float border = max(1.0, 1.2 * dpi);
            bool edge = (gripHalfH - dyCenter < border) || (gripHalfW - distSplit < border);
            color = edge ? float3(1.0, 1.0, 1.0) : accentColor.rgb;
        } else if (distSplit <= halfCore) {
            color = float3(1.0, 1.0, 1.0);
        } else if (distSplit <= halfCase) {
            color = float3(0.06, 0.07, 0.09);
        }
    }

    return float4(color, 1.0);
}
)";

struct alignas(16) ShaderConstants {
    std::array<float, 4> viewportAndScale{};
    std::array<float, 4> centerAndInspect{};
    std::array<float, 4> texSizes{};
    std::array<float, 4> hoverAndDpi{};
    std::array<float, 4> flags{};
    std::array<float, 4> checkerA{};
    std::array<float, 4> checkerB{};
    std::array<float, 4> accentColor{};
};

static_assert(sizeof(ShaderConstants) == 128);
static_assert(sizeof(ShaderConstants) % 16 == 0);

wil::com_ptr<ID3DBlob> compile_shader(const char* entry, const char* profile) {
    wil::com_ptr<ID3DBlob> code;
    wil::com_ptr<ID3DBlob> errors;
    THROW_IF_FAILED(D3DCompile(magnifierShader, sizeof(magnifierShader) - 1, "LensMagnifier",
                               nullptr, nullptr, entry, profile,
                               D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), errors.put()));
    return code;
}

std::array<float, 4> rgb24_to_float4(std::uint32_t rgb) noexcept {
    return {
        static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(rgb & 0xFFu) / 255.0f,
        1.0f,
    };
}

} // namespace

LensRenderer::LensRenderer()
    : vertexCode_(compile_shader("vs", "vs_4_0")),
      pixelCode_(compile_shader("ps", "ps_4_0")) {}

void LensRenderer::reset_device_resources() noexcept {
    vertexShader_.reset();
    pixelShader_.reset();
    constants_.reset();
    rasterizer_.reset();
    stagingPixel_.reset();
    generation_ = 0;
}

void LensRenderer::ensure_device_resources(ID3D11Device* device, std::uint64_t generation) {
    THROW_HR_IF(E_INVALIDARG, !device);
    if (generation_ == generation && vertexShader_ && pixelShader_ && constants_ && rasterizer_ && stagingPixel_) {
        return;
    }
    reset_device_resources();

    THROW_IF_FAILED(device->CreateVertexShader(vertexCode_->GetBufferPointer(), vertexCode_->GetBufferSize(),
                                               nullptr, vertexShader_.put()));
    THROW_IF_FAILED(device->CreatePixelShader(pixelCode_->GetBufferPointer(), pixelCode_->GetBufferSize(),
                                              nullptr, pixelShader_.put()));

    const D3D11_BUFFER_DESC constDesc{
        static_cast<UINT>(sizeof(ShaderConstants)),
        D3D11_USAGE_DEFAULT,
        D3D11_BIND_CONSTANT_BUFFER,
        0,
        0,
        0,
    };
    THROW_IF_FAILED(device->CreateBuffer(&constDesc, nullptr, constants_.put()));

    D3D11_RASTERIZER_DESC rastDesc{};
    rastDesc.FillMode = D3D11_FILL_SOLID;
    rastDesc.CullMode = D3D11_CULL_NONE;
    rastDesc.DepthClipEnable = FALSE;
    THROW_IF_FAILED(device->CreateRasterizerState(&rastDesc, rasterizer_.put()));

    D3D11_TEXTURE2D_DESC stagingDesc{};
    stagingDesc.Width = 1;
    stagingDesc.Height = 1;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    THROW_IF_FAILED(device->CreateTexture2D(&stagingDesc, nullptr, stagingPixel_.put()));

    generation_ = generation;
}

void LensRenderer::ensure_frame_texture(ID3D11Device* device, IntSize size, GpuFrame& dst) {
    THROW_HR_IF(E_INVALIDARG, !device || size.empty());
    if (dst.valid() && dst.size == size) {
        wil::com_ptr<ID3D11Device> existingDevice;
        dst.texture->GetDevice(existingDevice.put());
        if (existingDevice.get() == device) {
            return;
        }
    }
    dst.reset();

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(size.width);
    desc.Height = static_cast<UINT>(size.height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    wil::com_ptr<ID3D11Texture2D> texture;
    THROW_IF_FAILED(device->CreateTexture2D(&desc, nullptr, texture.put()));
    wil::com_ptr<ID3D11ShaderResourceView> srv;
    THROW_IF_FAILED(device->CreateShaderResourceView(texture.get(), nullptr, srv.put()));

    dst.texture = std::move(texture);
    dst.srv = std::move(srv);
    dst.size = size;
}

void LensRenderer::copy_subregion(ID3D11Device* device, ID3D11DeviceContext* context,
                                  ID3D11Texture2D* source, IntSize contentSize, GpuFrame& dst) {
    THROW_HR_IF(E_INVALIDARG, !device || !context || !source || contentSize.empty());
    D3D11_TEXTURE2D_DESC srcDesc{};
    source->GetDesc(&srcDesc);
    THROW_HR_IF(E_BOUNDS, static_cast<UINT>(contentSize.width) > srcDesc.Width ||
                          static_cast<UINT>(contentSize.height) > srcDesc.Height);

    ensure_frame_texture(device, contentSize, dst);
    const D3D11_BOX region{0, 0, 0, static_cast<UINT>(contentSize.width), static_cast<UINT>(contentSize.height), 1};
    context->CopySubresourceRegion(dst.texture.get(), 0, 0, 0, 0, source, 0, &region);
}

void LensRenderer::clone_frame(ID3D11Device* device, ID3D11DeviceContext* context,
                               const GpuFrame& source, GpuFrame& dst) {
    THROW_HR_IF(E_INVALIDARG, !device || !context || !source.valid());
    ensure_frame_texture(device, source.size, dst);
    context->CopyResource(dst.texture.get(), source.texture.get());
}

std::optional<RgbColor> LensRenderer::sample_pixel(ID3D11Device* device, ID3D11DeviceContext* context,
                                                   std::uint64_t generation, const GpuFrame& frame,
                                                   IntPoint pixel) {
    if (!device || !context || !frame.valid()) {
        return std::nullopt;
    }
    if (pixel.x < 0 || pixel.y < 0 || pixel.x >= frame.size.width || pixel.y >= frame.size.height) {
        return std::nullopt;
    }
    ensure_device_resources(device, generation);

    const UINT x = static_cast<UINT>(pixel.x);
    const UINT y = static_cast<UINT>(pixel.y);
    const D3D11_BOX box{x, y, 0, x + 1, y + 1, 1};
    context->CopySubresourceRegion(stagingPixel_.get(), 0, 0, 0, 0, frame.texture.get(), 0, &box);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    THROW_IF_FAILED(context->Map(stagingPixel_.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const auto unmap = wil::scope_exit([&] { context->Unmap(stagingPixel_.get(), 0); });
    const auto* bytes = static_cast<const std::uint8_t*>(mapped.pData);
    return RgbColor::from_bgra(bytes[0], bytes[1], bytes[2], bytes[3]);
}

LensRenderer::Pixels LensRenderer::read_frame(ID3D11Device* device, ID3D11DeviceContext* context, const GpuFrame& frame, RECT part) {
    THROW_HR_IF(E_INVALIDARG, !device || !context || !frame.valid());
    const RECT all{0, 0, frame.size.width, frame.size.height};
    if (!IntersectRect(&part, &part, &all)) { return {}; }
    D3D11_TEXTURE2D_DESC desc{};
    frame.texture->GetDesc(&desc);
    desc.Width = static_cast<UINT>(part.right - part.left);
    desc.Height = static_cast<UINT>(part.bottom - part.top);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    wil::com_ptr<ID3D11Texture2D> staging;
    THROW_IF_FAILED(device->CreateTexture2D(&desc, nullptr, staging.put()));
    const D3D11_BOX box{static_cast<UINT>(part.left), static_cast<UINT>(part.top), 0, static_cast<UINT>(part.right), static_cast<UINT>(part.bottom), 1};
    context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, frame.texture.get(), 0, &box);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    THROW_IF_FAILED(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
    const auto unmap = wil::scope_exit([&] { context->Unmap(staging.get(), 0); });
    Pixels pixels{std::vector<std::uint8_t>(std::size_t{4} * desc.Width * desc.Height), 4 * desc.Width};
    for (std::size_t row = 0; row < desc.Height; ++row) {
        std::memcpy(pixels.bytes.data() + row * pixels.stride, static_cast<const std::uint8_t*>(mapped.pData) + row * mapped.RowPitch, pixels.stride);
    }
    return pixels;
}

void LensRenderer::draw(ID3D11Device* device, ID3D11DeviceContext* context, std::uint64_t generation,
                        ID3D11RenderTargetView* target, SIZE targetPixels,
                        const GpuFrame* primary, const GpuFrame* secondary, const RenderParams& params) {
    THROW_HR_IF(E_INVALIDARG, !device || !context || !target || targetPixels.cx <= 0 || targetPixels.cy <= 0);
    ensure_device_resources(device, generation);

    const float vpW = static_cast<float>(targetPixels.cx);
    const float vpH = static_cast<float>(targetPixels.cy);
    const float dpi = std::max(1.0f, params.dpiScale);
    const float pixelScale = std::max(0.25f, params.zoom * dpi);
    const bool compare = params.compareMode && primary && primary->valid() && secondary && secondary->valid();

    ShaderConstants constants{};
    constants.viewportAndScale = {vpW, vpH, pixelScale, vpW * std::clamp(params.splitRatio, 0.05f, 0.95f)};
    constants.centerAndInspect = {
        params.center.x,
        params.center.y,
        static_cast<float>(params.inspectPixel.x),
        static_cast<float>(params.inspectPixel.y),
    };
    constants.texSizes = {
        primary && primary->valid() ? static_cast<float>(primary->size.width) : 0.0f,
        primary && primary->valid() ? static_cast<float>(primary->size.height) : 0.0f,
        secondary && secondary->valid() ? static_cast<float>(secondary->size.width) : 0.0f,
        secondary && secondary->valid() ? static_cast<float>(secondary->size.height) : 0.0f,
    };
    constants.hoverAndDpi = {
        params.hoverPixel ? static_cast<float>(params.hoverPixel->x) : -1.0f,
        params.hoverPixel ? static_cast<float>(params.hoverPixel->y) : -1.0f,
        params.hoverPixel ? 1.0f : 0.0f,
        dpi,
    };
    constants.flags = {
        params.showGrid ? 1.0f : 0.0f,
        compare ? 1.0f : 0.0f,
        params.highContrast ? 1.0f : 0.0f,
        0.0f,
    };
    if (params.highContrast) {
        constants.checkerA = rgb24_to_float4(params.darkTheme ? 0x000000 : 0xFFFFFF);
        constants.checkerB = rgb24_to_float4(params.darkTheme ? 0x202020 : 0xDCDCDC);
    } else if (params.darkTheme) {
        constants.checkerA = rgb24_to_float4(0x16191F);
        constants.checkerB = rgb24_to_float4(0x1D2129);
    } else {
        constants.checkerA = rgb24_to_float4(0xE8ECEF);
        constants.checkerB = rgb24_to_float4(0xDCE2E7);
    }
    constants.accentColor = rgb24_to_float4(params.accentRgb);

    context->UpdateSubresource(constants_.get(), 0, nullptr, &constants, 0, 0);

    const D3D11_VIEWPORT viewport{0.0f, 0.0f, vpW, vpH, 0.0f, 1.0f};
    context->RSSetViewports(1, &viewport);
    context->RSSetState(rasterizer_.get());
    context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
    context->OMSetDepthStencilState(nullptr, 0);
    context->OMSetRenderTargets(1, &target, nullptr);

    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertexShader_.get(), nullptr, 0);
    context->PSSetShader(pixelShader_.get(), nullptr, 0);

    ID3D11Buffer* const cbs[]{constants_.get()};
    context->PSSetConstantBuffers(0, 1, cbs);

    ID3D11ShaderResourceView* const srvs[]{
        primary && primary->valid() ? primary->srv.get() : nullptr,
        secondary && secondary->valid() ? secondary->srv.get() : nullptr,
    };
    context->PSSetShaderResources(0, 2, srvs);

    context->Draw(3, 0);

    ID3D11ShaderResourceView* const nullSrvs[]{nullptr, nullptr};
    context->PSSetShaderResources(0, 2, nullSrvs);
}

} // namespace lens
