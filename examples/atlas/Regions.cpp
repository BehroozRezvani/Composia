#include "Regions.hpp"
#include "Files.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>

namespace atlas {
namespace {
constexpr double parts = 200;   // Of a degree, about half a kilometer.

std::vector<std::string_view> split(std::string_view text, char by) {
    std::vector<std::string_view> result;
    for (std::size_t at = 0; at <= text.size();) {
        const auto end = std::min(text.find(by, at), text.size());
        result.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return result;
}
std::optional<int> number(std::string_view text) {
    int value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional{value} : std::nullopt;
}
}

bool Region::holds(Point p) const {
    bool inside{};
    // A border can go on past the edge of the map.
    for (const double turn : {-360., 0., 360.}) {
        const double x = p.x + turn;
        for (const auto& ring : rings) {
            for (std::size_t i = 0, before = ring.size() - 1; i < ring.size(); before = i++) {
                const auto &a = ring[i], &b = ring[before];
                if ((a.y > p.y) != (b.y > p.y) && x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) { inside = !inside; }
            }
        }
    }
    return inside;
}

// One region to a line, its fields apart by tabs. Each ring is its first point and the steps after.
std::vector<unsigned char> write_regions(std::span<const Region> regions) {
    std::string text;
    for (const auto& r : regions) {
        text += r.path + '\t' + narrow(r.name) + '\t' + r.country + '\t' + r.known + '\t' + r.english + '\t' + std::to_string(r.megabytes);
        for (const auto& ring : r.rings) {
            text += '\t';
            long x{}, y{};
            for (const auto& p : ring) {
                const long toX = std::lround(p.x * parts), toY = std::lround((90 - latitude(p.y)) * parts);
                if (text.back() != '\t') { text += ' '; }
                text += std::to_string(toX - x) + ' ' + std::to_string(toY - y);
                x = toX;
                y = toY;
            }
        }
        text += '\n';
    }
    return pack({reinterpret_cast<const unsigned char*>(text.data()), text.size()});
}

std::vector<Region> read_regions(std::span<const unsigned char> bytes) {
    std::vector<Region> regions;
    const auto plain = unpack(bytes);
    for (const auto line : split({reinterpret_cast<const char*>(plain.data()), plain.size()}, '\n')) {
        const auto fields = split(line, '\t');
        if (fields.size() < 7) { continue; }
        const auto megabytes = number(fields[5]);
        if (fields[2].size() != 2 || !megabytes || *megabytes < 0) { continue; }
        Region r{std::string{fields[0]}, widen(fields[1]), std::string{fields[2]}, std::string{fields[3]}, std::string{fields[4]}, static_cast<std::uint32_t>(*megabytes), {}};
        for (const auto ring : std::span{fields}.subspan(6)) {
            const auto steps = split(ring, ' ');
            auto& points = r.rings.emplace_back();
            long x{}, y{};
            for (std::size_t i = 0; i + 1 < steps.size(); i += 2) {
                const auto dx = number(steps[i]), dy = number(steps[i + 1]);
                if (!dx || !dy) { break; }
                x += *dx;
                y += *dy;
                points.push_back({static_cast<double>(x) / parts, northing(90 - static_cast<double>(y) / parts)});
            }
            if (points.size() < 3) { r.rings.pop_back(); }
        }
        if (!r.rings.empty()) { regions.push_back(std::move(r)); }
    }
    return regions;
}

const Region* smallest_region(std::span<const Region> regions, std::span<const Point> points) {
    const Region* best{};
    for (const auto& r : regions) {
        if ((!best || r.megabytes < best->megabytes) && std::ranges::all_of(points, [&](Point p) { return r.holds(p); })) { best = &r; }
    }
    return best;
}

// ---- Protocol Buffers, as far as four corners, one line around them and one border need it

namespace {
void varint(std::string& out, std::uint64_t value) {
    for (; value > 127; value >>= 7) { out += static_cast<char>(value | 128); }
    out += static_cast<char>(value);
}
std::uint64_t zigzag(std::int64_t value) { return static_cast<std::uint64_t>(value << 1 ^ value >> 63); }
void field(std::string& out, unsigned id, std::uint64_t value) { varint(out, id << 3); varint(out, value); }
void field(std::string& out, unsigned id, std::string_view bytes) { varint(out, id << 3 | 2); varint(out, bytes.size()); out += bytes; }
// The length of its header, the header with the length of the data, and the data as it is.
void block(std::string& file, std::string_view kind, std::string_view data) {
    std::string blob, header;
    field(blob, 1, data);
    field(header, 1, kind);
    field(header, 3, blob.size());
    for (int shift = 24; shift >= 0; shift -= 8) { file += static_cast<char>(header.size() >> shift); }
    file += header + blob;
}
}

std::string country_file(const Region& region) {
    double west = 360, east = 0, north = 360, south = 0;
    for (const auto& ring : region.rings) { for (const auto& p : ring) { west = std::min(west, p.x); east = std::max(east, p.x); north = std::min(north, p.y); south = std::max(south, p.y); } }
    const double left = std::max(-180., west - 181), right = std::min(180., east - 179), top = std::min(89., latitude(north) + 1), bottom = std::max(-89., latitude(south) - 1);

    // Valhalla passes over France as a whole and takes its part in Europe.
    const bool france = region.country == "FR";
    const std::vector<std::pair<std::string_view, std::string_view>> tags{{"type", "boundary"}, {"boundary", "administrative"}, {"admin_level", france ? "3" : "2"},
        {"name", region.known}, {"name:en", france ? "Metropolitan France" : std::string_view{region.english}}, {"ISO3166-1:alpha2", region.country}};
    std::string strings, keys, values;
    field(strings, 1, std::string_view{});
    std::uint64_t next = 1;
    for (const auto& [key, value] : tags) {
        field(strings, 1, key);
        field(strings, 1, value);
        varint(keys, next++);
        varint(values, next++);
    }
    field(strings, 1, "outer");

    std::string corners, ways, relations, item, references;
    std::uint64_t id{};
    for (const auto& [lon, lat] : {std::pair{left, bottom}, {right, bottom}, {right, top}, {left, top}}) {
        item.clear();
        field(item, 1, zigzag(static_cast<std::int64_t>(++id)));
        field(item, 8, zigzag(std::llround(lat * 1e7)));
        field(item, 9, zigzag(std::llround(lon * 1e7)));
        field(corners, 1, item);
    }
    for (const int by : {1, 1, 1, 1, -3}) { varint(references, zigzag(by)); }   // Back to the first corner.
    item.clear();
    field(item, 1, 1);
    field(item, 8, references);
    field(ways, 3, item);
    std::string role, member;
    varint(role, next);
    varint(member, zigzag(1));
    item.clear();
    field(item, 1, 1);
    field(item, 2, keys);
    field(item, 3, values);
    field(item, 8, role);
    field(item, 9, member);
    field(item, 10, std::string_view{"\1", 1});   // A way.
    field(relations, 4, item);

    std::string file, head;
    field(head, 4, "OsmSchema-V0.6");
    block(file, "OSMHeader", head);
    for (const auto& group : {corners, ways, relations}) {
        std::string data;
        field(data, 1, strings);
        field(data, 2, group);
        block(file, "OSMData", data);
    }
    return file;
}
}
