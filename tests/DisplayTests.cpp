#include <composia/Panel.hpp>
#include <composia/Image.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/Text.hpp>
#include "support/TestSupport.hpp"

using namespace composia;
using testing::require;

namespace {
int image(const testing::Options& options) {
    using namespace winrt::Windows::Graphics::DirectX;
    Application app{options.warp};
    {
        auto& graphics = app.graphics();
        const auto surface = graphics.composition_device().CreateDrawingSurface({80, 80},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        auto image = std::make_shared<Image>(2, 1, std::vector<std::uint32_t>{0xff00aa00, 0xff00aa00}, L"Sample");
        ElementTree tree(image);
        tree.set_background(0xffffff);
        tree.set_viewport({40, 40});
        auto render = [&] {
            tree.update_layout();
            ScopedSurfaceDraw draw(surface, graphics, 192);
            tree.paint(draw);
            draw.finish();
            app.commit();
        };
        render();
        require(image->desired_size().width == 2 && image->desired_size().height == 1 &&
                image->accessibility()->name == L"Sample", "Incorrect intrinsic size or alternate text");
        const auto pixel = [&](int y) { return testing::surface_pixel(app, surface, 40, y); };
        require(testing::matches(pixel(40), 0x00aa00) && testing::matches(pixel(8), 0xffffff),
                "Uniform scaling did not center the image");
        graphics.recreate();
        image->set_stretch(Image::Stretch::fill);
        render();
        require(testing::matches(pixel(8), 0x00aa00), "Device recovery or stretch failed");
        require(testing::throws<std::invalid_argument>([] { Image bad{2, 2, {0}}; }), "Accepted a short pixel buffer");
        require(testing::throws<std::invalid_argument>([] { Image tooWide{16385, 1, std::vector<std::uint32_t>(16385)}; }),
                "Accepted an image exceeding a D3D11 texture");
    }
    app.close();
    return 0;
}

int panel(const testing::Options& options) {
    Application app{options.warp};
    {
        using namespace winrt::Windows::Graphics::DirectX;
        auto& graphics = app.graphics();
        const auto surface = graphics.composition_device().CreateDrawingSurface({160, 80},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        auto panel = std::make_shared<Panel>([](ScopedSurfaceDraw& d, layout::Size s) {
            d.context()->FillRectangle({0, 0, s.width, s.height}, d.solid_brush(0x006644));
        });
        auto label = std::make_shared<Text>(L"\u2588", Text::Style{.fontSize = 24, .foreground = 0xffffff});
        panel->add(label);
        ElementTree tree(panel);
        tree.set_viewport({80, 40});
        auto render = [&] {
            tree.update_layout();
            ScopedSurfaceDraw draw(surface, graphics, 192);
            tree.paint(draw);
            draw.finish();
            app.commit();
        };
        render();
        require(testing::matches(testing::surface_pixel(app, surface, 150, 60), 0x006644), "Panel missed its far edge");
        require(testing::surface_pixel(app, surface, 10, 26).r > 200, "Panel covered its child");
        panel->set_painter({});
        render();
        require(testing::surface_pixel(app, surface, 150, 60).a == 0, "Cleared painter still drew");
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"panel", panel}, {"image", image}});
}
