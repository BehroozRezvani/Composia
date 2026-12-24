#include "Trip.hpp"
#include <shlwapi.h>
#include <xmllite.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <locale>
#include <optional>
#include <sstream>

namespace atlas {
namespace {
constexpr std::size_t stopLimit = 10'000;

std::string narrow(std::wstring_view text) {
    if (text.empty()) { return {}; }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), size, nullptr, nullptr);
    return bytes;
}
std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    const int size = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    std::wstring text(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), size);
    return text;
}

std::string escape(std::wstring_view text) {
    std::string out;
    for (const char c : narrow(text)) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c; break;
        }
    }
    return out;
}

std::optional<double> number(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) { text.remove_prefix(1); }
    double value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || !std::isfinite(value) || std::string_view{end, text.data() + text.size()}.find_first_not_of(" \t\r") != std::string_view::npos) { return {}; }
    return value;
}
std::optional<Point> point(std::optional<double> lat, std::optional<double> lon) {
    if (!lat || !lon || std::abs(*lat) > 90 || std::abs(*lon) > 180) { return {}; }
    return Point{*lon + 180, northing(*lat)};
}

// An attribute of the element the reader is on, which it stays on.
std::optional<double> attribute(IXmlReader& reader, const wchar_t* name) {
    const wchar_t* value{};
    if (reader.MoveToAttributeByName(name, nullptr) != S_OK || FAILED(reader.GetValue(&value, nullptr))) { return {}; }
    const auto result = number(narrow(value));
    LOG_IF_FAILED(reader.MoveToElement());
    return result;
}

std::string line(std::string_view name, const Stop& stop) {
    return std::format("{} {:.6f} {:.6f} {}\n", name, latitude(stop.at.y), stop.at.x - 180, narrow(stop.name));
}
}

std::wstring distance_text(double kilometers) {
    static const bool miles = [] {
        DWORD system{};
        return GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IMEASURE | LOCALE_RETURN_NUMBER, reinterpret_cast<PWSTR>(&system),
            sizeof(system) / sizeof(wchar_t)) && system == 1;
    }();
    if (!miles && kilometers > 0 && kilometers < .9995) { return std::format(L"{:.0f} m", kilometers * 1000); }
    const double value = miles ? kilometers / 1.609344 : kilometers;
    return std::format(L"{:.{}f} {}", value, value < 1000 ? 1 : 0, miles ? L"mi" : L"km");
}

std::wstring position_text(Point p) { return std::format(L"{:.5f}, {:.5f}", latitude(p.y), p.x - 180); }

std::optional<Point> coordinates(std::wstring_view query) {
    std::wistringstream input{std::wstring(query)};
    input.imbue(std::locale::classic());
    double lat{}, lon{};
    wchar_t comma{};
    if (input >> lat >> comma >> lon && comma == L',' && std::abs(lat) <= 85.05112878 &&
        std::abs(lon) <= 180 && (input >> std::ws).eof()) {
        return Point{lon + 180, northing(lat)};
    }
    return {};
}

std::wstring Stop::label() const { return name.empty() ? position_text(at) : name; }

void Trip::remove(std::size_t index) {
    if (index < stops_.size()) { stops_.erase(stops_.begin() + static_cast<std::ptrdiff_t>(index)); }
}
void Trip::move(std::size_t from, std::size_t to) {
    if (from >= stops_.size() || to >= stops_.size()) { return; }
    const auto first = stops_.begin();
    const auto f = static_cast<std::ptrdiff_t>(from), t = static_cast<std::ptrdiff_t>(to);
    if (f < t) { std::rotate(first + f, first + f + 1, first + t + 1); }
    else { std::rotate(first + t, first + f, first + f + 1); }
}
void Trip::place(std::size_t index, Point at) {
    if (index < stops_.size()) { stops_[index] = {at, {}}; }
}
double Trip::leg(std::size_t index) const { return index && index < stops_.size() ? distance(stops_[index - 1].at, stops_[index].at) : 0; }
double Trip::length() const {
    double total{};
    for (std::size_t i = 1; i < stops_.size(); ++i) { total += leg(i); }
    return total;
}

std::string write_gpx(const Trip& trip) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"Composia Atlas\" "
        "xmlns=\"http://www.topografix.com/GPX/1/1\">\n  <rte>\n";
    for (const auto& stop : trip.stops()) {
        out += std::format("    <rtept lat=\"{:.6f}\" lon=\"{:.6f}\"><name>{}</name></rtept>\n", latitude(stop.at.y), stop.at.x - 180, escape(stop.label()));
    }
    return out + "  </rte>\n</gpx>\n";
}

