// Developer tool only. Packs the names that Atlas brings along or offers for download.
//
//   composia-atlas-pack towns cities500.txt admin1CodesASCII.txt towns.bin
//   gzip -dc planet-latest_geonames.tsv.gz | composia-atlas-pack streets <folder>
//   composia-atlas-pack regions index-v1.json sizes.txt countryInfo.txt regions.bin
#include "Files.hpp"
#include "Names.hpp"
#include "Regions.hpp"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <wil/result.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <unordered_map>

using namespace atlas;
namespace {
std::vector<std::string_view> fields(std::string_view line) {
    std::vector<std::string_view> result;
    for (std::size_t at = 0; at <= line.size();) {
        const auto end = std::min(line.find('\t', at), line.size());
        result.push_back(line.substr(at, end - at));
        at = end + 1;
    }
    return result;
}
double number(std::string_view text) { double value{}; std::from_chars(text.data(), text.data() + text.size(), value); return value; }
void save(const std::filesystem::path& path, const std::vector<unsigned char>& bytes) { THROW_HR_IF(E_FAIL, !write_file(path, {reinterpret_cast<const char*>(bytes.data()), bytes.size()})); }

// GeoNames, places of 500 people or more.
void towns(const char* cities, const char* states, const char* out) {
    std::unordered_map<std::string, std::string> regions;
    std::string line;
    for (std::ifstream in{states, std::ios::binary}; std::getline(in, line);) { const auto f = fields(line); if (f.size() > 1) { regions.emplace(f[0], f[1]); } }
    std::vector<Names::Entry> entries;
    for (std::ifstream in{cities, std::ios::binary}; std::getline(in, line);) {
        const auto f = fields(line);
        if (f.size() < 15) { continue; }
        const std::string country{f[8]};
        const auto region = regions.find(country + "." + std::string{f[10]});
        entries.push_back({widen(f[1]), number(f[4]), number(f[5]), number(f[14]), country + (region == regions.end() ? "" : " " + region->second)});
    }
    const auto bytes = Names::write(std::move(entries), 1000);
    save(out, bytes);
    std::cout << std::format("{} places, {} bytes\n", Names::read(bytes)->size(), bytes.size());
}

// OSMNames, one file for each country. The world does not fit in memory, so it goes through one
// text file for each first. Prints the table that Atlas carries.
void streets(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    _setmaxstdio(1024);
    std::map<std::string, std::ofstream> parts;
    std::string line;
    std::ios::sync_with_stdio(false);
    while (std::getline(std::cin, line)) {
        const auto f = fields(line);
        if (f.size() < 16 || f[15].size() != 2 || f[0].empty()) { continue; }
        // A street that OSMNames joined from pieces of several kinds only has the rank of one.
        if (f[4] != "highway" && !(f[4] == "multiple" && (f[8] == "26" || f[8] == "27"))) { continue; }
        auto& part = parts[std::string{f[15]}];
        if (!part.is_open()) { part.open(folder / (std::string{f[15]} + ".tsv"), std::ios::binary); }
        part << f[0] << '\t' << f[7] << '\t' << f[6] << '\n';
    }
    for (auto& [code, part] : parts) {
        part.close();
        const auto from = folder / (code + ".tsv");
        std::vector<Names::Entry> entries;
        for (std::ifstream in{from, std::ios::binary}; std::getline(in, line);) { const auto f = fields(line); entries.push_back({widen(f[0]), number(f[1]), number(f[2]), 0, {}}); }
        std::filesystem::remove(from);
        // A street that ends and goes on within a kilometer is one.
        std::ranges::sort(entries, [](const auto& a, const auto& b) { return std::tie(a.name, a.latitude, a.longitude) < std::tie(b.name, b.latitude, b.longitude); });
        std::vector<Names::Entry> kept;
        std::size_t same{};
        for (auto& e : entries) {
            if (kept.empty() || kept.back().name != e.name) { same = kept.size(); }
            const double narrow = std::cos(e.latitude * 3.14159265 / 180);
            bool again{};
            for (auto i = kept.size(); !again && i-- > same && e.latitude - kept[i].latitude < .009;) { again = std::hypot((e.longitude - kept[i].longitude) * narrow, e.latitude - kept[i].latitude) < .009; }
            if (!again) { kept.push_back(std::move(e)); }
        }
        auto upper = code;
        for (auto& c : upper) { c = static_cast<char>(c - 'a' + 'A'); }
        const auto count = kept.size();
        const auto bytes = Names::write(std::move(kept), 5000);
        save(folder / (upper + ".names"), bytes);
        std::cout << std::format("{} {} {} {}\n", upper, count, bytes.size(), hash(bytes)) << std::flush;
    }
}
}

