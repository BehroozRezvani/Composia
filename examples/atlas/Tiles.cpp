#include "Tiles.hpp"
#include <wininet.h>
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
#include <optional>
#include <string>
#include <utility>

namespace atlas {
namespace {
using Clock = std::chrono::steady_clock;
using Image = std::shared_ptr<const Tiles::Bytes>;

std::wstring endpoint() {
    wchar_t value[2048]{};
    const auto n = GetEnvironmentVariableW(L"COMPOSIA_ATLAS_TILE_URL", value, ARRAYSIZE(value));
    if (!n) { return L"https://tile.openstreetmap.org/{z}/{x}/{y}.png"; }
    if (n >= ARRAYSIZE(value)) { return {}; }
    const std::wstring_view url{value, n};
    if (url.starts_with(L"https://")) { return value; }
    // A local tile server can run without a certificate. Remote providers must use HTTPS.
    constexpr std::wstring_view local = L"http://127.0.0.1:";
    if (url.starts_with(local)) {
        const auto path = url.find_first_not_of(L"0123456789", local.size());
        if (path != url.npos && path > local.size() && url[path] == L'/') { return value; }
    }
    return {};
}

struct Http {
    std::wstring pattern = endpoint();
    wil::unique_hinternet session{InternetOpenW(L"ComposiaAtlas/1.0 (+https://github.com/BehroozRezvani/Composia)",
        INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0)};

    Http() {
        if (!session) { return; }
        DWORD retries = 1;
        InternetSetOptionW(session.get(), INTERNET_OPTION_CONNECT_RETRIES, &retries, sizeof(retries));
        DWORD timeout = 3000;
        for (DWORD option : {INTERNET_OPTION_CONNECT_TIMEOUT, INTERNET_OPTION_SEND_TIMEOUT, INTERNET_OPTION_RECEIVE_TIMEOUT}) {
            InternetSetOptionW(session.get(), option, &timeout, sizeof(timeout));
        }
    }

    Tiles::Bytes get(Tile key, bool& throttled, std::stop_token stop) const {
        if (!session) { return {}; }
        auto url = pattern;
        for (const auto& [token, number] : {std::pair{L"{z}", key.z}, {L"{x}", key.x}, {L"{y}", key.y}}) {
            const auto at = url.find(token);
            if (at == std::wstring::npos) { return {}; }
            url.replace(at, 3, std::to_wstring(number));
        }
        // Let the system HTTP cache handle freshness and revalidation. Reading
        // through EOF is required for WinINet to commit a response to the cache.
        constexpr DWORD flags = INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES |
            INTERNET_FLAG_NO_AUTH | INTERNET_FLAG_NO_AUTO_REDIRECT;
        wil::unique_hinternet response{InternetOpenUrlW(session.get(), url.c_str(), nullptr, 0, flags, 0)};
        DWORD code{}, size = sizeof(code);
        if (!response || !HttpQueryInfoW(response.get(), HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
                                          &code, &size, nullptr) || code != HTTP_STATUS_OK) {
            throttled = code == 429 || code == 503 || code == 403;
            return {};
        }
        Tiles::Bytes bytes;
        unsigned char chunk[8192];
        DWORD n{};
        while (!stop.stop_requested() && InternetReadFile(response.get(), chunk, sizeof(chunk), &n)) {
            if (!n) { return bytes; }
            if (bytes.size() + n > 512 * 1024) { break; }
            bytes.insert(bytes.end(), chunk, chunk + n);
        }
        return {};
    }
};

Image decode(Tiles::Bytes bytes) {
    if (bytes.empty() || bytes.size() > 512 * 1024) { return {}; }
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
    Source source;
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
        std::optional<Http> http;
        std::unique_lock lock{mutex};
        for (;;) {
            work.wait(lock, [&] { return !owner || !pending.empty(); });
            if (!owner) { return; }
            const auto key = pending.back();
            pending.pop_back();
            auto& entry = entries.at(key);
            entry.loading = entry.tried = true;
            lock.unlock();
            Image image;
            bool throttled{};
            try {
                if (!source && !http) { http.emplace(); }
                auto bytes = source ? source(key) : http->get(key, throttled, stop);
                if (!stop.stop_requested()) { image = decode(std::move(bytes)); }
            } catch (...) { /* Leave the local map visible. */ }
            lock.lock();
            if (!owner) { return; }
            if (throttled) {
                pending.clear();
                retry = Clock::now() + std::chrono::minutes(5);
            }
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
    state_->source = std::move(source);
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

Image Tiles::pixels(Tile key) const {
    std::lock_guard lock{state_->mutex};
    const auto it = state_->entries.find(key);
    return it != state_->entries.end() ? it->second.image : nullptr;
}
}
