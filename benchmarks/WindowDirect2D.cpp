#include "Display.hpp"
#include <d2d1.h>
#include <wil/com.h>

struct WindowDirect2D {
    wil::com_ptr<ID2D1HwndRenderTarget> target;
    std::array<wil::com_ptr<ID2D1SolidColorBrush>, 3> brushes;
    explicit WindowDirect2D(HWND hwnd) {
        wil::com_ptr<ID2D1Factory> factory;
        THROW_IF_FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()));
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE, {}, 96, 96);
        THROW_IF_FAILED(factory->CreateHwndRenderTarget(properties,
            D2D1::HwndRenderTargetProperties(hwnd, {bench::width, bench::height}), target.put()));
        for (size_t i = 0; i < brushes.size(); ++i) {
            THROW_IF_FAILED(target->CreateSolidColorBrush(D2D1::ColorF(bench::palette[i]), brushes[i].put()));
        }
    }
    void present(int frame) {
        target->BeginDraw();
        bench::window_rectangles(target.get(), frame, [&](int i) { return brushes[i].get(); });
        THROW_IF_FAILED(target->EndDraw());
    }
};
int wmain() { return bench::display<WindowDirect2D>(); }
