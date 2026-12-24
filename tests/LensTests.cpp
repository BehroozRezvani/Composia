#include "support/TestSupport.hpp"
#include "LensWindow.hpp"
#include <windows.graphics.capture.interop.h>
#include "LensModel.hpp"
#include "LensRenderer.hpp"
#include "Palette.hpp"
#include "Panels.hpp"
#include <wincodec.h>

#include <d3d11.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>

namespace {

using namespace lens;

using composia::testing::require;

bool close_to(double a, double b, double eps = 0.05) {
    return std::abs(a - b) <= eps;
}

void test_color_conversions() {
    const RgbColor black{0, 0, 0, 255};
    const RgbColor white{255, 255, 255, 255};
    const RgbColor red{255, 0, 0, 255};
    const RgbColor green{0, 255, 0, 255};
    const RgbColor blue{0, 0, 255, 255};
    const RgbColor accent{45, 127, 249, 255};

    require(format_hex(black) == L"#000000", "Black HEX mismatch");
    require(format_hex(white) == L"#FFFFFF", "White HEX mismatch");
    require(format_hex(accent) == L"#2D7FF9", "Accent HEX mismatch");
    require(format_rgb(accent) == L"rgb(45, 127, 249)", "Accent RGB mismatch");

    require(rgb_to_hsl(black) == HslColor{0, 0, 0}, "Black HSL mismatch");
    require(rgb_to_hsl(white) == HslColor{0, 0, 100}, "White HSL mismatch");
    require(rgb_to_hsl(red) == HslColor{0, 100, 50}, "Red HSL mismatch");
    require(rgb_to_hsl(green) == HslColor{120, 100, 50}, "Green HSL mismatch");
    require(rgb_to_hsl(blue) == HslColor{240, 100, 50}, "Blue HSL mismatch");
    require(format_hsl(accent) == L"hsl(216, 94%, 58%)", "Accent HSL format mismatch");
    require(format_color(accent, ColorFormat::hex) == L"#2D7FF9", "format_color HEX mismatch");
    require(format_color(accent, ColorFormat::rgb) == L"rgb(45, 127, 249)", "format_color RGB mismatch");
    require(format_color(accent, ColorFormat::hsl) == L"hsl(216, 94%, 58%)", "format_color HSL mismatch");

    require(close_to(relative_luminance(black), 0.0, 1e-4), "Black luminance mismatch");
    require(close_to(relative_luminance(white), 1.0, 1e-4), "White luminance mismatch");
    require(close_to(contrast_ratio(white, black), 21.0, 0.05), "White/black contrast mismatch");
    require(prefers_dark_ink(white), "White background should prefer dark ink");
    require(!prefers_dark_ink(black), "Black background should prefer light ink");

    const auto sameDelta = color_delta(accent, accent);
    require(sameDelta.identical() && sameDelta.max_abs() == 0, "Identical delta failed");
    require(format_delta(accent, accent) == L"Identical (Δ0)", "Identical delta format failed");

    const auto diffDelta = color_delta({10, 20, 30, 255}, {25, 15, 30, 255});
    require(diffDelta == RgbDelta{15, -5, 0} && diffDelta.max_abs() == 15, "RGB delta failed");
}

void test_lens_model_navigation_and_zoom() {
    LensModel model;
    require(model.mode() == ViewMode::empty, "Initial mode must be empty");
    require(!model.has_any_frame() && !model.can_compare(), "Initial model must have no frames");

    model.on_live_frame({200, 100}, L"Test Window");
    require(model.mode() == ViewMode::live, "First frame must enter live mode");
    require(model.inspected_pixel() == IntPoint{100, 50}, "First frame must center at midpoint");

    model.set_zoom(100.0f);
    require(close_to(model.zoom(), LensModel::maxZoom, 1e-4), "Zoom upper clamp failed");
    model.set_zoom(0.1f);
    require(close_to(model.zoom(), LensModel::minZoom, 1e-4), "Zoom lower clamp failed");
    model.zoom_step(+1);
    require(close_to(model.zoom(), 2.0f, 1e-4), "Zoom step up from 1x failed");
    model.zoom_by_wheel(1.0f);
    require(model.zoom() > 2.0f, "Wheel zoom in failed");

    model.set_zoom(8.0f);
    model.center_on_pixel({40, 25});
    const FloatSize vp{320.0f, 240.0f};
    const auto centerDip = model.source_to_dip({40.5f, 25.5f}, vp);
    require(close_to(centerDip.x, 160.0, 1e-3) && close_to(centerDip.y, 120.0, 1e-3), "Center pixel should map to viewport center");
    const auto roundTrip = model.dip_to_source(centerDip, vp);
    require(close_to(roundTrip.x, 40.5, 1e-3) && close_to(roundTrip.y, 25.5, 1e-3), "Coordinate round-trip failed");

    const auto hitCenter = model.hit_pixel({160.0f, 120.0f}, vp);
    require(hitCenter && *hitCenter == IntPoint{40, 25}, "Hit pixel at center failed");
    const auto hitRight = model.hit_pixel({168.0f, 120.0f}, vp);
    require(hitRight && *hitRight == IntPoint{41, 25}, "Hit pixel +1 cell failed");

    // Dragging right by 16 DIPs at 8x shifts center left by 2 source pixels.
    model.pan_by_dips(16.0f, -8.0f);
    require(model.inspected_pixel() == IntPoint{38, 26}, "Pan by DIPs failed");

    model.step_pixel(-1000, 1000);
    require(model.inspected_pixel() == IntPoint{0, 99}, "Step pixel clamping failed");

    model.reset_view();
    require(close_to(model.zoom(), LensModel::defaultZoom, 1e-4), "Reset zoom failed");
    require(model.inspected_pixel() == IntPoint{100, 50}, "Reset center failed");
}

void test_lens_model_freeze_compare_and_history() {
    LensModel model;
    model.on_live_frame({128, 64}, L"Editor");
    require(model.store_slot_a({128, 64}, L"Editor A"), "Store slot A failed");
    require(!model.can_compare(), "Cannot compare with only slot A");
    require(model.store_slot_b({128, 64}, L"Editor B"), "Store slot B failed");
    require(model.can_compare(), "Should be able to compare with A and B");

    require(model.toggle_compare() && model.mode() == ViewMode::compare_ab, "Toggle compare on failed");
    require(model.hit_split_handle({200.0f, 100.0f}, {400.0f, 300.0f}), "Split handle hit test failed");
    require(!model.hit_split_handle({100.0f, 100.0f}, {400.0f, 300.0f}), "Split handle miss test failed");

    model.nudge_split(0.8f);
    require(close_to(model.split_ratio(), LensModel::maxSplit, 1e-4), "Split upper clamp failed");
    model.nudge_split(-2.0f);
    require(close_to(model.split_ratio(), LensModel::minSplit, 1e-4), "Split lower clamp failed");

    require(model.swap_slots(), "Swap slots failed");
    require(model.slot_a().sourceName == L"Editor B" && model.slot_b().sourceName == L"Editor A", "Swapped slot metadata mismatch");

    require(model.toggle_compare() && model.mode() == ViewMode::live, "Toggle compare off should return to live");
    require(model.set_mode(ViewMode::frozen_a), "Could not switch to slot A");

    // Stopping live capture keeps frozen slots available.
    model.clear_live_capture();
    require(model.mode() == ViewMode::frozen_a && model.slot_a().populated, "Stopping live should keep frozen frame");

    // Swatch history dedup, promotion, and capacity cap.
    require(model.record_swatch({10, 20, 30, 255}, {1, 2}, L"A"), "Record first swatch failed");
    require(!model.record_swatch({10, 20, 30, 255}, {1, 2}, L"A"), "Duplicate top swatch should not re-add");
    require(model.record_swatch({40, 50, 60, 255}, {3, 4}, L"A"), "Record second swatch failed");
    require(model.record_swatch({10, 20, 30, 255}, {5, 6}, L"A"), "Promoting existing color should succeed");
    require(model.history().size() == 2 && model.history().front().pixel == IntPoint{5, 6}, "Promoted swatch should move to front");

    for (int i = 0; i < 80; ++i) {
        model.record_swatch({static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(i * 2), 99, 255}, {i, 0}, L"Bulk");
    }
    require(model.history().size() == LensModel::maxHistory, "History must cap at maxHistory");

    // Device loss clears GPU frames while preserving swatch history and user grid/zoom settings.
    model.set_show_grid(false);
    model.clear_gpu_frames();
    require(model.mode() == ViewMode::empty && !model.has_any_frame(), "clear_gpu_frames must clear frames");
    require(!model.show_grid() && model.history().size() == LensModel::maxHistory, "clear_gpu_frames must keep preferences and history");
}

wil::com_ptr<ID3D11Texture2D> create_bgra_texture(ID3D11Device* device, UINT width, UINT height,
                                                  const std::uint32_t* bgraPixels) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = bgraPixels;
    init.SysMemPitch = width * 4;

