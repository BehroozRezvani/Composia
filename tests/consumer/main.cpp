// UI-only application, shared by the source, installed SDK and release overlay tests.
#include <composia/Accessible.hpp>
#include <composia/AnimationHelpers.hpp>
#include <composia/Appearance.hpp>
#include <composia/Application.hpp>
#include <composia/Button.hpp>
#include <composia/Composition.hpp>
#include <composia/CompositionWindowTarget.hpp>
#include <composia/Element.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/GraphicsDevice.hpp>
#include <composia/Layout.hpp>
#include <composia/Log.hpp>
#include <composia/Native.hpp>
#include <composia/NativeControl.hpp>
#include <composia/Platform.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/ScreenCapture.hpp>
#include <composia/Signal.hpp>
#include <composia/SwapChainSurface.hpp>
#include <composia/TextLayout.hpp>
#include <composia/TextBox.hpp>
#include <composia/TextureSurface.hpp>
#include <composia/Version.hpp>
#include <composia/VirtualSurface.hpp>
#include <composia/Window.hpp>
#include <string_view>

static_assert(std::string_view{COMPOSIA_VERSION_STRING} == COMPOSIA_PACKAGE_VERSION, "The headers do not match the package version");
static_assert(COMPOSIA_VERSION == COMPOSIA_VERSION_MAJOR * 10000 + COMPOSIA_VERSION_MINOR * 100 + COMPOSIA_VERSION_PATCH);

// Build the same 0.3 caller against both the release overlay and the development SDK.
using Pointer = composia::PointerEvent;
constexpr Pointer click{Pointer::Kind::down, {1, 1}, Pointer::Button::left, 0, composia::layout::Axis::vertical, MK_SHIFT, true};
static_assert(click.modifiers == MK_SHIFT && click.doubleClick);
#if COMPOSIA_VERSION >= 400
static_assert(click.wheelLines == 3 && !click.wheelPages);
#endif

class ClickWindow final : public composia::Window {
public:
    explicit ClickWindow(composia::Application& app)
        : Window(app, L"Clicks", 100, 40, nullptr, WS_EX_TOOLWINDOW, true) {}
};

int main(int argc, char**) {
    composia::ElementTree tree{std::make_shared<composia::Element>()};
    tree.set_viewport({20, 10});
    if (!tree.hit_test({1, 1})) { return 3; }
    // The package's manifest is embedded as the application manifest.
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(24));
    if (!resource) { return 2; }
    const auto xml = static_cast<const char*>(LockResource(LoadResource(nullptr, resource)));
    if (!xml || !std::string_view{xml, SizeofResource(nullptr, resource)}.contains("PerMonitorV2")) { return 2; }
    // Keep a runtime-dependent call so Release also checks transitive static linking.
    if (argc > 1) {
        composia::Application app{true};
        (void)composia::TextureSurface::supported(app.compositor(), app.graphics().d3d_device().get());
        (void)composia::ScreenCapture::supported();
        {
            composia::VirtualSurface document{app.graphics(), {1000000, 1000000}};
            document.update({0, 0, 100, 100}, [](auto& draw, const RECT&) { draw.context()->Clear(D2D1::ColorF(0)); });
            composia::Window window{app, L"Consumer", 320, 240, composia::Window::Content::composition};
            ClickWindow clicks{app};
            composia::ElementWindow elements{app, L"Retained", 300, 180, std::make_shared<composia::Element>()};
            elements.elements().root().set_accessibility({.name=L"Message", .controlType=UIA_GroupControlTypeId});
            elements.elements().root().add(std::make_shared<composia::TextBox>(
                composia::TextBox::Options{.name = L"Subject"}, L"Draft"));
            composia::CompositionWindowTarget target{window, composia::CompositionWindowTarget::Hosting::shared};
            target.root().Children().InsertAtTop(composia::animations::sprite(app.compositor(), {10, 10}, {255, 0, 0, 0}));
            composia::Button button{window, L"Action"};
            // The painter in docs/guide.md.
            composia::Button save{window, L"Save", [](composia::ScopedSurfaceDraw& draw, composia::numerics::float2,
                                                     const composia::Button::State& state) {
                draw.context()->Clear(D2D1::ColorF(state.pressed ? 0x005A9E : 0x0078D4));
                draw.context()->DrawTextLayout({0, 0}, state.label.layout().get(), draw.solid_brush(0xFFFFFF));
            }};
            window.set_dark_title_bar(app.appearance().dark);
            auto appearance = app.on_appearance_changed([](const composia::Appearance&) {});
            button.set_bounds({10, 10, 160, 44});
            composia::NativeControl search{window, L"EDIT", WS_VISIBLE, {}, 0, composia::NativeControl::Painting::buffered_edit};
            app.update(window, [&] { search.set_bounds({10, 60, 200, 24}); });
            composia::NativeControl check{window, L"BUTTON", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, L"Option"};
            check.set_colors(RGB(255, 255, 255), RGB(0, 0, 0));
            composia::Window panel{app, L"Panel", 100, 40, window.hwnd()};
            composia::Accessible accessible{panel, {.name = L"Panel"}};
            composia::TextLayout text{app.graphics().text_factory().get(), L"Text", 12};
            (void)text.metrics();
            composia::SwapChainSurface frame{app, {16, 16}};
            composia::set_log_handler(nullptr);
        }
        app.close();
    }
    return 0;
}
