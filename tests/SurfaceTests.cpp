#include <composia/Application.hpp>
#include <composia/CompositionWindowTarget.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/TextLayout.hpp>
#include "support/TestSupport.hpp"
#include <iostream>
#include <vector>

// A window's composition target and drawing into its surface: the visual tree it builds, sizing
// at each DPI, and the pixels a drawing scope produces, before and after a device replacement.
using namespace composia;
using testing::require;

namespace {
void verify_pixels(Application& app, const composition::CompositionDrawingSurface& surface, TextLayout& text, UINT dpi) {
    ScopedSurfaceDraw draw{surface, app.graphics(), dpi};
    require(draw.text_factory().get() == app.graphics().text_factory().get(), "The scope has another text factory");
    require(draw.interop().get() == surface.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>().get(),
        "The scope's interop is not the surface's");
    const auto dc = draw.context().get();
    dc->Clear(D2D1::ColorF(D2D1::ColorF::Black));
    dc->FillRectangle({8, 8, 24, 24}, draw.solid_brush(D2D1::ColorF(D2D1::ColorF::Red)));
    require(draw.solid_brush(0xFF0000) == draw.solid_brush(D2D1::ColorF(D2D1::ColorF::Red)), "A brush was not reused for the same color");
    text.resize(78, 27);
    dc->DrawTextLayout({32, 8}, text.layout().get(), draw.solid_brush(0xFFFFFF));
    THROW_IF_FAILED(dc->Flush());

    wil::com_ptr<ID2D1Image> image;
    dc->GetTarget(image.put());
    auto bitmap = image.query<ID2D1Bitmap1>();
    const auto size = surface.Size();
    const D2D1_SIZE_U pixelSize{static_cast<UINT32>(size.Width), static_cast<UINT32>(size.Height)};
    auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, bitmap->GetPixelFormat());
    wil::com_ptr<ID2D1Bitmap1> readback;
    THROW_IF_FAILED(dc->CreateBitmap(pixelSize, nullptr, 0, properties, readback.put()));
    const auto offset = draw.update_offset();
    const D2D1_RECT_U source{static_cast<UINT32>(offset.x), static_cast<UINT32>(offset.y),
        static_cast<UINT32>(offset.x) + pixelSize.width, static_cast<UINT32>(offset.y) + pixelSize.height};
    THROW_IF_FAILED(readback->CopyFromBitmap(nullptr, bitmap.get(), &source));
    D2D1_MAPPED_RECT mapped{};
    THROW_IF_FAILED(readback->Map(D2D1_MAP_OPTIONS_READ, &mapped));
    const auto unmap = wil::scope_exit([&] { LOG_IF_FAILED(readback->Unmap()); });
    const auto pixel = [&](unsigned x, unsigned y) { return mapped.bits + y * mapped.pitch + x * 4; };
    const auto scale = static_cast<float>(dpi) / 96.0f;
    const auto red = pixel(static_cast<unsigned>(16 * scale), static_cast<unsigned>(16 * scale));
    require(red[2] > 240 && red[1] < 8 && red[0] < 8 && red[3] == 255, "Rectangle pixels have wrong color or offset");
    const auto black = pixel(1, 1);
    require(black[0] == 0 && black[1] == 0 && black[2] == 0 && black[3] == 255, "Clear did not cover the surface");
    unsigned textPixels{};
    for (unsigned y = static_cast<unsigned>(8 * scale); y < static_cast<unsigned>(35 * scale); ++y) {
        for (unsigned x = static_cast<unsigned>(32 * scale); x < static_cast<unsigned>(110 * scale); ++x) {
            if (pixel(x, y)[0] > 100) { ++textPixels; }
        }
    }
    require(textPixels > 50, "Text glyph pixels were not rendered");
    draw.finish();
    std::cout << "dpi=" << dpi << " atlas_offset=" << offset.x << ',' << offset.y << " text_pixels=" << textPixels << '\n';
}

