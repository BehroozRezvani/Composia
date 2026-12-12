#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <psapi.h>
#include <chrono>
#include <climits>
#include <cwchar>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace composia;
using Clock = std::chrono::steady_clock;

namespace {
const char* driver(const GraphicsDevice& graphics) {
    wil::com_ptr<IDXGIAdapter> adapter;
    THROW_IF_FAILED(graphics.d3d_device().query<IDXGIDevice>()->GetAdapter(adapter.put()));
    DXGI_ADAPTER_DESC1 desc{};
    THROW_IF_FAILED(adapter.query<IDXGIAdapter1>()->GetDesc1(&desc));
    return desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ? "software" : "hardware";
}

// Compare destruction before the first commit, idle time, and ordinary live updates.
const char* transient(Application& app, int sample) {
    const auto step = (sample - 1) % 2200;
    if (step >= 2000 && step < 2100) { return "idle"; }
    ElementWindow window{app, L"Transient", 320, 100, std::make_shared<Element>()};
    window.show(SW_SHOWNOACTIVATE);
    UpdateWindow(window.hwnd());
    window.rethrow_callback_error();
    if (step < 2000) { return "deferred"; }
    app.commit();
    return "live";
}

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
    const bool warp = argc > 1 && std::wstring_view{argv[argc - 1]} == L"--warp";
    const auto args = argc - int(warp);
    if (args != 4 && args != 5) { return 2; }
    const auto number = [](const wchar_t* text) {
        wchar_t* end{};
        const auto value = std::wcstoll(text, &end, 10);
        return end != text && !*end && value >= 0 && value <= INT_MAX ? static_cast<int>(value) : -1;
    };
    const int count = number(argv[2]), interval = number(argv[3]);
    const bool bursts = args == 5 && std::wstring_view{argv[4]} == L"--transient";
    const int recoverEvery = args == 5 && !bursts ? number(argv[4]) : 100;
    if (count < 1 || interval < 1 || recoverEvery < 0) { return 2; }
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(argv[1]);
    output << (bursts ? "sample,elapsed_ms,generation,phase" : "windows,elapsed_ms,generation,edit_us")
           << ",handles,gdi,user,private_bytes,driver\n";
    Application app{warp};
    {
        Window host{app, L"Dispatcher", 100, 100};
        int completed{};
        const auto start = Clock::now();
        Timer tick{app, [&] {
            ++completed;
            const auto phase = bursts ? transient(app, completed) : nullptr;
            const auto elapsed = bursts ? 0 : edit(app, recoverEvery && completed % recoverEvery == 0);
            const auto process = GetCurrentProcess();
            DWORD handles{};
            PROCESS_MEMORY_COUNTERS_EX memory{};
            THROW_IF_WIN32_BOOL_FALSE(GetProcessHandleCount(process, &handles));
            THROW_IF_WIN32_BOOL_FALSE(GetProcessMemoryInfo(process,
                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
            output << completed << ',' << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()
                   << ',' << app.graphics().generation() << ',';
            if (bursts) { output << phase; }
            else { output << elapsed; }
            output << ',' << handles << ','
                   << GetGuiResources(process, GR_GDIOBJECTS) << ',' << GetGuiResources(process, GR_USEROBJECTS)
                   << ',' << memory.PrivateUsage << ',' << driver(app.graphics()) << std::endl;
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