    wil::com_ptr<ID3D11Texture2D> tex;
    THROW_IF_FAILED(device->CreateTexture2D(&desc, &init, tex.put()));
    return tex;
}

constexpr std::uint32_t pack_bgra(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
    return static_cast<std::uint32_t>(b) |
           (static_cast<std::uint32_t>(g) << 8) |
           (static_cast<std::uint32_t>(r) << 16) |
           (static_cast<std::uint32_t>(a) << 24);
}

void test_gpu_renderer_and_single_pixel_readback(bool warp) {
    wil::com_ptr<ID3D11Device> device;
    wil::com_ptr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
    THROW_IF_FAILED(D3D11CreateDevice(nullptr, warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                      nullptr, 0, D3D11_SDK_VERSION, device.put(), &level, context.put()));

    LensRenderer renderer;

    // 4x4 Frame A: 2x2 quadrants of Red, Green, Blue, Yellow.
    const std::uint32_t red = pack_bgra(240, 20, 30);
    const std::uint32_t green = pack_bgra(25, 220, 40);
    const std::uint32_t blue = pack_bgra(30, 80, 245);
    const std::uint32_t yellow = pack_bgra(245, 230, 20);
    const std::array<std::uint32_t, 16> pixelsA{
        red, red, green, green,
        red, red, green, green,
        blue, blue, yellow, yellow,
        blue, blue, yellow, yellow,
    };

    // 4x4 Frame B: solid cyan.
    const std::uint32_t cyan = pack_bgra(0, 200, 255);
    std::array<std::uint32_t, 16> pixelsB{};
    pixelsB.fill(cyan);

    const auto srcTexA = create_bgra_texture(device.get(), 4, 4, pixelsA.data());
    const auto srcTexB = create_bgra_texture(device.get(), 4, 4, pixelsB.data());

    GpuFrame frameA;
    GpuFrame frameB;
    LensRenderer::copy_subregion(device.get(), context.get(), srcTexA.get(), {4, 4}, frameA);
    LensRenderer::copy_subregion(device.get(), context.get(), srcTexB.get(), {4, 4}, frameB);

    // Verify 1x1 staging single-pixel sampling.
    const auto p00 = renderer.sample_pixel(device.get(), context.get(), 1, frameA, {0, 0});
    const auto p30 = renderer.sample_pixel(device.get(), context.get(), 1, frameA, {3, 0});
    const auto p03 = renderer.sample_pixel(device.get(), context.get(), 1, frameA, {0, 3});
    const auto p33 = renderer.sample_pixel(device.get(), context.get(), 1, frameA, {3, 3});
    require(p00 && *p00 == RgbColor{240, 20, 30, 255}, "Sample (0,0) red failed");
    require(p30 && *p30 == RgbColor{25, 220, 40, 255}, "Sample (3,0) green failed");
    require(p03 && *p03 == RgbColor{30, 80, 245, 255}, "Sample (0,3) blue failed");
    require(p33 && *p33 == RgbColor{245, 230, 20, 255}, "Sample (3,3) yellow failed");
    require(!renderer.sample_pixel(device.get(), context.get(), 1, frameA, {-1, 0}).has_value(), "Out-of-bounds negative pixel must return nullopt");
    require(!renderer.sample_pixel(device.get(), context.get(), 1, frameA, {4, 0}).has_value(), "Out-of-bounds high pixel must return nullopt");

    // Part of a frame reads back clipped and without row padding.
    const auto corner = LensRenderer::read_frame(device.get(), context.get(), frameA, {1, 1, 9, 3});
    const std::array<std::uint32_t, 6> expected{red, green, green, blue, yellow, yellow};
    require(corner.stride == 12 && corner.bytes.size() == sizeof(expected) && std::memcmp(corner.bytes.data(), expected.data(), sizeof(expected)) == 0,
            "Part of a frame read back wrongly");
    require(LensRenderer::read_frame(device.get(), context.get(), frameA, {4, 0, 9, 9}).bytes.empty() &&
            LensRenderer::read_frame(device.get(), context.get(), frameA) == LensRenderer::read_frame(device.get(), context.get(), frameA),
            "Reading outside a frame gave pixels, or one frame gave two pictures");

    // Verify GPU clone produces an independent frozen copy.
    GpuFrame cloned;
    LensRenderer::clone_frame(device.get(), context.get(), frameB, cloned);
    const auto pClone = renderer.sample_pixel(device.get(), context.get(), 1, cloned, {2, 2});
    require(pClone && *pClone == RgbColor{0, 200, 255, 255}, "Cloned frame sample failed");

    // Create 64x64 offscreen render target (at 16x zoom, 4x4 frame fills 64x64 exactly).
    D3D11_TEXTURE2D_DESC rtDesc{};
    rtDesc.Width = 64;
    rtDesc.Height = 64;
    rtDesc.MipLevels = 1;
    rtDesc.ArraySize = 1;
    rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtDesc.SampleDesc.Count = 1;
    rtDesc.Usage = D3D11_USAGE_DEFAULT;
    rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    wil::com_ptr<ID3D11Texture2D> rtTex;
    THROW_IF_FAILED(device->CreateTexture2D(&rtDesc, nullptr, rtTex.put()));
    wil::com_ptr<ID3D11RenderTargetView> rtv;
    THROW_IF_FAILED(device->CreateRenderTargetView(rtTex.get(), nullptr, rtv.put()));
    wil::com_ptr<ID3D11ShaderResourceView> rtSrv;
    THROW_IF_FAILED(device->CreateShaderResourceView(rtTex.get(), nullptr, rtSrv.put()));
    GpuFrame rtFrame{rtTex, rtSrv, {64, 64}};

    RenderParams params{};
    params.center = {2.0f, 2.0f};
    params.inspectPixel = {0, 0};
    params.zoom = 16.0f;
    params.dpiScale = 1.0f;
    params.showGrid = false;
    params.compareMode = false;

    renderer.draw(device.get(), context.get(), 1, rtv.get(), {64, 64}, &frameA, nullptr, params);
    context->OMSetRenderTargets(0, nullptr, nullptr);

    // Check top-left (inside red cell (0,0), away from reticle ring outside cell) and bottom-right (yellow cell (3,3)).
    const auto outTopLeft = renderer.sample_pixel(device.get(), context.get(), 1, rtFrame, {8, 8});
    const auto outBottomRight = renderer.sample_pixel(device.get(), context.get(), 1, rtFrame, {56, 56});
    require(outTopLeft && *outTopLeft == RgbColor{240, 20, 30, 255}, "Magnified render top-left quadrant mismatch");
    require(outBottomRight && *outBottomRight == RgbColor{245, 230, 20, 255}, "Magnified render bottom-right quadrant mismatch");

    // Simulate device recovery reset + generation bump, then render A/B split compare at 50%.
    renderer.reset_device_resources();
    params.compareMode = true;
    params.splitRatio = 0.5f;
    renderer.draw(device.get(), context.get(), 2, rtv.get(), {64, 64}, &frameA, &cloned, params);
    context->OMSetRenderTargets(0, nullptr, nullptr);

    const auto splitLeft = renderer.sample_pixel(device.get(), context.get(), 2, rtFrame, {8, 8});
    const auto splitRight = renderer.sample_pixel(device.get(), context.get(), 2, rtFrame, {56, 8});
    require(splitLeft && *splitLeft == RgbColor{240, 20, 30, 255}, "Split compare left side (Slot A) mismatch");
    require(splitRight && *splitRight == RgbColor{0, 200, 255, 255}, "Split compare right side (Slot B) mismatch");
}

