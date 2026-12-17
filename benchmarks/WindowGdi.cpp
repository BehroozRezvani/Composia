#include "Display.hpp"
#include "Gdi.hpp"

struct WindowGdi {
    HWND hwnd;
    Gdi image{};
    void present(int frame) {
        image.draw(0);
        THROW_IF_WIN32_BOOL_FALSE(FillRect(image.dc.get(), &bench::marker, image.brushes[bench::ink(frame)].get()));
        auto dc = wil::GetDC(hwnd);
        THROW_LAST_ERROR_IF(!dc);
        THROW_IF_WIN32_BOOL_FALSE(BitBlt(dc.get(), 0, 0, bench::width, bench::height, image.dc.get(), 0, 0, SRCCOPY));
        image.wait();
    }
};
int wmain() { return bench::display<WindowGdi>(); }
