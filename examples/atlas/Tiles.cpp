#include "Tiles.hpp"
#include "Http.hpp"
#include <wincodec.h>
#include <wil/com.h>
#include <array>
#include <condition_variable>
#include <functional>
#include <thread>
#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <utility>

namespace atlas {
namespace {
using Clock = std::chrono::steady_clock;
using Image = std::shared_ptr<const Tiles::Bytes>;

Image decode(Tiles::Bytes bytes) {
    if (bytes.empty() || bytes.size() > 512 * 1024) { return {}; }
    if (bytes.size() == 256 * 256 * 4) { return std::make_shared<const Tiles::Bytes>(std::move(bytes)); }   // Pixels already.
    auto factory = wil::CoCreateInstance<IWICImagingFactory>(CLSID_WICImagingFactory);
    wil::com_ptr<IWICStream> stream;
    wil::com_ptr<IWICBitmapDecoder> decoder;
    wil::com_ptr<IWICBitmapFrameDecode> frame;
    wil::com_ptr<IWICBitmapSource> bitmap;
    UINT width{}, height{};
    if (FAILED(factory->CreateStream(stream.put())) ||
        FAILED(stream->InitializeFromMemory(bytes.data(), static_cast<DWORD>(bytes.size()))) ||
        FAILED(factory->CreateDecoder(GUID_ContainerFormatPng, nullptr, decoder.put())) ||
        FAILED(decoder->Initialize(stream.get(), WICDecodeMetadataCacheOnDemand)) ||
        FAILED(decoder->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&width, &height)) ||
        width != 256 || height != 256 ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.get(), bitmap.put()))) { return {}; }
    auto pixels = std::make_shared<Tiles::Bytes>(256 * 256 * 4);
    if (FAILED(bitmap->CopyPixels(nullptr, 256 * 4, 256 * 256 * 4, pixels->data()))) { return {}; }
    return pixels;
}
}

struct Tiles::State {
    struct Entry {
        Image image;
        bool visible{}, loading{}, tried{};
        std::uint64_t seen{};   // The last request that wanted it.
    };
    HWND owner{};
    std::shared_ptr<const Source> source;
    std::uint64_t map{};   // Counts the calls to use().
    std::mutex mutex;
    std::map<Tile, Entry> entries;
    std::vector<Tile> visible, pending, decoded;
    std::condition_variable work;
    std::array<std::jthread, 2> workers;
    Clock::time_point retry{};
    std::uint64_t requests{};

    void load(std::stop_token stop) {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) { return; }
        const auto apartment = wil::scope_exit([] { CoUninitialize(); });
        std::unique_lock lock{mutex};
        for (;;) {
            work.wait(lock, [&] { return !owner || !pending.empty(); });
            if (!owner) { return; }
            const auto key = pending.back();
            pending.pop_back();
            auto& wanted = entries.at(key);
            wanted.loading = wanted.tried = true;
            const auto from = source;
            const auto current = map;
            lock.unlock();
            Image image;
            bool wait{};
            try {
                auto result = (*from)(key);
                wait = result.wait;
                if (!stop.stop_requested()) { image = decode(std::move(result.bytes)); }
            } catch (...) { LOG_CAUGHT_EXCEPTION(); }   // Leave the local map visible.
            lock.lock();
            if (!owner) { return; }
            if (map != current) { continue; }
            if (wait) {
                pending.clear();
                retry = Clock::now() + std::chrono::minutes(5);
            }
            auto& entry = entries.at(key);
            entry.loading = false;
            if (!entry.visible) { entries.erase(key); }
            else if (image) {
                entry.image = std::move(image);
                if (decoded.empty()) { PostMessageW(owner, ready, 0, 0); }
                decoded.push_back(key);
            }
        }
    }
};

Tiles::Tiles(HWND owner, Source source) : state_(std::make_unique<State>()) {
    state_->owner = owner;
    state_->source = std::make_shared<const Source>(std::move(source));
}

void Tiles::use(Source source) {
    auto& s = *state_;
    std::lock_guard lock{s.mutex};
    s.source = std::make_shared<const Source>(std::move(source));
    ++s.map;
    s.entries.clear();
    s.visible.clear();
    s.pending.clear();
    s.decoded.clear();
    s.retry = {};
}

void Tiles::again() {
    std::lock_guard lock{state_->mutex};
    if (state_->retry == Clock::time_point{}) { state_->retry = Clock::now(); }   // Not during a pause.
}

Tiles::~Tiles() {
    stop();
    for (auto& worker : state_->workers) {
        if (worker.joinable()) { worker.join(); }
    }
}

void Tiles::stop() {
    // WinINet handles stay on the thread doing synchronous I/O. Detach the HWND
    // immediately and let any current read finish before the worker releases COM.
    std::lock_guard lock{state_->mutex};
    state_->owner = nullptr;
    state_->pending.clear();
    for (auto& worker : state_->workers) { worker.request_stop(); }
    state_->work.notify_all();
}

std::vector<Tile> Tiles::request(std::vector<Tile> visible) {
    auto& s = *state_;
    std::lock_guard lock{s.mutex};
    if (!s.owner) { return {}; }
    if (visible.size() > 512) { visible.resize(512); }
    auto decoded = std::exchange(s.decoded, {});
    if (s.retry != Clock::time_point{} && Clock::now() >= s.retry) {
        for (auto& [key, entry] : s.entries) {
            if (!entry.loading && !entry.image) { entry.tried = false; }
        }
        s.retry = {};
    } else if (visible == s.visible) { return decoded; }
    s.visible = std::move(visible);
    for (auto& [key, entry] : s.entries) { entry.visible = false; }
    s.pending.clear();
    for (auto key : s.visible) {
        auto& entry = s.entries[key];
        if (!entry.visible && !entry.tried && s.retry == Clock::time_point{}) { s.pending.push_back(key); }
        entry.visible = true;
        entry.seen = s.requests;
    }
    ++s.requests;
    // Never erase a worker's entry while it is outside the lock. Of the others, keep the latest pictures.
    std::erase_if(s.entries, [](const auto& pair) { return !pair.second.visible && !pair.second.loading && !pair.second.image; });
    std::vector<std::pair<std::uint64_t, Tile>> away;
    for (const auto& [key, entry] : s.entries) { if (!entry.visible && !entry.loading) { away.emplace_back(entry.seen, key); } }
    if (away.size() > kept) {
        std::ranges::nth_element(away, away.begin() + kept, std::greater{});
        for (auto old = away.begin() + kept; old != away.end(); ++old) { s.entries.erase(old->second); }
    }
    std::ranges::reverse(s.pending);
    for (std::size_t i = 0; i < std::min(s.workers.size(), s.pending.size()); ++i) {
        if (!s.workers[i].joinable()) { s.workers[i] = std::jthread{[&s](std::stop_token stop) { s.load(stop); }}; }
    }
    if (!s.pending.empty()) { s.work.notify_all(); }
    return decoded;
}

Tiles::Source Tiles::pictures() {
    return [address = service_address(L"COMPOSIA_ATLAS_TILE_URL", L"https://tile.openstreetmap.org/{z}/{x}/{y}.png")](Tile key) -> Result {
        thread_local const Http http;   // WinINet's handles stay on the thread that reads from them.
        auto answer = http.get(tile_address(address, key), 512 * 1024);
        const bool busy = answer.busy();
        return {std::move(answer.bytes), busy};
    };
}

Image Tiles::pixels(Tile key) const {
    std::lock_guard lock{state_->mutex};
    const auto it = state_->entries.find(key);
    return it != state_->entries.end() ? it->second.image : nullptr;
}
}
