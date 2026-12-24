#include "Shapes.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <optional>

namespace atlas {
namespace {
using Bytes = std::span<const std::uint8_t>;

// Protocol buffers, as far as a map tile needs them. A field that runs past the end stops the reading.
class Reader {
public:
    explicit Reader(Bytes bytes) : at_(bytes.data()), end_(bytes.data() + bytes.size()) {}
    [[nodiscard]] bool more() const { return at_ < end_; }
    std::uint64_t number() {
        std::uint64_t value{};
        for (int shift = 0; at_ < end_ && shift < 64; shift += 7) {
            const auto byte = *at_++;
            value |= static_cast<std::uint64_t>(byte & 127) << shift;
            if (byte < 128) { return value; }
        }
        at_ = end_;
        return 0;
    }
    std::int32_t step() {   // Zigzag: small steps either way take one byte.
        const auto value = static_cast<std::uint32_t>(number());
        return static_cast<std::int32_t>(value >> 1) ^ -static_cast<std::int32_t>(value & 1);
    }
    struct Field { unsigned id{}; std::uint64_t value{}; Bytes bytes{}; };
    std::optional<Field> next() {
        if (!more()) { return {}; }
        const auto key = number();
        Field field{static_cast<unsigned>(key >> 3)};
        const auto take = [&](std::uint64_t size) {
            size = std::min<std::uint64_t>(size, static_cast<std::uint64_t>(end_ - at_));
            field.bytes = {at_, static_cast<std::size_t>(size)};
            at_ += size;
        };
        switch (key & 7) {
        case 0: field.value = number(); break;
        case 1: take(8); break;
        case 2: take(number()); break;
        case 5: take(4); break;
        default: at_ = end_; return {};
        }
        return field;
    }
private:
    const std::uint8_t* at_;
    const std::uint8_t* end_;
};

std::string_view text(Bytes bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    std::wstring wide(bytes.size(), L'\0');
    wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), static_cast<int>(wide.size()))));
    return wide;
}

struct Value { std::string_view text; double number{}; };
Value read_value(Bytes bytes) {
    Reader reader{bytes};
    const auto field = reader.next();
    if (!field) { return {}; }
    switch (field->id) {
    case 1: return {text(field->bytes)};
    case 2: { float f{}; if (field->bytes.size() == 4) { std::memcpy(&f, field->bytes.data(), 4); } return {{}, f}; }
    case 3: { double d{}; if (field->bytes.size() == 8) { std::memcpy(&d, field->bytes.data(), 8); } return {{}, d}; }
    case 6: return {{}, static_cast<double>(static_cast<std::int64_t>(field->value >> 1) ^ -static_cast<std::int64_t>(field->value & 1))};
    default: return {{}, static_cast<double>(field->value)};
    }
}

template<class T, std::size_t N> std::optional<T> pick(const std::pair<std::string_view, T> (&table)[N], std::string_view name) {
    for (const auto& [key, value] : table) { if (key == name) { return value; } }
    return {};
}

constexpr std::pair<std::string_view, Ink> covers[]{{"wood", Ink::wood}, {"forest", Ink::wood}, {"grass", Ink::grass}, {"sand", Ink::sand}, {"ice", Ink::ice}};
constexpr std::pair<std::string_view, Ink> uses[]{{"residential", Ink::built}, {"suburb", Ink::built}, {"quarter", Ink::built}, {"neighbourhood", Ink::built},
    {"commercial", Ink::works}, {"retail", Ink::works}, {"industrial", Ink::works}, {"railway", Ink::works}, {"garages", Ink::works},
    {"school", Ink::campus}, {"university", Ink::campus}, {"college", Ink::campus}, {"kindergarten", Ink::campus}, {"hospital", Ink::campus},
    {"cemetery", Ink::grass}, {"pitch", Ink::pitch}, {"playground", Ink::pitch}, {"stadium", Ink::pitch}, {"track", Ink::pitch}, {"zoo", Ink::grass}};
constexpr std::pair<std::string_view, Ink> roads[]{{"motorway", Ink::motorway}, {"trunk", Ink::trunk}, {"primary", Ink::primary}, {"secondary", Ink::secondary},
    {"tertiary", Ink::tertiary}, {"minor", Ink::minor}, {"busway", Ink::minor}, {"service", Ink::service}, {"track", Ink::track}, {"path", Ink::path},
    {"rail", Ink::rail}, {"transit", Ink::rail}, {"ferry", Ink::ferry}};
