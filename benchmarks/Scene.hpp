#pragma once
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace bench {
constexpr int width = 640, height = 360;
constexpr unsigned palette[]{0x1a2430, 0x698ba6, 0xe8a752};

// A full repaint and 96 cells. The checked pixel (8,8) changes color on every frame.
template<class Fill>
void scene(int frame, Fill fill) {
    fill(RECT{0, 0, width, height}, 0);
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < 12; ++col) {
            const int x = 6 + col * 53, y = 6 + row * 44;
            fill(RECT{x, y, x + 46, y + 37}, 1 + ((row + col + frame) & 1));
        }
    }
}

inline long long tick() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

inline size_t private_bytes(HANDLE process = GetCurrentProcess()) {
    PROCESS_MEMORY_COUNTERS_EX memory{};
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        throw std::runtime_error("GetProcessMemoryInfo failed");
    }
    return memory.PrivateUsage;
}

inline void check(unsigned pixel, int frame) {
    if (pixel != palette[1 + (frame & 1)]) { throw std::runtime_error("Unexpected frame pixel"); }
}

struct Timing {
    double median, p95;
};
template<size_t N>
Timing timing(std::array<double, N>& times) {
    std::sort(times.begin(), times.end());
    return {(times[(N - 1) / 2] + times[N / 2]) / 2, times[(95 * N - 1) / 100]};
}

inline int report(const wchar_t* path, double first, Timing frames, const std::array<size_t, 5>& memory) {
    FILE* out{};
    if (_wfopen_s(&out, path, L"w")) { return 1; }
    const int count = std::fprintf(out, "%.4f,%.4f,%.4f,%zu,%zu,%zu,%zu,%zu\n",
        first, frames.median, frames.p95, memory[0], memory[1], memory[2], memory[3], memory[4]);
    return std::fclose(out) || count <= 0;
}

// Keep the end of each batch observable. An odd length changes the expected
// pixel between batches. The wait is timed, the staging copy and read are not.
template<class Renderer>
int throughput(Renderer& renderer, const wchar_t* path) {
    constexpr int batch = 15, batchesPerBlock = 8, blocks = 4;
    std::array<double, batchesPerBlock * blocks> times{};
    std::array<size_t, blocks + 1> memory{};
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    int frame{};
    double total{};
    for (int block = 0; block <= blocks; ++block) {
        for (int i = 0; i < batchesPerBlock; ++i) {
            const auto start = tick();
            for (int j = 0; j < batch; ++j) { renderer.draw(frame++); }
            renderer.wait();
            const auto ticks = tick() - start;
            check(renderer.read(), frame - 1);
            if (block) {
                const double ms = ticks * 1000.0 / frequency.QuadPart;
                total += ms;
                times[(block - 1) * batchesPerBlock + i] = ms / batch;
            }
        }
        memory[block] = private_bytes();
    }
    return report(path, times.size() * batch * 1000.0 / total, timing(times), memory);
}

template<class Renderer>
int run(int argc, wchar_t** argv) try {
    const bool batched = argc == 3 && std::wstring_view{argv[2]} == L"--throughput";
    if (argc != 2 && !batched) { return 2; }
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) { return 1; }
    Renderer renderer;
    if (batched) { return throughput(renderer, argv[1]); }
    auto paint = [&](int i) {
        renderer.draw(i);
        check(renderer.read(), i);
    };
    paint(0);
    FILETIME first{};
    GetSystemTimePreciseAsFileTime(&first);
    auto stamp = [](FILETIME t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    const auto startup = (stamp(first) - stamp(creation)) / 10000.0;
    for (int i = 1; i <= 12; ++i) { paint(i); }
    const auto memory = private_bytes();
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    std::array<double, 120> times{};
    for (size_t i = 0; i < times.size(); ++i) {
        const auto start = tick();
        paint(static_cast<int>(i + 13));
        times[i] = (tick() - start) * 1000.0 / frequency.QuadPart;
    }
    const auto frames = timing(times);
    FILE* out{};
    if (_wfopen_s(&out, argv[1], L"w")) { return 1; }
    const int count = std::fprintf(out, "%.4f,%zu,%.4f,%.4f\n", startup, memory,
        frames.median, frames.p95);
    return std::fclose(out) || count <= 0;
} catch (const std::exception& ex) {
    std::fprintf(stderr, "%s\n", ex.what());
    return 1;
}
}
