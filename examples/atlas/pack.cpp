// Developer tool only. Packs the names that Atlas brings along or offers for download.
//
//   composia-atlas-pack towns cities500.txt admin1CodesASCII.txt towns.bin
//   gzip -dc planet-latest_geonames.tsv.gz | composia-atlas-pack streets <folder>
#include "Names.hpp"
#include <bcrypt.h>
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
std::wstring wide(std::string_view text) {
    std::wstring result(text.size(), L'\0');
    result.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()))));
    return result;
}
void save(const std::filesystem::path& path, const std::vector<unsigned char>& bytes) {
    std::ofstream out{path, std::ios::binary};
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    THROW_HR_IF(E_FAIL, !out.flush());
}
std::string hash(const std::vector<unsigned char>& bytes) {
    unsigned char sum[32]{};
    THROW_IF_NTSTATUS_FAILED(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), sum, sizeof(sum)));
    std::string text;
    for (const auto b : sum) { text += std::format("{:02x}", b); }
    return text;
}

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
        entries.push_back({wide(f[1]), number(f[4]), number(f[5]), number(f[14]), country + (region == regions.end() ? "" : " " + region->second)});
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
        for (std::ifstream in{from, std::ios::binary}; std::getline(in, line);) { const auto f = fields(line); entries.push_back({wide(f[0]), number(f[1]), number(f[2]), 0, {}}); }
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

int main(int count, char** arguments) try {
    const std::string_view what = count > 1 ? arguments[1] : "";
    if (what == "towns" && count == 5) { towns(arguments[2], arguments[3], arguments[4]); }
    else if (what == "streets" && count == 3) { streets(arguments[2]); }
    else { std::cerr << "composia-atlas-pack towns <cities500.txt> <admin1CodesASCII.txt> <towns.bin>\n                     streets <folder> < <OSMNames .tsv>\n"; return 2; }
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