constexpr std::pair<std::string_view, Caption> places[]{{"country", Caption::country}, {"state", Caption::state}, {"province", Caption::state}, {"city", Caption::city},
    {"town", Caption::town}, {"village", Caption::village}, {"suburb", Caption::suburb}, {"borough", Caption::suburb}, {"quarter", Caption::quarter},
    {"neighbourhood", Caption::hamlet}, {"hamlet", Caption::hamlet}, {"island", Caption::island}};

class Layer {
public:
    Layer(Bytes bytes, Shapes& out, std::string_view language) : out_(out), local_("name:" + std::string{language}) {
        Reader reader{bytes};
        while (const auto field = reader.next()) {
            if (field->id == 1) { name_ = text(field->bytes); }
            else if (field->id == 2) { features_.push_back(field->bytes); }
            else if (field->id == 3) { keys_.push_back(text(field->bytes)); }
            else if (field->id == 4) { values_.push_back(read_value(field->bytes)); }
            else if (field->id == 5 && field->value) { extent_ = static_cast<float>(field->value); }
        }
    }
    void read() { for (const auto feature : features_) { read(feature); } }

private:
    const Value* tag(std::string_view key) const {
        for (const auto& [k, v] : tags_) { if (keys_[k] == key) { return &values_[v]; } }
        return nullptr;
    }
    std::string_view word(std::string_view key) const { const auto* value = tag(key); return value ? value->text : std::string_view{}; }
    int amount(std::string_view key, int otherwise = 0) const { const auto* value = tag(key); return value ? static_cast<int>(value->number) : otherwise; }

    void read(Bytes feature) {
        tags_.clear();
        int type{};
        Bytes geometry;
        Reader reader{feature};
        while (const auto field = reader.next()) {
            if (field->id == 2) {
                Reader pairs{field->bytes};
                while (pairs.more()) {
                    const auto key = pairs.number(), value = pairs.number();
                    if (key < keys_.size() && value < values_.size()) { tags_.emplace_back(static_cast<std::uint32_t>(key), static_cast<std::uint32_t>(value)); }
                }
            } else if (field->id == 3) { type = static_cast<int>(field->value); }
            else if (field->id == 4) { geometry = field->bytes; }
        }
        const auto kind = word("class");
        if (name_ == "place") { if (const auto caption = pick(places, kind)) { label(*caption, amount("rank", 99), geometry); } }
        else if (name_ == "water_name") { label(kind == "ocean" || kind == "sea" ? Caption::sea : Caption::lake, 50, geometry); }
        else if (name_ == "park" && type == 1) { label(Caption::park, amount("rank", 99), geometry); }
        else if (name_ == "poi" && kind == "railway") {
            const auto detail = word("subclass");
            if (detail == "station" || detail == "subway") { label(Caption::station, amount("rank", 99) + (detail == "subway" ? 100 : 0), geometry); }
            else if (detail == "halt" || detail == "tram_stop" || detail == "light_rail") { label(Caption::stop, amount("rank", 99), geometry); }
        }
        else if (name_ == "housenumber") { label(Caption::number, 0, geometry, "housenumber"); }
        else if (name_ == "transportation_name" && type == 2) {
            // Platforms and passages indoors or below the ground have no line on this map to name.
            const auto detail = word("subclass");
            // A list such as "Station;Platform 1;Door 3" describes a spot and is no name.
            if (word("name").find(';') != std::string_view::npos) { return; }
            if (detail == "corridor" || detail == "platform" || word("brunnel") == "tunnel" || amount("indoor") || (kind == "path" && amount("layer") < 0)) { return; }
            if (const auto road = pick(roads, kind)) { label(Caption::street, -static_cast<int>(*road), geometry, {}, *road); }
        }
        else if (name_ == "transportation") {
            const auto road = pick(roads, kind);
            const auto detail = word("subclass");
            // Indoor passages, platforms and trains below the ground only clutter a street map.
            if (!road || detail == "corridor" || detail == "platform") { return; }
            const bool tunnel = word("brunnel") == "tunnel";
            if (tunnel && (*road == Ink::rail || *road == Ink::path)) { return; }
            shape(type == 3 ? Ink::plaza : *road, geometry, tunnel, amount("ramp") != 0);
        }
        else if (name_ == "water" && type == 3 && word("brunnel") != "tunnel") { shape(Ink::water, geometry); }
        else if (name_ == "waterway" && word("brunnel") != "tunnel") { shape(kind == "river" || kind == "canal" ? Ink::river : Ink::stream, geometry); }
        else if (name_ == "building") { shape(Ink::building, geometry); }
        else if (name_ == "landcover" && type == 3) { if (const auto ink = pick(covers, kind)) { shape(*ink, geometry); } }
        else if (name_ == "landuse" && type == 3) { if (const auto ink = pick(uses, kind)) { shape(*ink, geometry); } }
        else if (name_ == "aeroway") { shape(type == 3 ? Ink::apron : kind == "runway" ? Ink::runway : Ink::taxiway, geometry); }
        else if (name_ == "boundary" && !amount("maritime")) {
            if (const int level = amount("admin_level", 99); level == 2 || level == 4) { shape(level == 2 ? Ink::country : Ink::region, geometry); }
        }
    }

