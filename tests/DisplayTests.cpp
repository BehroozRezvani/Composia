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
    {
        // Detached, collapsed, and scrolled-offscreen images must not pin a replaced ID2D1Device,
        // even when a derived ElementWindow overrides on_graphics_recreated() without calling base.
        class DerivedWindow final : public ElementWindow {
        public:
            using ElementWindow::ElementWindow;
            int recreatedCount{};
        protected:
            void on_graphics_recreated() override { ++recreatedCount; }
        };
        auto root = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto detached = std::make_shared<Image>(8, 8, std::vector<std::uint32_t>(64, 0xff112233u));
        auto collapsed = std::make_shared<Image>(8, 8, std::vector<std::uint32_t>(64, 0xff223344u));
        auto scroller = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::scroll});
        scroller->set_preferred_size({40, 20});
        auto scrollBody = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack});
        auto offscreen = std::make_shared<Image>(8, 8, std::vector<std::uint32_t>(64, 0xff334455u));
        auto filler = std::make_shared<Element>();
        filler->set_preferred_size({40, 100});
        scrollBody->add(offscreen);
        scrollBody->add(filler);
        scroller->add(scrollBody);
        root->add(detached);
        root->add(collapsed);
        root->add(scroller);

        DerivedWindow owner(app, L"Image device release", 80, 80, root);
        owner.elements().set_viewport({80, 80});
        owner.elements().update_layout();
        const auto surface = app.graphics().composition_device().CreateDrawingSurface({80, 80},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        {
            ScopedSurfaceDraw draw(surface, app.graphics(), 96);
            owner.elements().paint(draw);
            draw.finish();
        }
        app.commit();

        wil::com_ptr<ID2D1Device> oldDevice = app.graphics().d2d_device();
        root->remove(*detached);
        collapsed->set_collapsed(true);
        scroller->set_scroll_offset(80);
        owner.elements().update_layout();

        app.graphics().recreate();
        require(owner.recreatedCount == 1, "Derived ElementWindow on_graphics_recreated() did not run");
        oldDevice->AddRef();
        const ULONG refsBeforeReset = oldDevice->Release();
        // Reattaching and repainting the detached image must rebuild its bitmap cleanly.
        root->insert(0, detached);
        owner.elements().update_layout();
        {
            ScopedSurfaceDraw draw(surface, app.graphics(), 96);
            owner.elements().paint(draw);
            draw.finish();
        }
        app.commit();
        require(testing::matches(testing::surface_pixel(app, surface, 40, 4), 0x112233),
            "Reattached image did not repaint after device recreation");
        root->remove(*detached);
        detached.reset();
        root->remove(*collapsed);
        collapsed.reset();
        scrollBody->remove(*offscreen);
        offscreen.reset();
        oldDevice->AddRef();
        const ULONG refsAfterReset = oldDevice->Release();
        require(refsBeforeReset == refsAfterReset,
            "Detached, collapsed, or offscreen Image pinned the replaced ID2D1Device");
    }
    app.close();
    {
        // Painting the same retained Image on two independent GraphicsDevices (both at generation 1)
        // must not reuse the first device's bitmap (D2DERR_WRONG_FACTORY).
        auto sharedImage = std::make_shared<Image>(8, 8, std::vector<std::uint32_t>(64, 0xff445566u));
        ElementTree tree(sharedImage);
        tree.set_viewport({8, 8});
        tree.update_layout();
        Application host{options.warp};
        GraphicsDevice first{host.compositor(), options.warp};
        GraphicsDevice second{host.compositor(), options.warp};
        require(first.generation() == 1 && second.generation() == 1,
            "Independent graphics devices did not start at generation 1");
        const auto paint_on = [&](GraphicsDevice& device) {
            const auto surf = device.composition_device().CreateDrawingSurface({8, 8},
                DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
            ScopedSurfaceDraw draw(surf, device, 96);
            tree.paint(draw);
            draw.finish();
            host.commit();
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = desc.Height = desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            wil::com_ptr<ID3D11Texture2D> texture;
            THROW_IF_FAILED(device.d3d_device()->CreateTexture2D(&desc, nullptr, texture.put()));
            const RECT region{4, 4, 5, 5};
            THROW_IF_FAILED(surf.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop2>()->CopySurface(
                texture.get(), 0, 0, &region));
            D3D11_TEXTURE2D_DESC stagingDesc = desc;
            stagingDesc.Usage = D3D11_USAGE_STAGING;
            stagingDesc.BindFlags = 0;
            stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            wil::com_ptr<ID3D11Texture2D> staging;
            THROW_IF_FAILED(device.d3d_device()->CreateTexture2D(&stagingDesc, nullptr, staging.put()));
            device.d3d_context()->CopyResource(staging.get(), texture.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            THROW_IF_FAILED(device.d3d_context()->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
            const auto* bgra = static_cast<const std::uint8_t*>(mapped.pData);
            const testing::Pixel pixel{bgra[2], bgra[1], bgra[0], bgra[3]};
            device.d3d_context()->Unmap(staging.get(), 0);
            return pixel;
        };
        require(testing::matches(paint_on(first), 0x445566) && testing::matches(paint_on(second), 0x445566),
            "Image reused a bitmap from a different GraphicsDevice");
        host.close();
    }
    {
        // Downscaling a high-frequency striped image must use high-quality cubic filtering
        // rather than bilinear sampling that aliases alternating stripes to solid black or white.
        // At 20->4 (5:1), pixel centers land on exact source texel centers (2.5, 7.5, 12.5, 17.5),
        // so LINEAR samples pure black/white whereas HIGH_QUALITY_CUBIC averages to mid-grey.
        Application app2{options.warp};
        auto& graphics = app2.graphics();
        std::vector<std::uint32_t> stripes(20 * 20);
        for (std::size_t y = 0; y < 20; ++y) {
            for (std::size_t x = 0; x < 20; ++x) {
                stripes[y * 20 + x] = (x & 1) ? 0xffffffffu : 0xff000000u;
            }
        }
        auto img = std::make_shared<Image>(20, 20, std::move(stripes));
        img->set_stretch(Image::Stretch::fill);
        ElementTree tree(img);
        tree.set_viewport({4, 4});
        tree.update_layout();
        const auto surface = graphics.composition_device().CreateDrawingSurface({4, 4},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        {
            ScopedSurfaceDraw draw(surface, graphics, 96);
            tree.paint(draw);
            draw.finish();
        }
        app2.commit();
        const auto sample = testing::surface_pixel(app2, surface, 2, 2);
        require(sample.r >= 90 && sample.r <= 165 && sample.g >= 90 && sample.g <= 165 && sample.b >= 90 && sample.b <= 165,
            "Downscaled striped image aliased instead of filtering smoothly");

        // Physical destination size accounts for DPI: a 10x10 DIP box at 192 DPI is 20x20 physical
        // pixels (1:1, not shrinking), so alternating stripes stay crisp instead of blurring.
        tree.set_viewport({10, 10});
        tree.update_layout();
        const auto hiDpi = graphics.composition_device().CreateDrawingSurface({20, 20},
            DirectXPixelFormat::B8G8R8A8UIntNormalized, DirectXAlphaMode::Premultiplied);
        {
            ScopedSurfaceDraw draw(hiDpi, graphics, 192);
            tree.paint(draw);
            draw.finish();
        }
        app2.commit();
        const auto dark = testing::surface_pixel(app2, hiDpi, 2, 2);
        const auto light = testing::surface_pixel(app2, hiDpi, 3, 2);
        require(dark.r <= 10 && light.r >= 245, "1:1 high-DPI image unexpectedly blurred");
        app2.close();
    }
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

        // Nested wrappers sharing clips, narrowing clips, and a painter that mutates the D2D
        // transform must not leak transforms or skip clipping for children, paint_over, or siblings.
        struct DirtyTransform final : Element {
            explicit DirtyTransform() : Element(ElementLayout{ElementLayout::Kind::overlay}) {}
            void paint(ScopedSurfaceDraw& d) override {
                d.context()->SetTransform(D2D1::Matrix3x2F::Translation(40.f, 0.f));
            }
            void paint_over(ScopedSurfaceDraw& d) override {
                d.context()->FillRectangle({0, 0, 8, 8}, d.solid_brush(0x2040a0));
            }
        };
        auto container = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::stack, layout::Axis::horizontal});
        auto wrapper = std::make_shared<Element>(ElementLayout{ElementLayout::Kind::overlay});
        wrapper->set_preferred_size({30, 40});
        auto dirty = std::make_shared<DirtyTransform>();
        dirty->set_preferred_size({30, 40});
        auto inner = std::make_shared<Panel>([](ScopedSurfaceDraw& d, layout::Size s) {
            d.context()->FillRectangle({0, 0, s.width, s.height}, d.solid_brush(0xa03020));
        });
        inner->set_preferred_size({30, 40});
        inner->set_clip(layout::Rect{0, 0, 15, 40});
        dirty->add(inner);
        wrapper->add(dirty);
        auto sibling = std::make_shared<Panel>([](ScopedSurfaceDraw& d, layout::Size s) {
            d.context()->FillRectangle({0, 0, s.width, s.height}, d.solid_brush(0x20a040));
        });
        sibling->set_preferred_size({30, 40});
        container->add(wrapper);
        container->add(sibling);
        ElementTree clipTree(container);
        clipTree.set_viewport({80, 40});
        clipTree.update_layout();
        {
            ScopedSurfaceDraw draw(surface, graphics, 192);
            clipTree.paint(draw);
            draw.finish();
        }
        app.commit();
        // Scale is 2.0 (192 DPI): paint_over at [0..8] -> px [0..16], inner clipped to [0..15] -> px [0..30],
        // [15..30] transparent -> px [30..60], sibling at [30..60] -> px [60..120].
        require(testing::matches(testing::surface_pixel(app, surface, 4, 4), 0x2040a0),
            "paint_over did not receive a clean element transform");
        require(testing::matches(testing::surface_pixel(app, surface, 24, 4), 0xa03020),
            "Child did not receive a clean transform after parent paint mutated it");
        require(testing::surface_pixel(app, surface, 40, 4).a == 0,
            "Narrowing child clip was skipped");
        require(testing::matches(testing::surface_pixel(app, surface, 70, 4), 0x20a040),
            "Sibling transform leaked from earlier subtree");
    }
    app.close();
    return 0;
}
}

int main(int argc, char** argv) {
    return testing::run(argc, argv, {{"panel", panel}, {"image", image}, {"placeholder", placeholder}});
}