// Measuring, contrast grades and the files Lens writes. None of it needs a window.
void test_measuring_and_files() {
    LensModel model;
    model.on_live_frame({100, 50}, L"Source");
    model.set_mode(ViewMode::live);
    model.measure({10, 20}, {4, 22});
    require(model.measurement() && model.measurement()->size() == IntSize{7, 3}, "A measurement does not count both ends");
    model.on_live_frame({8, 50}, L"Source");
    require(!model.measurement(), "A measurement outside a smaller picture stayed");
    require(contrast_grade(contrast_ratio({0, 0, 0}, {255, 255, 255})) == L"AAA" && contrast_grade(4.5) == L"AA" && contrast_grade(3.2) == L"AA large" &&
        contrast_grade(1) == L"fails AA", "A contrast grade is wrong");

    require(parse_hex("#2D7FF9") == RgbColor{45, 127, 249} && parse_hex("fff") == RgbColor{255, 255, 255} && parse_hex("#abc") == RgbColor{170, 187, 204} &&
        !parse_hex("") && !parse_hex("#12345") && !parse_hex("#gggggg") && !parse_hex("+12345"), "HEX was read wrongly");
    const std::vector<SwatchEntry> colors{{{45, 127, 249}, {3, 4}, L"Caf\u00E9 window"}, {{0, 0, 0}, {0, 0}, L""}};
    require(read_history(write_history(colors)) == colors, "Kept colors changed between runs");
    require(read_history("nonsense\n#00ff00 5\r\n\n#12 1 1 x\n#0000FF -3 x y").size() == 2, "Damaged lines were not skipped");
    require(write_palette(colors, L"a.txt") == "#2D7FF9\n#000000\n" && write_palette(colors, L"a.CSS") == ":root {\n  --color-1: #2D7FF9;\n  --color-2: #000000;\n}\n" &&
        write_palette(colors, L"a.gpl").starts_with("GIMP Palette\n") && write_palette(colors, L"a.gpl").ends_with("  0   0   0\t#000000\n"), "A palette file is not in its format");

    THROW_IF_FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    const auto com = wil::scope_exit([] { CoUninitialize(); });
    const auto path = std::filesystem::temp_directory_path() / (L"composia-lens-" + std::to_wstring(GetCurrentProcessId()) + L".png");
    const auto cleanup = wil::scope_exit([&] { DeleteFileW(path.c_str()); });
    // Two rows of three pixels with padding, and an alpha that must not matter.
    const std::array<std::uint8_t, 32> bytes{0, 0, 255, 0, 0, 255, 0, 9, 255, 0, 0, 255, 1, 1, 1, 1, 10, 20, 30, 0, 40, 50, 60, 0, 70, 80, 90, 0, 1, 1, 1, 1};
    write_png(path, {3, 2}, bytes, 16);
    const auto factory = wil::CoCreateInstance<IWICImagingFactory>(CLSID_WICImagingFactory);
    wil::com_ptr<IWICBitmapDecoder> decoder;
    THROW_IF_FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, decoder.put()));
    wil::com_ptr<IWICBitmapFrameDecode> frame;
    THROW_IF_FAILED(decoder->GetFrame(0, frame.put()));
    wil::com_ptr<IWICBitmapSource> back;
    THROW_IF_FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame.get(), back.put()));
    std::array<std::uint8_t, 24> read{};
    THROW_IF_FAILED(back->CopyPixels(nullptr, 12, static_cast<UINT>(read.size()), read.data()));
    require(read[2] == 255 && read[3] == 255 && read[5] == 255 && read[12] == 10 && read[22] == 90, "The PNG does not hold the picture");
}