    // Calls back with each ring or line, already in the tile's points.
    template<class Each> void trace(Bytes geometry, Each&& each) {
        Reader reader{geometry};
        std::int64_t x{}, y{};
        auto first = out_.points.size();
        const auto finish = [&] {
            if (out_.points.size() > first) { each(static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(out_.points.size() - first)); }
            first = out_.points.size();
        };
        while (reader.more()) {
            const auto command = reader.number();
            auto count = command >> 3;
            if ((command & 7) == 7) { continue; }
            if ((command & 7) != 1 && (command & 7) != 2) { break; }
            for (; count && reader.more(); --count) {
                if ((command & 7) == 1) { finish(); }
                x += reader.step();
                y += reader.step();
                out_.points.push_back({static_cast<float>(x) / extent_, static_cast<float>(y) / extent_});
            }
        }
        finish();
    }

    void shape(Ink ink, Bytes geometry, bool tunnel = false, bool ramp = false) {
        trace(geometry, [&](std::uint32_t first, std::uint32_t count) {
            if (count < 2) { return; }
            Shapes::Path path{first, count, {1e9f, 1e9f, -1e9f, -1e9f}, tunnel, ramp};
            for (const auto& p : std::span{out_.points}.subspan(first, count)) {
                path.box = {std::min(path.box.left, p.x), std::min(path.box.top, p.y), std::max(path.box.right, p.x), std::max(path.box.bottom, p.y)};
            }
            out_.paths[static_cast<std::size_t>(ink)].push_back(path);
        });
    }

    void label(Caption kind, int rank, Bytes geometry, std::string_view key = {}, Ink road = {}) {
        const auto there = word("name");
        const bool foreign = !word("name:nonlatin").empty();
        // English data says "Oxford Circus tube station" where the sign, and the map, say Oxford Circus.
        const bool sign = (kind == Caption::station || kind == Caption::stop) && !foreign;
        auto name = sign ? there : word(key.empty() ? std::string_view{local_} : key);
        if (name.empty() && key.empty()) { name = word("name:latin"); }
        if (name.empty() && key.empty()) { name = there; }
        if (name.empty() || name.size() > 200) { return; }
        const auto plain = widen(name);
        const auto original = key.empty() && there != name && there.size() < 200 && foreign ? widen(there) : std::wstring{};
        trace(geometry, [&](std::uint32_t first, std::uint32_t count) { out_.texts.push_back({kind, road, rank, plain, original, first, count}); });
    }

    Shapes& out_;
    std::string local_;
    std::string_view name_;
    float extent_{4096};
    std::vector<Bytes> features_;
    std::vector<std::string_view> keys_;
    std::vector<Value> values_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> tags_;
};
}

Shapes read_shapes(std::span<const std::uint8_t> tile, std::string_view language) {
    Shapes shapes;
    Reader reader{tile};
    while (const auto field = reader.next()) { if (field->id == 3) { Layer{field->bytes, shapes, language}.read(); } }
    return shapes;
}
}
