#include "Display.hpp"
#include "Gpu.hpp"
#include <dxgi1_2.h>

namespace {
// Observe the composited desktop from a separate process. The renderer's
// memory figures exclude this device and the desktop duplication buffers.
struct Desktop {
    wil::com_ptr<ID3D11Device> device;
    wil::com_ptr<ID3D11DeviceContext> context;
    wil::com_ptr<IDXGIOutputDuplication> desktop;
    wil::com_ptr<ID3D11Texture2D> staging;
    RECT bounds{};
    Desktop() {
        wil::com_ptr<IDXGIFactory1> factory;
        THROW_IF_FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put())));
        wil::com_ptr<IDXGIAdapter1> adapter;
        THROW_IF_FAILED(factory->EnumAdapters1(0, adapter.put()));
        wil::com_ptr<IDXGIOutput> output;
        THROW_IF_FAILED(adapter->EnumOutputs(0, output.put()));
        DXGI_OUTPUT_DESC desc{};
        THROW_IF_FAILED(output->GetDesc(&desc));
        bounds = desc.DesktopCoordinates;
        if (!desc.AttachedToDesktop || bounds.left || bounds.top || desc.Rotation != DXGI_MODE_ROTATION_IDENTITY) {
            throw std::runtime_error("An unrotated primary display is required");
        }
        THROW_IF_FAILED(D3D11CreateDevice(adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
        THROW_IF_FAILED(output.query<IDXGIOutput1>()->DuplicateOutput(device.get(), desktop.put()));
        staging = bench::texture(device.get(), 1, 1, true);
    }

    long long presented(HWND hwnd, POINT pixel, int frame, long long start) {
        const auto end = GetTickCount64() + 5000;
        do {
            if (!IsWindow(hwnd)) { throw std::runtime_error("Benchmark window closed during measurement"); }
            DXGI_OUTDUPL_FRAME_INFO info{};
            wil::com_ptr<IDXGIResource> resource;
            const auto hr = desktop->AcquireNextFrame(100, &info, resource.put());
            if (hr == DXGI_ERROR_WAIT_TIMEOUT) { continue; }
            THROW_IF_FAILED(hr);
            const auto release = wil::scope_exit([&] { LOG_IF_FAILED(desktop->ReleaseFrame()); });
            if (info.LastPresentTime.QuadPart < start || WindowFromPoint(pixel) != hwnd) { continue; }
            const auto value = bench::read(context.get(), staging.get(), resource.query<ID3D11Texture2D>().get(),
                pixel.x, pixel.y);
            if (value == bench::palette[bench::ink(frame)]) { return info.LastPresentTime.QuadPart; }
        } while (GetTickCount64() < end);
        std::fprintf(stderr, "Frame %d at (%ld, %ld) was not observed.\n", frame, pixel.x, pixel.y);
        throw std::runtime_error("Check desktop access, occlusion and display colors.");
    }
};

HWND find_window(const PROCESS_INFORMATION& child) {
    const auto title = bench::title(child.dwProcessId);
    const auto end = GetTickCount64() + 10000;
    do {
        const auto hwnd = FindWindowW(L"ComposiaPresentation", title.c_str());
        DWORD pid{};
        if (hwnd && GetWindowThreadProcessId(hwnd, &pid) && pid == child.dwProcessId && IsWindowVisible(hwnd)) {
            return hwnd;
        }
    } while (WaitForSingleObject(child.hProcess, 5) == WAIT_TIMEOUT && GetTickCount64() < end);
    throw std::runtime_error("Benchmark window did not open");
}
}

int wmain(int argc, wchar_t** argv) try {
    if (argc != 3) { return 2; }
    Desktop desktop;
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const auto ms = 1000.0 / frequency.QuadPart;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    wil::unique_process_information child;
    const auto launch = bench::tick();
    THROW_IF_WIN32_BOOL_FALSE(CreateProcessW(argv[1], nullptr, nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &startup, &child));
    HWND hwnd{};
    auto cleanup = wil::scope_exit([&] {
        if (WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0) { return; }
        DWORD pid{};
        if (hwnd && GetWindowThreadProcessId(hwnd, &pid) && pid == child.dwProcessId) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        if (WaitForSingleObject(child.hProcess, 1000) == WAIT_TIMEOUT) {
            TerminateProcess(child.hProcess, 1);
            WaitForSingleObject(child.hProcess, 5000);
        }
    });
    hwnd = find_window(child);
    POINT pixel{bench::marker.left + 4, bench::marker.top + 4};
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(hwnd, &pixel));
    if (!PtInRect(&desktop.bounds, pixel)) {
        throw std::runtime_error("Marker outside the primary display");
    }
    const auto first = (desktop.presented(hwnd, pixel, 0, launch) - launch) * ms;
    std::array<double, 120> times{};
    std::array<size_t, 5> memory{};
    for (int frame = 1; frame <= 150; ++frame) {
        const auto start = bench::tick();
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(hwnd, bench::redraw, frame, 0));
        const auto elapsed = (desktop.presented(hwnd, pixel, frame, start) - start) * ms;
        if (frame > 30) { times[frame - 31] = elapsed; }
        if (frame % 30 == 0) { memory[frame / 30 - 1] = bench::private_bytes(child.hProcess); }
    }
    THROW_IF_WIN32_BOOL_FALSE(PostMessageW(hwnd, WM_CLOSE, 0, 0));
    DWORD code{};
    if (WaitForSingleObject(child.hProcess, 5000) != WAIT_OBJECT_0 || !GetExitCodeProcess(child.hProcess, &code) || code) {
        throw std::runtime_error("Benchmark window did not exit cleanly");
    }
    cleanup.release();
    return bench::report(argv[2], first, bench::timing(times), memory);
} catch (const std::exception& ex) {
    std::fprintf(stderr, "%s\n", ex.what());
    return 1;
}