namespace {
// Leaves out points that lie almost on the line between others.
void simplify(std::span<const D2D1_POINT_2F> line, std::vector<D2D1_POINT_2F>& out) {
    constexpr float most = .005f;   // Degrees, about half a kilometer.
    float worst{};
    std::size_t at{};
    const auto a = line.front(), b = line.back();
    const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    for (std::size_t i = 1; i + 1 < line.size(); ++i) {
        const float along = length > 0 ? std::clamp(((line[i].x - a.x) * dx + (line[i].y - a.y) * dy) / length, 0.f, 1.f) : 0;
        const float away = std::hypot(line[i].x - a.x - along * dx, line[i].y - a.y - along * dy);
        if (away > worst) { worst = away; at = i; }
    }
    if (worst <= most) { out.push_back(a); return; }
    simplify(line.first(at + 1), out);
    simplify(line.subspan(at), out);
}

// Geofabrik's index of regions, with the size of each file, which it does not say. Regions larger than
// a gigabyte take too long to prepare and stay out.
void regions(const char* index, const char* sizes, const char* countries, const char* to) {
    using namespace winrt::Windows::Data::Json;
    winrt::init_apartment();
    std::unordered_map<std::string, std::uint64_t> bytes;
    std::string line;
    for (std::ifstream in{sizes}; std::getline(in, line);) { const auto at = line.find(' '); bytes[line.substr(0, at)] = std::stoull(line.substr(at + 1)); }
    // Valhalla has rules by name. Most are the English one, some that of the country itself.
    std::unordered_map<std::string, std::pair<std::string, std::string>> names{{"BN", {"Brunei Darussalam", "Brunei"}}, {"TL", {"East Timor", "East Timor"}}, {"MO", {"Macao", "Macao"}},
        {"BS", {"The Bahamas", "The Bahamas"}}, {"FJ", {"Viti", "Fiji"}}, {"SZ", {"Swatini", "Eswatini"}}, {"SC", {"Sesel", "Seychelles"}}, {"NR", {"Naoero", "Nauru"}}, {"PG", {"Papua Niugini", "Papua New Guinea"}},
        {"MZ", {"Mo\xC3\xA7""ambique", "Mozambique"}}, {"NL", {"Netherlands", "Netherlands"}}, {"TR", {"T\xC3\xBCrkiye", "T\xC3\xBCrkiye"}}, {"VI", {"United States Virgin Islands", "United States Virgin Islands"}},
        {"TH", {"\xE0\xB8\x9B\xE0\xB8\xA3\xE0\xB8\xB0\xE0\xB9\x80\xE0\xB8\x97\xE0\xB8\xA8\xE0\xB9\x84\xE0\xB8\x97\xE0\xB8\xA2", "Thailand"}}, {"PN", {"Pitcairn Islands", "Pitcairn Islands"}}};
    for (std::ifstream in{countries, std::ios::binary}; std::getline(in, line);) { const auto f = fields(line); if (f.size() > 4 && !line.starts_with('#')) { names.try_emplace(std::string{f[0]}, std::string{f[4]}, std::string{f[4]}); } }

    const auto features = JsonObject::Parse(winrt::to_hstring(read_file(index))).GetNamedArray(L"features");
    std::unordered_map<std::string, std::string> parent, country{{"kosovo", "XK"}, {"isle-of-man", "IM"}, {"guernsey-jersey", "GG"}, {"comores", "KM"}, {"azores", "PT"}, {"canary-islands", "ES"},
        {"south-africa-and-lesotho", "ZA"}, {"great-britain", "GB"}, {"britain-and-ireland", "GB"}};
    for (const auto& value : features) {
        const auto about = value.GetObject().GetNamedObject(L"properties");
        const auto id = winrt::to_string(about.GetNamedString(L"id"));
        const auto above = about.TryLookup(L"parent");
        parent[id] = above && above.ValueType() == JsonValueType::String ? winrt::to_string(above.GetString()) : "";
        if (about.HasKey(L"iso3166-1:alpha2")) { country[id] = winrt::to_string(about.GetNamedArray(L"iso3166-1:alpha2").GetStringAt(0)); }
    }
    std::vector<Region> result;
    std::size_t points{};
    for (const auto& value : features) {
        const auto feature = value.GetObject(), about = feature.GetNamedObject(L"properties"), shape = feature.GetNamedObject(L"geometry");
        const auto id = winrt::to_string(about.GetNamedString(L"id"));
        auto of = id;
        while (!of.empty() && !country.contains(of)) { of = parent[of]; }
        const auto address = winrt::to_string(about.GetNamedObject(L"urls").GetNamedString(L"pbf"));
        constexpr std::string_view host = "https://download.geofabrik.de/";
        auto path = address.substr(std::min(host.size(), address.size()));
        path.erase(std::min(path.rfind('/'), path.size()));
        if (of.empty() || !names.contains(country[of]) || !bytes[id] || bytes[id] > 1'050'000'000 || address != std::string{host} + path + "/" + path.substr(path.rfind('/') + 1) + "-latest.osm.pbf") { continue; }
        Region r{path, about.GetNamedString(L"name").c_str(), country[of], names[country[of]].first, names[country[of]].second, static_cast<std::uint32_t>(bytes[id] / 1'000'000 + 1), {}};
        const auto add = [&](const JsonArray& rings) {
            for (const auto& ring : rings) {
                std::vector<D2D1_POINT_2F> line, kept;
                for (const auto& point : ring.GetArray()) { line.push_back({static_cast<float>(point.GetArray().GetNumberAt(0)), static_cast<float>(point.GetArray().GetNumberAt(1))}); }
                if (line.size() < 4) { continue; }
                simplify(line, kept);   // Closed, so its end is its start again.
                if (kept.size() < 3) { continue; }
                points += kept.size();
                auto& points_ = r.rings.emplace_back();
                for (const auto& p : kept) { points_.push_back({p.x + 180., northing(p.y)}); }
            }
        };
        const auto shapes = shape.GetNamedArray(L"coordinates");
        if (shape.GetNamedString(L"type") == L"Polygon") { add(shapes); }
        else { for (const auto& polygon : shapes) { add(polygon.GetArray()); } }
        if (!r.rings.empty()) { result.push_back(std::move(r)); }
    }
    std::ranges::sort(result, {}, &Region::path);
    const auto packed = write_regions(result);
    save(to, packed);
    std::cout << std::format("{} of {} regions, {} points, {} bytes\n", read_regions(packed).size(), features.Size(), points, packed.size());
}
}

int main(int count, char** arguments) try {
    const std::string_view what = count > 1 ? arguments[1] : "";
    if (what == "towns" && count == 5) { towns(arguments[2], arguments[3], arguments[4]); }
    else if (what == "streets" && count == 3) { streets(arguments[2]); }
    else if (what == "regions" && count == 6) { regions(arguments[2], arguments[3], arguments[4], arguments[5]); }
    else { std::cerr << "composia-atlas-pack towns <cities500.txt> <admin1CodesASCII.txt> <towns.bin>\n                     streets <folder> < <OSMNames .tsv>\n                    regions <index-v1.json> <sizes.txt> <countryInfo.txt> <regions.bin>\n"; return 2; }
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
catch (const winrt::hresult_error& e) { std::wcerr << e.message().c_str() << L"\n"; return 1; }
