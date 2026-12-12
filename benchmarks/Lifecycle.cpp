#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <psapi.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace composia;
using Clock = std::chrono::steady_clock;

namespace {
// The clock stops after a paint of the new text and a composition commit. Windows
// may present the frame later. The caller runs us on a private desktop.
double edit(Application& app, bool recover) {
    bool painted{};
    auto field = std::make_shared<TextBox>(TextBox::Options{.name = L"Query"}, L"",
        [&](ScopedSurfaceDraw& draw, TextBox& box) {
            box.draw_text(draw);
            painted = box.text() == L"x";
        });
    ElementWindow window{app, L"Lifecycle", 320, 100, field};
    window.show(SW_SHOWNOACTIVATE);
    UpdateWindow(window.hwnd());
    if (!window.focus_element(*field)) { throw std::runtime_error("Focus failed"); }
    if (recover) {
        const auto generation = app.graphics().generation();
        app.render([once = true]() mutable {
            if (std::exchange(once, false)) { throw winrt::hresult_error(DXGI_ERROR_DEVICE_REMOVED); }
        });
        if (app.graphics().generation() != generation + 1) { throw std::runtime_error("Recovery failed"); }
    }
    const auto start = Clock::now();
    app.update(window, [&] { SendMessageW(window.hwnd(), WM_CHAR, L'x', 1); });
    const auto elapsed = Clock::now() - start;
    window.rethrow_callback_error();
    if (!painted) { throw std::runtime_error("Edited text was not painted"); }
    return std::chrono::duration<double, std::micro>(elapsed).count();
}
}

int wmain(int argc, wchar_t** argv) try {
    if (argc != 4 && !(argc == 5 && std::wstring_view{argv[4]} == L"--warp")) { return 2; }
    const int count = std::stoi(argv[2]), interval = std::stoi(argv[3]);
    if (count < 1 || interval < 1) { return 2; }
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(argv[1]);
    output << "windows,elapsed_ms,generation,edit_us,handles,gdi,user,private_bytes\n";
    Application app{argc == 5};
    {
        Window host{app, L"Dispatcher", 100, 100};
        int completed{};
        const auto start = Clock::now();
        Timer tick{app, [&] {
            const auto elapsed = edit(app, ++completed % 100 == 0);
            const auto process = GetCurrentProcess();
            DWORD handles{};
            PROCESS_MEMORY_COUNTERS_EX memory{};
            THROW_IF_WIN32_BOOL_FALSE(GetProcessHandleCount(process, &handles));
            THROW_IF_WIN32_BOOL_FALSE(GetProcessMemoryInfo(process,
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
            output << completed << ',' << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()
                   << ',' << app.graphics().generation() << ',' << elapsed << ',' << handles << ','
                   << GetGuiResources(process, GR_GDIOBJECTS) << ',' << GetGuiResources(process, GR_USEROBJECTS)
                   << ',' << memory.PrivateUsage << std::endl;
            if (completed == count) { tick.stop(); PostQuitMessage(0); }
        }};
        tick.start(std::chrono::milliseconds{interval}, true);
        if (app.run() || completed != count) { throw std::runtime_error("Incomplete run"); }
    }
    app.close();
    return 0;
} catch (const std::exception& error) {
    if (argc > 1) { std::ofstream{argv[1], std::ios::app} << "# " << error.what() << '\n'; }
    std::cerr << error.what() << '\n';
    return 1;
}
