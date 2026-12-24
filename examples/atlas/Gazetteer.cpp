#include "Gazetteer.hpp"
#include <algorithm>

namespace atlas {
namespace {
std::span<const unsigned char> resource(int id) {
    const auto found = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto loaded = found ? LoadResource(nullptr, found) : nullptr;
    return loaded ? std::span{static_cast<const unsigned char*>(LockResource(loaded)), SizeofResource(nullptr, found)} : std::span<const unsigned char>{};
}

// "GB England" reads "England, United Kingdom", in the language of Windows. A region named after
// the town itself says nothing new.
std::wstring region_text(const Names::Entry& entry) {
    if (entry.region.size() < 2) { return {}; }
    std::wstring code{entry.region.begin(), entry.region.begin() + 2};
    wchar_t country[128]{};
    GetGeoInfoEx(code.data(), GEO_FRIENDLYNAME, country, ARRAYSIZE(country));
    std::wstring state;
    if (entry.region.size() > 3) {
        state.resize(entry.region.size());
        state.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, entry.region.data() + 3, static_cast<int>(entry.region.size() - 3), state.data(), static_cast<int>(state.size()))));
    }
    if (state.empty() || state == entry.name || state == country) { return country; }
    return *country ? state + L", " + country : state;
}
}

void Gazetteer::open(std::function<void()> ready) {
    if (worker_.joinable()) { return; }
    worker_ = std::jthread{[this, ready = std::move(ready)] {
        auto towns = Names::read(resource(2));
        { const std::scoped_lock lock{mutex_}; towns_ = std::move(towns); }
        ready();
    }};
}

std::shared_ptr<const Names> Gazetteer::towns() const { const std::scoped_lock lock{mutex_}; return towns_; }

std::vector<Found> Gazetteer::search(std::wstring_view query, Point from, std::size_t most) const {
    std::vector<Found> result;
    const auto names = towns();
    const auto wanted = fold(query);
    if (!names || !searchable(wanted)) { return result; }
    for (const auto& hit : names->search(wanted, from, most)) {
        const auto entry = (*names)[hit.entry];
        result.push_back({entry.name, region_text(entry), {entry.longitude + 180, northing(entry.latitude)}, true, hit.score});
    }
    return result;
}
}
