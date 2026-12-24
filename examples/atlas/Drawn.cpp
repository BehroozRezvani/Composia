#include "Drawn.hpp"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace atlas {

Http::Answer ShapeServer::get(Tile key) const {
    thread_local const Http http;
    std::wstring pattern;
    {
        // The description names the newest edition of the map. Asking once a run is enough.
        const std::scoped_lock lock{mutex_};
        if (pattern_.empty()) {
            const auto address = service_address(L"COMPOSIA_ATLAS_SHAPE_URL", L"https://tiles.openfreemap.org/planet");
            if (address.find(L"{z}") != address.npos) { pattern_ = address; }
            else {
                const auto answer = http.get(address, 1 << 20);
                if (answer.busy()) { return {{}, answer.status}; }
                winrt::Windows::Data::Json::JsonObject about{nullptr};
                const std::string_view text{reinterpret_cast<const char*>(answer.bytes.data()), answer.bytes.size()};
                if (winrt::Windows::Data::Json::JsonObject::TryParse(winrt::to_hstring(text), about) && about.HasKey(L"tiles")) {
                    const auto tiles = about.GetNamedArray(L"tiles");
                    if (tiles.Size() && tiles.GetStringAt(0).starts_with(L"https://")) { pattern_ = tiles.GetStringAt(0); }
                }
            }
        }
        pattern = pattern_;
    }
    return pattern.empty() ? Http::Answer{} : http.get(tile_address(std::move(pattern), key), 16 << 20);
}

std::string user_language() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
    if (!GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SISO639LANGNAME, name, ARRAYSIZE(name))) { return "en"; }
    return winrt::to_string(name);
}

Drawn::Drawn(Stored stored, Fetch online, std::function<void(Tile, const Shapes&)> seen)
    : stored_(std::move(stored)), online_(std::move(online)), seen_(std::move(seen)), language_(user_language()) {}

std::shared_ptr<Drawn::Sheet> Drawn::sheet(Tile key, bool online) {
    std::promise<std::shared_ptr<Sheet>> made;
    std::unique_lock lock{mutex_};
    if (const auto slot = sheets_.find(key); slot != sheets_.end()) {
        slot->second.used = ++uses_;
        const auto sheet = slot->second.sheet;
        lock.unlock();
        return sheet.get();   // Another worker may still be loading it.
    }
    const auto now = std::chrono::steady_clock::now();
    if (now < quiet_) { online = false; }
    if (const auto failed = failed_.find(key); failed != failed_.end() && now - failed->second < std::chrono::seconds{10}) { online = false; }
    sheets_[key] = {made.get_future().share(), ++uses_};
    lock.unlock();

    std::shared_ptr<Sheet> sheet;
    bool busy{}, asked{};
    try {
        auto bytes = stored_ ? stored_(key) : std::vector<unsigned char>{};
        if (bytes.empty() && online && online_) {
            asked = true;
            auto answer = online_(key);
            busy = answer.busy();
            bytes = std::move(answer.bytes);
        }
        if (!bytes.empty()) {
            sheet = std::make_shared<Sheet>();
            sheet->tile = key;
            sheet->shapes = read_shapes(bytes, language_);
        }
    } catch (...) { LOG_CAUGHT_EXCEPTION(); }
    made.set_value(sheet);
    if (sheet && asked && seen_) { seen_(key, sheet->shapes); }

    lock.lock();
    if (!sheet) {
        sheets_.erase(key);   // It may be there the next time.
        if (online && online_) { failed_[key] = now; }
        if (failed_.size() > 1000) { failed_.clear(); }
        if (busy) { quiet_ = now + std::chrono::minutes{5}; }
        return sheet;
    }
    while (sheets_.size() > kept) {
        auto oldest = sheets_.end();
        for (auto slot = sheets_.begin(); slot != sheets_.end(); ++slot) {
            const bool ready = slot->second.sheet.wait_for(std::chrono::seconds{0}) == std::future_status::ready;
            if (ready && (oldest == sheets_.end() || slot->second.used < oldest->second.used)) { oldest = slot; }
        }
        if (oldest == sheets_.end()) { break; }
        sheets_.erase(oldest);
    }
    return sheet;
}

std::vector<unsigned char> Drawn::picture(Tile key, bool dark, bool online) {
    auto from = Cartography::source(key);
    auto found = sheet(from, online);
    while (!found && from.z > 0 && key.z - from.z < 6) {
        from = {from.z - 1, from.x >> 1, from.y >> 1};
        found = sheet(from, false);
    }
    if (!found) { return {}; }
    std::call_once(made_, [&] { maps_ = std::make_unique<Cartography>(); });
    std::shared_ptr<const std::vector<Cartography::Name>> names;
    {
        const std::scoped_lock lock{found->mutex};
        auto& placed = found->names[key.z];
        if (!placed) { placed = std::make_shared<const std::vector<Cartography::Name>>(maps_->place(found->shapes, from, key.z)); }
        names = placed;
    }
    return maps_->draw(found->shapes, *names, from, key, dark);
}
}