// A small repaint in one window must preserve its own pixels while another
// window is resizing. These sizes reproduce a bad retained copy in Composition
// on both hardware (Direct3D debug layer) and WARP (device removal).
int resize(const testing::Options& options) {
    Application app{options.warp};
    Window inbox{app, L"Inbox", 1662, 990}, compose{app, L"Compose", 1130, 720};
    auto& graphics = app.graphics();
    CompositionWindowTarget back{app.compositor(), graphics, inbox.hwnd()};
    CompositionWindowTarget front{app.compositor(), graphics, compose.hwnd()};
    constexpr unsigned background = 0x143C85, foreground = 0xCC4010;
    back.resize({1662, 990}, 96);
    {
        ScopedSurfaceDraw draw{back.surface(), graphics, 96};
        draw.clear_opaque(background);
        draw.finish();
    }
    app.commit();
    const RECT dirty{0, 160, 253, 328};
    for (LONG i = 0; i < 16; ++i) {
        const SIZE size{1130 + i * 11, 720 + i * 7};
        front.resize(size, 96);
        const auto current = front.surface();
        front.resize(size, 96);
        require(current == front.surface() && current.SizeInt32().Width == size.cx && current.SizeInt32().Height == size.cy,
            "The window did not keep its correctly sized surface");
        const unsigned status = i % 2 ? 0x60C040 : 0xD09020;
        ScopedSurfaceDraw draw{front.surface(), graphics, 96};
        draw.clear_opaque(foreground);
        draw.finish();
        ScopedSurfaceDraw partial{back.surface(), graphics, 96, dirty};
        partial.clear_opaque(status);
        partial.finish();
        app.commit();
        require(front.brush().Surface() == front.surface(), "The brush kept the previous window surface");
        require(testing::matches(testing::surface_pixel(app, front.surface(), size.cx - 1, size.cy - 1), foreground),
            "The resized window did not paint its new corner");
        require(testing::matches(testing::surface_pixel(app, back.surface(), 25, 180), status),
            "The background window lost its partial update");
        require(testing::matches(testing::surface_pixel(app, back.surface(), 25, 25), background) &&
            testing::matches(testing::surface_pixel(app, back.surface(), 900, 540), background),
            "The resizing window overwrote retained pixels in the background window");
    }
    return 0;
}

int pixels(const testing::Options& options) {
    Application app{options.warp};
    {
        Window window{app, L"Surface test", 320, 240};
        CompositionWindowTarget target{app.compositor(), app.graphics(), window.hwnd()};
        // The tree: the window target shows the root, whose bottom child is the canvas sprite that
        // paints the drawing surface through the brush.
        require(target.target().Root() == target.root(), "The window target does not show the root");
        require(target.root().Children().Count() == 1 && target.root().Children().First().Current() == target.canvas(),
            "The canvas is not the root's only child");
        require(target.canvas().Brush() == target.brush() && target.brush().Surface() == target.surface(),
            "The canvas does not paint the drawing surface");
        TextLayout text{app.graphics().text_factory().get(), L"Text", 18};
        for (UINT dpi : {96u, 120u, 144u, 168u, 192u}) {
            const SIZE pixelSize{static_cast<LONG>(160 * dpi / 96), static_cast<LONG>(80 * dpi / 96)};
            target.resize(pixelSize, dpi);
            const auto logical = target.logical_size();
            require(logical.x == 160 && logical.y == 80 && target.root().Scale().x == static_cast<float>(dpi) / 96.0f,
                "The tree was not sized in DIPs and scaled for the DPI");
            target.resize({0, 0}, dpi);
            target.resize(pixelSize, 0);
            require(target.logical_size() == logical, "An empty size or a zero DPI changed the target");
            verify_pixels(app, target.surface(), text, dpi);
            app.graphics().recreate();
            verify_pixels(app, target.surface(), text, dpi);
        }
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"pixels", pixels}, {"resize", resize}});
}
