#include <composia/ElementWindow.hpp>
#include <composia/ElementAccessibility.hpp>
#include <composia/TextBox.hpp>
#include <psapi.h>
#include <chrono>
#include <climits>
#include <cwchar>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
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

struct Editor {
    std::wstring expected;
    bool painted{};
    std::shared_ptr<TextBox> field = std::make_shared<TextBox>(TextBox::Options{.name = L"Query"}, L"",
        [this](ScopedSurfaceDraw& draw, TextBox& box) {
            box.draw_text(draw);
            painted = box.text() == expected;
        });
    ElementWindow window;
    wil::com_ptr<ITextProvider> reader;

    explicit Editor(Application& app) : window(app, L"Lifecycle", 320, 100, field) {
        window.show(SW_SHOWNOACTIVATE);
        UpdateWindow(window.hwnd());
        if (!window.focus_element(*field)) { throw std::runtime_error("Focus failed"); }
    }

    void prepare_typing() {
        SendMessageW(window.hwnd(), WM_GETOBJECT, 0, UiaRootObjectId);
        auto peer = automation_peer(*field);
        THROW_HR_IF_NULL(E_FAIL, peer);
        wil::com_ptr<IUnknown> pattern;
        THROW_IF_FAILED(peer->GetPatternProvider(UIA_TextPatternId, pattern.put()));
        THROW_HR_IF_NULL(E_NOINTERFACE, pattern);
        reader = pattern.query<ITextProvider>();
    }

    double edit(bool recover) {
        auto& app = window.application();
        if (recover) {
            const auto generation = app.graphics().generation();
            app.render([once = true]() mutable {
                if (std::exchange(once, false)) { throw winrt::hresult_error(DXGI_ERROR_DEVICE_REMOVED); }
            });
            if (app.graphics().generation() != generation + 1) { throw std::runtime_error("Recovery failed"); }
        }
        if (expected.size() == 64) {
            field->set_text(L""); // Also clears undo history.
            expected.clear();
        }
        expected.push_back(L'x');
        painted = false;
        // Stop after paint and commit. Windows may present the frame later.
        const auto start = Clock::now();
        app.update(window, [&] { SendMessageW(window.hwnd(), WM_CHAR, L'x', 1); });
        const auto elapsed = Clock::now() - start;
        window.rethrow_callback_error();
        if (!painted) { throw std::runtime_error("Edited text was not painted"); }
        if (reader && expected.size() == 64) {
            wil::com_ptr<ITextRangeProvider> range;
            THROW_IF_FAILED(reader->get_DocumentRange(range.put()));
            wil::unique_bstr text;
            THROW_IF_FAILED(range->GetText(-1, text.put()));
            if (!text || expected != text.get()) { throw std::runtime_error("Reader text differs from paint"); }
        }
        return std::chrono::duration<double, std::micro>(elapsed).count();
    }
};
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
    const bool typing = args == 5 && std::wstring_view{argv[4]} == L"--typing";
    const int recoverEvery = args == 5 && !bursts && !typing ? number(argv[4]) : 100;
    if (count < 1 || interval < 1 || recoverEvery < 0) { return 2; }
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(argv[1]);
    if (bursts) { output << "sample,elapsed_ms,generation,phase"; }
    else { output << (typing ? "edits" : "windows") << ",elapsed_ms,generation,edit_us"; }
    output << ",handles,gdi,user,private_bytes,driver";
    if (typing) { output << ",heap_allocated,heap_committed"; }
    output << '\n';
    Application app{warp};
    {
        Window host{app, L"Dispatcher", 100, 100};
        std::optional<Editor> editor;
        if (typing) { editor.emplace(app).prepare_typing(); }
        int completed{};
        const auto start = Clock::now();
        Timer tick{app, [&] {
            ++completed;
            const auto phase = bursts ? transient(app, completed) : nullptr;
            double elapsed{};
            if (editor) { elapsed = editor->edit(false); }
            else if (!bursts) { elapsed = Editor{app}.edit(recoverEvery && completed % recoverEvery == 0); }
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
                   << ',' << memory.PrivateUsage << ',' << driver(app.graphics());
            if (typing) {
                HEAP_SUMMARY usage{};
                usage.cb = sizeof(usage);
                THROW_IF_WIN32_BOOL_FALSE(HeapSummary(GetProcessHeap(), 0, &usage));
                output << ',' << usage.cbAllocated << ',' << usage.cbCommitted;
            }
            output << std::endl;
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
