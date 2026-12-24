// Developer tool only. Packs the names that Atlas brings along.
//
//   composia-atlas-pack towns cities500.txt admin1CodesASCII.txt towns.bin
#include "Names.hpp"
#include <wil/result.h>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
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
}

int main(int count, char** arguments) try {
    const std::string_view what = count > 1 ? arguments[1] : "";
    if (what == "towns" && count == 5) { towns(arguments[2], arguments[3], arguments[4]); }
    else { std::cerr << "composia-atlas-pack towns <cities500.txt> <admin1CodesASCII.txt> <towns.bin>\n"; return 2; }
    return 0;
} catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
