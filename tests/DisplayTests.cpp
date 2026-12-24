#include <composia/Panel.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/Text.hpp>
#include "support/TestSupport.hpp"

using namespace composia;
using testing::require;

namespace {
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
    return testing::run(argc, argv, {{"panel", panel}});
}
