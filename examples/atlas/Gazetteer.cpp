#include "Gazetteer.hpp"
#include "Trip.hpp"
#include <bcrypt.h>
#include <algorithm>
#include <format>
#include <sstream>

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
    const auto country = country_name(std::string_view{entry.region}.substr(0, 2));
    std::wstring state;
    if (entry.region.size() > 3) {
        state.resize(entry.region.size());
        state.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, entry.region.data() + 3, static_cast<int>(entry.region.size() - 3), state.data(), static_cast<int>(state.size()))));
    }
    if (state.empty() || state == entry.name || state == country) { return country; }
    return country.empty() ? state : state + L", " + country;
}

std::string hash(std::span<const unsigned char> bytes) {
    unsigned char sum[32]{};
    THROW_IF_NTSTATUS_FAILED(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), sum, sizeof(sum)));
    std::string text;
    for (const auto b : sum) { text += std::format("{:02x}", b); }
    return text;
}
constexpr std::size_t largest = 200'000'000;   // Of a file with names.
}

std::string home_country() {
    wchar_t name[16]{};
    if (GetUserDefaultGeoName(name, ARRAYSIZE(name)) != 3) { return {}; }
    return {static_cast<char>(name[0]), static_cast<char>(name[1])};
}

std::wstring country_name(std::string_view country) {
    std::wstring code{country.begin(), country.end()};
    wchar_t name[128]{};
    GetGeoInfoEx(code.data(), GEO_FRIENDLYNAME, name, ARRAYSIZE(name));
    return name;
}

// One country to a line: its letters, streets, bytes and hash.
std::vector<Gazetteer::Pack> Gazetteer::known() {
    const auto bytes = resource(3);
    std::istringstream lines{std::string{bytes.begin(), bytes.end()}};
    std::vector<Pack> packs;
    for (Pack p; lines >> p.country >> p.streets >> p.bytes >> p.hash;) { packs.push_back(p); }
    return packs;
}

Http::Answer Gazetteer::fetch(const std::string& country, const Http::Progress& progress) {
    auto address = service_address(L"COMPOSIA_ATLAS_NAMES_URL", L"https://github.com/BehroozRezvani/Composia/releases/download/atlas-names-1/{country}.names");
    constexpr std::wstring_view token = L"{country}";
    const auto at = address.find(token);
    if (at == address.npos) { return {}; }
    address.replace(at, token.size(), std::wstring{country.begin(), country.end()});
    return Http{}.file(address, largest, progress);
}

Gazetteer::Gazetteer(std::filesystem::path folder, std::vector<Pack> packs, Get get) : folder_(std::move(folder)), packs_(std::move(packs)), get_(std::move(get)) {
    if (folder_.empty()) { return; }
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{folder_, error}) {
        const auto name = entry.path().stem().string();
        if (entry.path().extension() == L".names" && name.size() == 2) { streets_[name]; }
    }
}
Gazetteer::~Gazetteer() { stop(); }

void Gazetteer::open(std::function<void()> ready) {
    if (worker_.joinable()) { return; }
    worker_ = std::jthread{[this, ready = std::move(ready)](std::stop_token stop) {
        auto towns = Names::read(resource(2));
        { const std::scoped_lock lock{mutex_}; towns_ = std::move(towns); }
        ready();
        for (const auto& country : here()) {
            if (stop.stop_requested()) { return; }
            const auto bytes = read_file(file(country), largest);
            auto names = Names::read({reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()});
            { const std::scoped_lock lock{mutex_}; if (const auto place = streets_.find(country); place != streets_.end()) { place->second = std::move(names); } }
            ready();
        }
    }};
}

std::shared_ptr<const Names> Gazetteer::towns() const { const std::scoped_lock lock{mutex_}; return towns_; }

std::vector<Found> Gazetteer::search(std::wstring_view query, Point from, std::size_t most) const {
    std::vector<Found> result;
    const auto towns = this->towns();
    const auto wanted = fold(query);
    if (!towns || !searchable(wanted)) { return result; }
    for (const auto& hit : towns->search(wanted, from, most)) {
        const auto entry = (*towns)[hit.entry];
        result.push_back({entry.name, region_text(entry), {entry.longitude + 180, northing(entry.latitude)}, true, hit.score});
    }
    std::vector<std::shared_ptr<const Names>> open;
    { const std::scoped_lock lock{mutex_}; for (const auto& [country, names] : streets_) { if (names) { open.push_back(names); } } }
    for (const auto& names : open) {
        for (const auto& hit : names->search(wanted, from, most)) {
            const auto entry = (*names)[hit.entry];
            const Point at{entry.longitude + 180, northing(entry.latitude)};
            const auto town = towns->around(at);
            result.push_back({entry.name, town ? (*towns)[*town].name : std::wstring{}, at, false, hit.score});
        }
    }
    return result;
}

std::string Gazetteer::country(Point point) const {
    const auto names = towns();
    const auto town = names ? names->around(point) : std::nullopt;
    return town ? (*names)[*town].region.substr(0, 2) : std::string{};
}

const Gazetteer::Pack* Gazetteer::offer(std::string_view country) const {
    const auto found = std::ranges::find(packs_, country, &Pack::country);
    return found == packs_.end() || folder_.empty() ? nullptr : &*found;
}

std::vector<std::string> Gazetteer::here() const {
    const std::scoped_lock lock{mutex_};
    std::vector<std::string> countries;
    for (const auto& [country, names] : streets_) { countries.push_back(country); }
    return countries;
}

void Gazetteer::download(const Pack& pack, std::function<void(State, std::size_t)> report) {
    loader_ = std::jthread{[this, pack, report = std::move(report)](std::stop_token stop) {
        try {
            const auto answer = get_(pack.country, [&](std::size_t bytes) { report(State::running, bytes); return !stop.stop_requested(); });
            if (stop.stop_requested()) { report(State::stopped, 0); return; }
            // Only the file that this Atlas knows, whoever sent it.
            if (answer.bytes.size() != pack.bytes || hash(answer.bytes) != pack.hash) { report(State::failed, 0); return; }
            auto names = Names::read(answer.bytes);
            if (!names) { report(State::failed, 0); return; }
            if (!write_file(file(pack.country), {reinterpret_cast<const char*>(answer.bytes.data()), answer.bytes.size()})) { report(State::unsaved, 0); return; }
            { const std::scoped_lock lock{mutex_}; streets_[pack.country] = std::move(names); }
            report(State::done, answer.bytes.size());
        } catch (...) { LOG_CAUGHT_EXCEPTION(); report(State::failed, 0); }
    }};
}

void Gazetteer::remove(const std::string& country) {
    std::error_code error;
    std::filesystem::remove(file(country), error);
    const std::scoped_lock lock{mutex_};
    streets_.erase(country);
}
}