// Only capture this test's own source window.
int capture_window(const composia::testing::Options& options) {
    using namespace composia;
    using namespace std::chrono_literals;
    if (!ScreenCapture::supported() || !testing::desktop_shown()) { return testing::skipped; }
    testing::reset_keyboard();
    Application app{options.warp};
    {
        ElementWindow source{app, L"Color sample", 360, 240, std::make_shared<Element>()};
        source.elements().set_background(0xD04A20);
        source.show(SW_SHOWNOACTIVATE);
        UpdateWindow(source.hwnd());
        app.commit();
        const auto interop = winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        capture::GraphicsCaptureItem item{nullptr};
        THROW_IF_FAILED(interop->CreateForWindow(source.hwnd(), winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));

        const auto palette = std::filesystem::temp_directory_path() / (L"composia-lens-capture-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
        const auto picture = std::filesystem::path{palette}.replace_extension(L".png");
        const auto cleanup = wil::scope_exit([&] { DeleteFileW(palette.c_str()); DeleteFileW(picture.c_str()); });
        LensWindow lens{app, palette};
        lens.show(SW_SHOWNOACTIVATE);
        require(lens.start_capture(item), "Lens could not start capturing the test window");
        const auto key = [&](WPARAM vk) {
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(lens.hwnd(), WM_KEYDOWN, vk, 1));
            THROW_IF_WIN32_BOOL_FALSE(PostMessageW(lens.hwnd(), WM_KEYUP, vk, 0xC0000001));
        };
        int stage{};
        const auto begin = std::chrono::steady_clock::now();
        Timer check{app, [&] {
            if (std::chrono::steady_clock::now() - begin >= 15s) {
                throw std::runtime_error("Timed out waiting for Lens at stage " + std::to_string(stage));
            }
            const auto& model = lens.model();
            const auto sample = model.primary_color();
            switch (stage) {
            case 0:
                if (!sample || sample->r <= 175 || sample->b >= 60) { return; }
                key('S');
                key('F');
                break;
            case 1:
                if (model.mode() != ViewMode::frozen_a) { return; }
                source.elements().set_background(0x206CD0);
                break;
            case 2:
                require(sample && sample->r > 175, "A frozen sample followed the live window");
                lens.save_image(picture);
                key('F');
                break;
            case 3:
                if (!sample || sample->b <= 175 || sample->r >= 60) { return; }
                key('B');
                key('V');
                break;
            case 4:
                if (model.mode() != ViewMode::compare_ab) { return; }
                require(sample && sample->r > 175 && model.secondary_color() && model.secondary_color()->b > 175,
                        "Compare lost the two source colors");
                app.graphics().recreate();
                break;
            case 5:
                if (model.mode() != ViewMode::live || !sample || sample->b <= 175) { return; }
                require(model.history().size() == 1 && !model.can_compare(), "Recovery lost history or retained old textures");
                require(std::filesystem::file_size(picture) > 100 && read_history(read_file(palette)).size() == 1, "The image or the kept color did not reach its file");
                THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(source.hwnd()));
                break;
            case 6:
                if (model.has_live_frame()) { return; }
                PostMessageW(lens.hwnd(), WM_CLOSE, 0, 0);
                break;
            default: return;
            }
            ++stage;
        }};
        check.start(60ms, true);
        require(app.run() == 0 && stage == 7, "Lens capture did not finish");
    }
    app.close();
    return 0;
}