Trip read_gpx(std::string_view text) {
    // Windows reads the XML, whatever its encoding. It refuses DTDs and what they could refer to.
    wil::com_ptr<IStream> stream;
    stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(text.data()), static_cast<UINT>(text.size())));
    wil::com_ptr<IXmlReader> reader;
    if (!stream || FAILED(CreateXmlReader(IID_PPV_ARGS(reader.put()), nullptr)) || FAILED(reader->SetInput(stream.get()))) { return {}; }
    constexpr std::array<std::wstring_view, 3> kinds{L"rtept", L"trkpt", L"wpt"};
    std::array<Trip, kinds.size()> found;
    std::optional<Stop> stop;
    bool gpx{}, naming{};
    std::size_t kind{};
    const auto add = [&] {
        // A name that only repeats the position came from a point picked on the map.
        if (stop && coordinates(stop->name)) { stop->name.clear(); }
        if (stop && found[kind].stops().size() < stopLimit) { found[kind].add(std::move(*stop)); }
        stop.reset();
    };
    // A damaged file gives the stops before the damage.
    for (XmlNodeType node{}; reader->Read(&node) == S_OK;) {
        const wchar_t* value{};
        if (node == XmlNodeType_Element || node == XmlNodeType_EndElement) {
            if (FAILED(reader->GetLocalName(&value, nullptr))) { break; }
            const std::wstring_view name{value};
            const bool opens = node == XmlNodeType_Element, closes = !opens || reader->IsEmptyElement();
            if (!gpx && name != L"gpx") { return {}; }
            gpx = true;
            naming = opens && !closes && stop && name == L"name";
            const auto match = std::ranges::find(kinds, name);
            if (match == kinds.end()) { continue; }
            if (opens) {
                kind = static_cast<std::size_t>(match - kinds.begin());
                if (const auto at = point(attribute(*reader, L"lat"), attribute(*reader, L"lon"))) { stop = Stop{*at, {}}; }
            }
            if (closes) { add(); }
        } else if (naming && (node == XmlNodeType_Text || node == XmlNodeType_CDATA) && SUCCEEDED(reader->GetValue(&value, nullptr))) {
            stop->name += value;
        }
    }
    const auto first = std::ranges::find_if(found, [](const Trip& trip) { return !trip.empty(); });
    return first == found.end() ? Trip{} : std::move(*first);
}

std::string write_kept(const Kept& kept) {
    std::string out = std::format("layer {}\n", kept.layer == Layer::streets ? "streets" : kept.layer == Layer::drawn ? "drawn" : "simple");
    if (kept.offered) { out += "offered names\n"; }
    if (kept.view) { out += std::format("view {:.6f} {:.6f} {:.4f}\n", latitude(kept.view->center.y), kept.view->center.x - 180, kept.view->zoom); }
    for (const auto& stop : kept.trip.stops()) { out += line("stop", stop); }
    for (const auto& stop : kept.saved) { out += line("saved", stop); }
    for (const auto& stop : kept.recent) { out += line("recent", stop); }
    return out;
}

Kept read_kept(std::string_view text) {
    Kept kept;
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        auto rest = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (rest.ends_with('\r')) { rest.remove_suffix(1); }
        const auto word = [&] {
            const auto stop = std::min(rest.find(' '), rest.size());
            const auto first = rest.substr(0, stop);
            rest.remove_prefix(std::min(stop + 1, rest.size()));
            return first;
        };
        const auto name = word();
        if (name == "layer") { const auto layer = word(); kept.layer = layer == "simple" ? Layer::simple : layer == "drawn" ? Layer::drawn : Layer::streets; continue; }
        if (name == "offered") { kept.offered = kept.offered || word() == "names"; continue; }
        if (name != "view" && name != "stop" && name != "saved" && name != "recent") { continue; }
        const auto lat = number(word()), lon = number(word());
        const auto where = point(lat, lon);
        if (!where) { continue; }
        if (name == "view") {
            if (const auto zoom = number(word()); zoom && *zoom >= 1) { kept.view = View{{}, *where, *zoom}; }
            continue;
        }
        Stop stop{*where, widen(rest)};
        if (name == "stop" && kept.trip.stops().size() < stopLimit) { kept.trip.add(std::move(stop)); }
        else if (name == "saved" && kept.saved.size() < stopLimit) { kept.saved.push_back(std::move(stop)); }
        else if (name == "recent" && kept.recent.size() < 12) { kept.recent.push_back(std::move(stop)); }
    }
    return kept;
}

bool write_file(const std::filesystem::path& path, std::string_view bytes) noexcept {
    try {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        auto next = path;
        next += L".new";
        {
            std::ofstream file{next, std::ios::binary | std::ios::trunc};
            file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            if (!file.flush()) { return false; }
        }
        std::filesystem::rename(next, path, error);
        return !error;
    } catch (...) { LOG_CAUGHT_EXCEPTION(); return false; }
}

std::string read_file(const std::filesystem::path& path, std::size_t largest) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > largest) { return {}; }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    std::ifstream file{path, std::ios::binary};
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    bytes.resize(static_cast<std::size_t>(file.gcount()));
    return bytes;
}
}
