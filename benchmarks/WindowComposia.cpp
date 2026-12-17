#include <composia/Application.hpp>
#include <composia/CompositionWindowTarget.hpp>
#include <composia/ScopedSurfaceDraw.hpp>
#include "Display.hpp"

struct WindowComposia {
    composia::Application app;
    composia::CompositionWindowTarget target;
    explicit WindowComposia(HWND hwnd) : target(app.compositor(), app.graphics(), hwnd) {
        target.resize({bench::width, bench::height}, 96);
    }
    void present(int frame) {
        composia::ScopedSurfaceDraw draw{target.surface(), app.graphics(), 96};
        bench::window_rectangles(draw.context().get(), frame, [&](int i) { return draw.solid_brush(bench::palette[i]); });
        draw.finish();
        app.commit();
    }
};
int wmain() { return bench::display<WindowComposia>(WS_EX_NOREDIRECTIONBITMAP); }