// The window without a source: its commands wait, and kept colors come back and go out.
int window(const composia::testing::Options& options) {
    using namespace composia;
    testing::reset_keyboard();
    const auto palette = std::filesystem::temp_directory_path() / (L"composia-lens-window-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
    const auto exported = std::filesystem::path{palette}.replace_extension(L".css");
    const auto cleanup = wil::scope_exit([&] { DeleteFileW(palette.c_str()); DeleteFileW(exported.c_str()); });
    require(write_file(palette, "#2D7FF9 3 4 Kept\n#00FF00 1 1 Other\n"), "Could not write a palette to start from");
    Application app{options.warp};
    {
        LensWindow lens{app, palette};
        lens.show(SW_SHOWNOACTIVATE);
        const auto paint = [&] { lens.invalidate(); UpdateWindow(lens.hwnd()); lens.rethrow_callback_error(); app.commit(); };
        paint();
        require(lens.model().history().size() == 2 && lens.model().mode() == ViewMode::empty, "The kept colors did not come back");
        // The words are elements, which a screen reader can find.
        const std::function<bool(const Element&, std::wstring_view)> says = [&](const Element& element, std::wstring_view words) {
            const auto* text = dynamic_cast<const composia::Text*>(&element);
            return !element.collapsed() && ((text && text->text() == words) || std::ranges::any_of(element.children(), [&](const auto& child) { return says(*child, words); }));
        };
        require(says(lens.elements().root(), L"Composia Lens") && says(lens.elements().root(), L"Colors (2)"), "The first card or a heading has no text");
        lens.save_palette(exported);
        require(read_file(exported).starts_with(":root {\n  --color-1: #2D7FF9;"), "The palette was not exported");
        // Nothing is on view, so none of these may start or throw.
        lens.save_image(L"never.png");
        for (const wchar_t key : std::wstring_view{L"FAVXSCGM\x1B"}) { PostMessageW(lens.hwnd(), WM_KEYDOWN, key, 1); }
        app.post([] { PostQuitMessage(0); });
        app.run();
        require(lens.model().mode() == ViewMode::empty && !lens.model().can_compare() && !lens.model().show_grid(), "A command ran without a picture, or the grid did not turn off");
        app.graphics().recreate();
        paint();
        SetWindowPos(lens.hwnd(), nullptr, 0, 0, MulDiv(1300, lens.dpi(), 96), MulDiv(640, lens.dpi(), 96), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        paint();
        THROW_IF_WIN32_BOOL_FALSE(DestroyWindow(lens.hwnd()));
        lens.rethrow_callback_error();
    }
    app.close();
    return 0;
}

int inspect(const composia::testing::Options& options) {
    test_color_conversions();
    test_lens_model_navigation_and_zoom();
    test_lens_model_freeze_compare_and_history();
    test_gpu_renderer_and_single_pixel_readback(options.warp);
    test_measuring_and_files();
    return 0;
}
}

int main(int argc, char** argv) {
    return composia::testing::run(argc, argv, {{"inspect", inspect}, {"window", window}, {"capture", capture_window}});
}
