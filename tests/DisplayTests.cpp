#include <composia/Panel.hpp>
#include <composia/Image.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/Text.hpp>
#include <composia/TextBox.hpp>
#include <composia/ElementWindow.hpp>
#include "support/TestSupport.hpp"

using namespace composia;
using testing::require;

namespace {
int placeholder(const testing::Options& options) {
    Application app{options.warp};
    {
        using namespace winrt::Windows::Graphics::DirectX;
        auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Query", .fontSize = 24,
            .background = RGB(0, 0, 0), .placeholder = L"\u2588", .placeholderColor = RGB(255, 0, 0)});
        ElementWindow owner(app, L"Placeholder", 160, 80, field);
        SendMessageW(owner.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        auto peer = automation_peer(*field);
        require(!!peer, "Missing text box automation peer");
        wil::unique_variant hint;
        THROW_IF_FAILED(peer->GetPropertyValue(UIA_HelpTextPropertyId, hint.addressof()));
        require(hint.vt == VT_BSTR && std::wstring_view(hint.bstrVal) == L"\u2588", "Missing hint in UIA help");
        const auto surface = app.graphics().composition_device().CreateDrawingSurface({160, 80},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        owner.elements().set_viewport({160, 80});
        auto red = [&](int y) {
            owner.elements().update_layout();
            ScopedSurfaceDraw draw(surface, app.graphics(), 96);
            owner.elements().paint(draw);
            draw.finish();
            app.commit();
            return testing::surface_pixel(app, surface, 11, y).r;
        };
        require(red(20) > 200 && red(48) == 0 && field->text().empty() && !field->can_undo(),
                "Hint misplaced or affected the document");
        field->set_text(L" ");
        require(red(20) == 0, "Hint covered nonempty text");
    }
    {
        auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Note", .multiline = true});
        ElementWindow owner(app, L"Collapse", 240, 100, field);
        owner.elements().set_viewport({240, 100});
        owner.elements().update_layout();
        (void)owner.snapshot({0, 0, 200, 80});
        field->set_collapsed(true);
        auto style = field->options();
        style.fontSize = 18;
        field->set_style(style);
        field->set_text(L"Some short text");
        field->set_collapsed(false);
        owner.elements().update_layout();
        (void)owner.snapshot({0, 0, 200, 80});
        require(field->send(EM_GETLINECOUNT) == 1, "Hidden edit changed wrapping after expansion");
    }
    app.close();
    return 0;
}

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
    return testing::run(argc, argv, {{"panel", panel}, {"image", image}, {"placeholder", placeholder}});
}
