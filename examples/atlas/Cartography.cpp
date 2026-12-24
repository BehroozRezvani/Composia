#include "Cartography.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace atlas {
namespace {
constexpr auto inks = static_cast<std::size_t>(Ink::count);
constexpr auto at(Ink ink) { return static_cast<std::size_t>(ink); }

struct Style {
    unsigned light{}, dark{};           // The fill.
    unsigned edge{}, darkEdge{};        // Around a road or a building. Zero draws none.
    float width{};                      // Of a line at level 17, where a pixel is about a meter.
    int from{};                         // The first level that shows it.
};
constexpr std::array<Style, inks> styles = [] {
    std::array<Style, inks> s{};
    s[at(Ink::built)] = {0xEFECE6, 0x20272B};
    s[at(Ink::works)] = {0xECE6E2, 0x23282F};
    s[at(Ink::campus)] = {0xF1ECD8, 0x272B2C};
    s[at(Ink::sand)] = {0xF3E9C9, 0x2D2F29};
    s[at(Ink::ice)] = {0xE9F2F5, 0x2A363D};
    s[at(Ink::grass)] = {0xD3E8C5, 0x22332B};
    s[at(Ink::wood)] = {0xBEDDB2, 0x1F3429};
    s[at(Ink::pitch)] = {0xC2E3CC, 0x244036};
    s[at(Ink::water)] = {0xA9D3E5, 0x14303F};
    s[at(Ink::apron)] = {0xE4E4EA, 0x2B3037, 0, 0, 0, 11};
    s[at(Ink::plaza)] = {0xF4F2EE, 0x30373D, 0xDAD5CC, 0x3A4249, 0, 15};
    s[at(Ink::building)] = {0xE0DAD0, 0x2D353B, 0xCDC5B8, 0x3A434A, 0, 15};
    s[at(Ink::stream)] = {0xA9D3E5, 0x14303F, 0, 0, 3, 13};
    s[at(Ink::river)] = {0xA9D3E5, 0x14303F, 0, 0, 9, 8};
    s[at(Ink::ferry)] = {0x7FB3CC, 0x35596B, 0, 0, 1.5f, 11};
    s[at(Ink::taxiway)] = {0xD5D5DE, 0x3A4048, 0, 0, 14, 12};
    s[at(Ink::runway)] = {0xCBCBD6, 0x424953, 0, 0, 40, 11};
    s[at(Ink::path)] = {0xC9A98F, 0x5B5248, 0, 0, 1.6f, 15};
    s[at(Ink::track)] = {0xC9B28F, 0x575244, 0, 0, 2, 14};
    s[at(Ink::service)] = {0xFFFFFF, 0x3E4850, 0xD8D2C8, 0x2A3136, 5.5f, 15};
    s[at(Ink::minor)] = {0xFFFFFF, 0x46515A, 0xD3CCC1, 0x283036, 10, 13};
    s[at(Ink::tertiary)] = {0xFFFFFF, 0x505C66, 0xCBC3B6, 0x283036, 13, 12};
    s[at(Ink::secondary)] = {0xFFF3C4, 0x54594F, 0xD9C68C, 0x2B2F2C, 15, 10};
    s[at(Ink::primary)] = {0xFFE6A1, 0x6A6147, 0xDDBB68, 0x302D25, 17, 8};
    s[at(Ink::trunk)] = {0xFFD08A, 0x7F6640, 0xDDA04B, 0x352C20, 18, 6};
    s[at(Ink::motorway)] = {0xFFBC73, 0x94683C, 0xD98A3A, 0x3A2A1C, 20, 5};
    s[at(Ink::rail)] = {0xB4AFAA, 0x545C64, 0, 0, 2.5f, 12};
    s[at(Ink::region)] = {0xB6A6BE, 0x5A5263, 0, 0, 0, 5};
    s[at(Ink::country)] = {0x9C87A8, 0x7C6F88, 0, 0, 0, 0};
    return s;
}();

// Close in, roads keep their real width. Farther out they shrink more slowly than the map, or
// they would vanish.
float road_width(float base, int level) {
    return level >= 17 ? base * std::exp2(static_cast<float>(level - 17)) * .92f : std::max(.8f, base * std::pow(.64f, static_cast<float>(17 - level)));
}
float line_width(Ink ink, int level) {
    if (ink == Ink::region) { return level < 9 ? .9f : 1.4f; }
    if (ink == Ink::country) { return level < 6 ? 1.f : 1.8f; }
    if (ink == Ink::path || ink == Ink::track || ink == Ink::ferry || ink == Ink::rail) { return styles[at(ink)].width * (level > 17 ? 1.5f : level < 15 ? .6f : 1.f); }
    return road_width(styles[at(ink)].width, level);
}

struct Lettering { float size{}; int format{}; int from{}, to{99}; unsigned light{}, dark{}; };
// Indexed by Caption. Sizes grow a little with the level.
Lettering lettering(Caption kind, int level, Ink road) {
    const auto grow = [&](float size, int from, int until, float by) { return size + by * static_cast<float>(std::clamp(level, from, until) - from); };
    switch (kind) {
    case Caption::country: return {grow(12, 3, 7, 1.2f), 1, 3, 8, 0x5B5263, 0xC9BFD2};
    case Caption::state: return {grow(10, 5, 9, .7f), 0, 6, 9, 0x8B8193, 0x8F869A};
    case Caption::city: return {grow(11, 5, 13, .9f), 1, 5, 14, 0x3A3F45, 0xE4E8EB};
    case Caption::town: return {grow(10.5f, 9, 14, .6f), 1, 9, 15, 0x474D54, 0xCDD3D8};
    case Caption::village: return {grow(10.5f, 11, 16, .5f), 0, 11, 16, 0x555B62, 0xB9C0C6};
    case Caption::suburb: return {grow(11, 13, 16, .8f), 1, 12, 16, 0x6A6F76, 0xA9B1B8};
    case Caption::quarter: return {grow(10.5f, 14, 17, .6f), 1, 14, 17, 0x7A7F86, 0x949DA5};
    case Caption::hamlet: return {grow(10.5f, 15, 18, .4f), 0, 15, 18, 0x7A7F86, 0x949DA5};
    case Caption::island: return {11, 0, 9, 16, 0x555B62, 0xB9C0C6};
    case Caption::sea: return {grow(12, 4, 8, 1), 2, 3, 10, 0x4A8AA6, 0x5F9DB8};
    case Caption::station: return {grow(10.5f, 14, 17, .5f), 1, 14, 99, 0x2B5DA8, 0x8FB7F2};
    case Caption::stop: return {10.5f, 0, 16, 99, 0x2B5DA8, 0x8FB7F2};
    case Caption::lake: return {11, 2, 13, 99, 0x3F7F9B, 0x6BA9C4};
    case Caption::park: return {11, 2, 15, 99, 0x4C8050, 0x7FB08A};
    case Caption::number: return {level > 18 ? 11.f : 9.5f, 0, 18, 99, 0x8D857A, 0x808A92};
    case Caption::street:
        return {(road >= Ink::tertiary ? 11.f : 10.f) + .8f * static_cast<float>(std::clamp(level, 15, 19) - 15), 0,
            road >= Ink::primary ? 13 : road >= Ink::tertiary ? 14 : road == Ink::minor ? 15 : 16, 99, 0x4A4E54, 0xC4CBD1};
    }
    return {};
}

struct Box { float x, y, w, h, angle; };   // Center, half sizes and radians.
bool overlap(const Box& a, const Box& b) {
    const float dx = b.x - a.x, dy = b.y - a.y, reach = std::hypot(a.w, a.h) + std::hypot(b.w, b.h);
    if (dx * dx + dy * dy > reach * reach) { return false; }
    // Two turned boxes are apart if some side of either one separates them.
    for (const float turn : {a.angle, a.angle + std::numbers::pi_v<float> / 2, b.angle, b.angle + std::numbers::pi_v<float> / 2}) {
        const float ux = std::cos(turn), uy = std::sin(turn);
        const auto extent = [&](const Box& box) {
            const float c = std::cos(box.angle), s = std::sin(box.angle);
            return box.w * std::abs(c * ux + s * uy) + box.h * std::abs(-s * ux + c * uy);
        };
        if (std::abs(dx * ux + dy * uy) > extent(a) + extent(b)) { return false; }
    }
    return true;
}

// What is taken, in cells, so that thousands of names only meet their neighbors.
class Room {
public:
    explicit Room(float side) : across_(static_cast<int>(side / cell) + 2), cells_(static_cast<std::size_t>(across_) * static_cast<std::size_t>(across_)) {}
    [[nodiscard]] bool free(const Box& box) const {
        bool result = true;
        each(box, [&](std::size_t i) { result = result && std::ranges::none_of(cells_[i], [&](const Box& other) { return overlap(box, other); }); });
        return result;
    }
    void take(const Box& box) { each(box, [&](std::size_t i) { cells_[i].push_back(box); }); }
private:
    static constexpr float cell = 128;
    template<class Each> void each(const Box& box, Each&& visit) const {
        const float reach = std::hypot(box.w, box.h);
        const auto index = [&](float v) { return std::clamp(static_cast<int>(std::floor(v / cell)) + 1, 0, across_ - 1); };
        for (int y = index(box.y - reach); y <= index(box.y + reach); ++y) {
            for (int x = index(box.x - reach); x <= index(box.x + reach); ++x) { visit(static_cast<std::size_t>(y) * static_cast<std::size_t>(across_) + static_cast<std::size_t>(x)); }
        }
    }
    int across_;
    std::vector<std::vector<Box>> cells_;
};

// Where a name of this length lies almost straight on a line, nearest its middle first.
struct Spot { float x, y, angle, away; };
std::vector<Spot> straights(std::span<const D2D1_POINT_2F> line, float scale, float length, float bend) {
    std::vector<float> along{0};
    for (std::size_t i = 1; i < line.size(); ++i) { along.push_back(along.back() + std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y) * scale); }
    std::vector<Spot> spots;
    const float total = along.back();
    if (total < length) { return spots; }
    const auto at = [&](float s) {
        const auto i = std::clamp<std::size_t>(static_cast<std::size_t>(std::ranges::upper_bound(along, s) - along.begin()), 1, line.size() - 1);
        const float part = along[i] > along[i - 1] ? (s - along[i - 1]) / (along[i] - along[i - 1]) : 0;
        return D2D1_POINT_2F{(line[i - 1].x + (line[i].x - line[i - 1].x) * part) * scale, (line[i - 1].y + (line[i].y - line[i - 1].y) * part) * scale};
    };
    const float step = std::max(6.f, (total - length) / 200);
    for (float s = 0; s <= total - length; s += step) {
        const auto a = at(s), b = at(s + length);
        const float dx = b.x - a.x, dy = b.y - a.y, chord = std::hypot(dx, dy);
        if (chord < length * .96f) { continue; }
        const auto off = [&](D2D1_POINT_2F p) { return std::abs((p.x - a.x) * dy - (p.y - a.y) * dx) / chord; };
        bool straight = true;
        for (auto i = static_cast<std::size_t>(std::ranges::upper_bound(along, s) - along.begin()); straight && i < line.size() && along[i] < s + length; ++i) {
            straight = off({line[i].x * scale, line[i].y * scale}) <= bend;
        }
        if (!straight) { continue; }
        float angle = std::atan2(dy, dx);
        // Read from left to right, and from the bottom up when it stands.
        if (angle > std::numbers::pi_v<float> / 2 - .02f) { angle -= std::numbers::pi_v<float>; }
        if (angle < -std::numbers::pi_v<float> / 2 - .02f) { angle += std::numbers::pi_v<float>; }
        spots.push_back({(a.x + b.x) / 2, (a.y + b.y) / 2, angle, std::abs(s + length / 2 - total / 2)});
    }
    std::ranges::sort(spots, {}, &Spot::away);
    return spots;
}
}

Tile Cartography::source(Tile picture) {
    const int z = std::clamp(picture.z - 1, 0, deepest), by = picture.z - z;
    return {z, picture.x >> by, picture.y >> by};
}

Cartography::Cartography() {
    const D2D1_FACTORY_OPTIONS options{};
    THROW_IF_FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), &options, d2d_.put_void()));
    THROW_IF_FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory3), reinterpret_cast<IUnknown**>(dwrite_.put())));
    const auto stroke = [&](D2D1_CAP_STYLE cap, std::initializer_list<float> pattern, ID2D1StrokeStyle** out) {
        const auto style = D2D1::StrokeStyleProperties(cap, cap, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND, 10,
            pattern.size() ? D2D1_DASH_STYLE_CUSTOM : D2D1_DASH_STYLE_SOLID);
        THROW_IF_FAILED(static_cast<ID2D1Factory*>(d2d_.get())->CreateStrokeStyle(style, pattern.size() ? pattern.begin() : nullptr, static_cast<UINT32>(pattern.size()), out));
    };
    stroke(D2D1_CAP_STYLE_ROUND, {}, round_.put());
    stroke(D2D1_CAP_STYLE_FLAT, {3, 2}, dash_.put());
    stroke(D2D1_CAP_STYLE_FLAT, {1.6f, 1.3f}, dots_.put());
    stroke(D2D1_CAP_STYLE_FLAT, {.35f, 1.6f}, sleepers_.put());
}

wil::com_ptr<IDWriteTextLayout> Cartography::layout(const std::wstring& text, Caption kind, float size, float width) const {
    wil::com_ptr<IDWriteTextFormat> format;
    wil::com_ptr<IDWriteTextLayout> made;
    const int style = lettering(kind, 0, {}).format;
    THROW_IF_FAILED(dwrite_->CreateTextFormat(L"Segoe UI", nullptr, style == 1 ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
        style == 2 ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", format.put()));
    THROW_IF_FAILED(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
    if (width <= 0) { THROW_IF_FAILED(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP)); }
    THROW_IF_FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format.get(), width <= 0 ? 5000 : width, 200, made.put()));
    return made;
}

std::vector<Cartography::Name> Cartography::place(const Shapes& shapes, Tile source, int level) const {
    constexpr float wrap = 130;   // Where the name of a place breaks into two lines.
    const float side = 256 * std::exp2(static_cast<float>(level - source.z));
    std::vector<Name> names;
    Room taken{side};
    const auto measure = [&](const std::wstring& text, Caption kind, float size, float width) {
        DWRITE_TEXT_METRICS m{};
        THROW_IF_FAILED(layout(text, kind, size, width)->GetMetrics(&m));
        return D2D1_SIZE_F{std::ceil(m.widthIncludingTrailingWhitespace) + 1, m.height};
    };
    const auto keep = [&](std::wstring text, Caption kind, float size, const Box& box, D2D1_SIZE_F area) {
        taken.take(box);
        names.push_back({std::move(text), kind, size, box.x, box.y, area.width, area.height, box.angle});
    };
    const auto words = [](const Shapes::Text& text) { return text.local.empty() || text.kind == Caption::state ? text.name : text.name + L"\n" + text.local; };
    const auto at_point = [&](const Shapes::Text& text) { const auto p = shapes.points[text.first]; return D2D1_POINT_2F{p.x * side, p.y * side}; };

    std::vector<const Shapes::Text*> places, stations, lakes, streets, numbers;
    for (const auto& text : shapes.texts) {
        const auto type = lettering(text.kind, level, text.road);
        // Underground stops wait for the level after the main stations.
        if (level < type.from + (text.kind == Caption::station && text.rank >= 100) || level > type.to) { continue; }
        (text.kind == Caption::street ? streets : text.kind == Caption::number ? numbers : text.kind == Caption::lake ? lakes :
            text.kind == Caption::station || text.kind == Caption::stop ? stations : places).push_back(&text);
    }
    const auto important = [](const auto* a, const auto* b) { return std::tie(a->kind, a->rank, a->name) < std::tie(b->kind, b->rank, b->name); };
    std::ranges::sort(places, important);
    std::ranges::sort(stations, important);

    // Places reach over the edges of the tile, and the neighbor knows the same ones. A name yields
    // to every more important one it touches, shown or not, so both tiles decide alike.
    Room claimed{side};
    for (const auto* text : places) {
        const auto p = at_point(*text);
        if (p.x < -.6f * side || p.y < -.6f * side || p.x > 1.6f * side || p.y > 1.6f * side) { continue; }
        const auto shown = words(*text);
        const float size = lettering(text->kind, level, {}).size;
        const auto area = measure(shown, text->kind, size, wrap);
        const Box box{p.x, p.y, area.width / 2 + 5, area.height / 2 + 2, 0};
        const bool free = claimed.free(box);
        claimed.take(box);
        if (free) { keep(shown, text->kind, size, box, area); }
    }

    // The neighbor knows only the nearest stations. That is enough for their small marks to agree.
    constexpr float mark = 5.5f, crowd = 90;
    std::vector<std::pair<const Shapes::Text*, D2D1_POINT_2F>> marked;
    for (const auto* text : stations) {
        const auto p = at_point(*text);
        const Box box{p.x, p.y, mark, mark, 0};
        const bool again = std::ranges::any_of(marked, [&](const auto& other) {
            const float away = std::hypot(other.second.x - p.x, other.second.y - p.y);
            return away < 2 * mark || (other.first->name == text->name && away < crowd);
        });
        if (again || !taken.free(box)) { continue; }
        marked.emplace_back(text, p);
        taken.take(box);
        if (p.x > -mark && p.y > -mark && p.x < side + mark && p.y < side + mark) { names.push_back({{}, text->kind, 0, p.x, p.y, 2 * mark, 2 * mark, 0, true}); }
    }

    // Everything else has to fit inside the tile, so no neighbor needs to know about it.
    const auto inside = [&](const Box& box) {
        const float c = std::abs(std::cos(box.angle)), s = std::abs(std::sin(box.angle));
        const float w = box.w * c + box.h * s, h = box.w * s + box.h * c;
        return box.x - w >= 2 && box.y - h >= 2 && box.x + w <= side - 2 && box.y + h <= side - 2;
    };
    std::vector<std::tuple<const std::wstring*, float, float>> said;
    const auto repeated = [&](const std::wstring& name, float x, float y) {
        return std::ranges::any_of(said, [&](const auto& other) { return *std::get<0>(other) == name && std::hypot(std::get<1>(other) - x, std::get<2>(other) - y) < 420; });
    };
    for (const auto& [text, p] : marked) {
        if (repeated(text->name, p.x, p.y)) { continue; }
        const auto shown = words(*text);
        const float size = lettering(text->kind, level, {}).size;
        const auto area = measure(shown, text->kind, size, wrap);
        const float w = area.width / 2, h = area.height / 2;
        for (const D2D1_POINT_2F by : {D2D1_POINT_2F{0, h + 6}, {0, -h - 6}, {w + 9, 0}, {-w - 9, 0}}) {
            const Box box{p.x + by.x, p.y + by.y, w + 1, h - 1, 0};
            if (!inside(box) || !taken.free(box)) { continue; }
            said.emplace_back(&text->name, p.x, p.y);
            keep(shown, text->kind, size, box, area);
            break;
        }
    }
    for (const auto* text : lakes) {
        const auto p = shapes.points[text->first + text->count / 2];
        const float size = lettering(text->kind, level, {}).size;
        const auto area = measure(text->name, text->kind, size, wrap);
        const Box box{p.x * side, p.y * side, area.width / 2 + 5, area.height / 2 + 2, 0};
        // A pond too small for its name goes without.
        const bool wide = std::ranges::any_of(shapes.paths[at(Ink::water)], [&](const Shapes::Path& water) {
            const auto& b = water.box;
            return p.x >= b.left && p.x <= b.right && p.y >= b.top && p.y <= b.bottom && (b.right - b.left) * side > area.width * .7f && (b.bottom - b.top) * side > area.height;
        });
        if (wide && inside(box) && taken.free(box)) { keep(text->name, text->kind, size, box, area); }
    }

    std::vector<std::pair<const Shapes::Text*, float>> lines;
    for (const auto* text : streets) {
        float length{};
        for (auto i = text->first + 1; i < text->first + text->count; ++i) { length += std::hypot(shapes.points[i].x - shapes.points[i - 1].x, shapes.points[i].y - shapes.points[i - 1].y) * side; }
        // Skip measuring a name that cannot fit.
        if (length > static_cast<float>(text->name.size()) * lettering(text->kind, level, text->road).size * .33f) { lines.emplace_back(text, length); }
    }
    std::ranges::sort(lines, [](const auto& a, const auto& b) { return std::tie(a.first->rank, b.second, a.first->name) < std::tie(b.first->rank, a.second, b.first->name); });
    for (const auto& [text, length] : lines) {
        const auto line = std::span{shapes.points}.subspan(text->first, text->count);
        // A street that goes on in the next tile is named there too. Near their common edge only
        // one of the two may, chosen by the name so that both tiles know which.
        const auto crosses = [&](float D2D1_POINT_2F::* axis, bool far_edge) {
            return std::ranges::any_of(line, [&](const D2D1_POINT_2F& p) { return far_edge ? p.*axis >= 1 : p.*axis <= 0; });
        };
        const auto sign = std::hash<std::wstring>{}(text->name);
        const auto theirs = [&](int edge, bool far_edge) { return ((sign + static_cast<std::size_t>(edge)) % 2 == 0) == far_edge; };
        constexpr float apart = 170;
        const float left = crosses(&D2D1_POINT_2F::x, false) && theirs(source.x, false) ? apart : 0, right = crosses(&D2D1_POINT_2F::x, true) && theirs(source.x + 1, true) ? apart : 0;
        const float top = crosses(&D2D1_POINT_2F::y, false) && theirs(source.y, false) ? apart : 0, bottom = crosses(&D2D1_POINT_2F::y, true) && theirs(source.y + 1, true) ? apart : 0;
        // A small street in tight quarters may use smaller letters.
        const float normal = lettering(text->kind, level, text->road).size;
        for (const float size : {normal, text->road < Ink::tertiary ? normal * .88f : 0}) {
            if (!size) { break; }
            const auto area = measure(text->name, text->kind, size, 0);
            bool named{};
            for (const auto& spot : straights(line, side, area.width + 4, size * .3f)) {
                if (spot.x < left || spot.x > side - right || spot.y < top || spot.y > side - bottom) { continue; }
                const Box box{spot.x, spot.y, area.width / 2 + 3, area.height / 2 - 1.5f, spot.angle};
                if (!inside(box) || repeated(text->name, spot.x, spot.y) || !taken.free(box)) { continue; }
                said.emplace_back(&text->name, spot.x, spot.y);
                keep(text->name, text->kind, size, box, area);
                named = true;
            }
            if (named) { break; }
        }
    }
    // House numbers come by the thousand. Their digits are close enough to one width.
    for (const auto* text : numbers) {
        const auto p = at_point(*text);
        const float size = lettering(text->kind, level, {}).size;
        const D2D1_SIZE_F area{static_cast<float>(text->name.size()) * size * .56f + 1, size * 1.35f};
        const Box box{p.x, p.y, area.width / 2 + 2, area.height / 2 - 1, 0};
        if (inside(box) && taken.free(box)) { keep(text->name, text->kind, size, box, area); }
    }
    return names;
}

std::vector<unsigned char> Cartography::draw(const Shapes& shapes, std::span<const Name> names, Tile from, Tile picture, bool dark) const {
    constexpr float size = 256;
    const int by = picture.z - from.z, level = picture.z;
    const float side = size * static_cast<float>(1 << by);
    const float left = size * static_cast<float>(picture.x - (from.x << by)), top = size * static_cast<float>(picture.y - (from.y << by));

    const auto wic = wil::CoCreateInstance<IWICImagingFactory>(CLSID_WICImagingFactory);
    wil::com_ptr<IWICBitmap> bitmap;
    THROW_IF_FAILED(wic->CreateBitmap(256, 256, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.put()));
    wil::com_ptr<ID2D1RenderTarget> target;
    THROW_IF_FAILED(d2d_->CreateWicBitmapRenderTarget(bitmap.get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), target.put()));
    wil::com_ptr<ID2D1SolidColorBrush> brush;
    THROW_IF_FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0), brush.put()));
    const auto ink = [&](unsigned rgb, float alpha = 1) { brush->SetColor(D2D1::ColorF(rgb, alpha)); return brush.get(); };
    target->BeginDraw();
    target->Clear(D2D1::ColorF(dark ? 0x1C2226 : 0xF7F5F0));
    target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    // Only what reaches this tile. A city's shape tile holds sixty thousand points.
    const auto geometry = [&](Ink what, float margin, auto&& wanted) {
        wil::com_ptr<ID2D1PathGeometry> path;
        wil::com_ptr<ID2D1GeometrySink> sink;
        const float reach = margin / side;
        const D2D1_RECT_F view{left / side - reach, top / side - reach, (left + size) / side + reach, (top + size) / side + reach};
        const bool area = what < firstLine;
        std::vector<D2D1_POINT_2F> run;
        for (const auto& shape : shapes.paths[at(what)]) {
            if (shape.box.right < view.left || shape.box.left > view.right || shape.box.bottom < view.top || shape.box.top > view.bottom || !wanted(shape)) { continue; }
            if (!path) {
                THROW_IF_FAILED(static_cast<ID2D1Factory*>(d2d_.get())->CreatePathGeometry(path.put()));
                THROW_IF_FAILED(path->Open(sink.put()));
                sink->SetFillMode(D2D1_FILL_MODE_WINDING);
            }
            run.clear();
            for (const auto& p : std::span{shapes.points}.subspan(shape.first, shape.count)) { run.push_back({p.x * side - left, p.y * side - top}); }
            sink->BeginFigure(run.front(), area ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLines(run.data() + 1, static_cast<UINT32>(run.size() - 1));
            sink->EndFigure(area ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        }
        if (sink) { THROW_IF_FAILED(sink->Close()); }
        return path;
    };
    const auto all = [](const Shapes::Path&) { return true; };
    const auto fill = [&](unsigned light, unsigned night) { return dark ? night : light; };

    for (std::size_t i = 0; i < at(firstLine); ++i) {
        const auto& style = styles[i];
        if (level < style.from) { continue; }
        if (const auto path = geometry(static_cast<Ink>(i), 2, all)) {
            target->FillGeometry(path.get(), ink(fill(style.light, style.dark)));
            if (style.edge) { target->DrawGeometry(path.get(), ink(fill(style.edge, style.darkEdge)), level > 16 ? 1.f : .6f); }
        }
    }
    for (const auto what : {Ink::stream, Ink::river, Ink::ferry, Ink::taxiway, Ink::runway, Ink::track, Ink::path}) {
        const auto& style = styles[at(what)];
        if (level < style.from) { continue; }
        const float width = line_width(what, level);
        const bool broken = what == Ink::path || what == Ink::track || what == Ink::ferry;
        if (const auto path = geometry(what, width, all)) { target->DrawGeometry(path.get(), ink(fill(style.light, style.dark)), width, broken ? dots_.get() : round_.get()); }
    }
    // Every edge before any road, so that crossings open into one another.
    constexpr std::array ways{Ink::service, Ink::minor, Ink::tertiary, Ink::secondary, Ink::primary, Ink::trunk, Ink::motorway};
    const auto pass = [&](bool tunnels, bool edges) {
        for (const auto what : ways) {
            const auto& style = styles[at(what)];
            if (level < style.from) { continue; }
            for (const bool ramp : {true, false}) {
                const float width = line_width(what, level) * (ramp ? .6f : 1);
                if (edges && width < 2.2f) { continue; }
                const auto path = geometry(what, width + 3, [&](const Shapes::Path& p) { return p.tunnel == tunnels && p.ramp == ramp; });
                if (!path) { continue; }
                if (edges) { target->DrawGeometry(path.get(), ink(fill(style.edge, style.darkEdge), tunnels ? .6f : 1), width + (width > 8 ? 2.f : 1.5f), tunnels ? dash_.get() : round_.get()); }
                else {
                    // Without an edge, a white road needs a color of its own to show on the land.
                    const bool bare = width < 2.2f && what <= Ink::tertiary;
                    target->DrawGeometry(path.get(), ink(bare ? fill(0xDFD9CF, 0x3F4A52) : fill(style.light, style.dark), tunnels ? .55f : 1), width, round_.get());
                }
            }
        }
    };
    for (const bool tunnels : {true, false}) { pass(tunnels, true); pass(tunnels, false); }
    if (level >= styles[at(Ink::rail)].from) {
        const float width = line_width(Ink::rail, level);
        if (const auto path = geometry(Ink::rail, 6, all)) {
            target->DrawGeometry(path.get(), ink(fill(styles[at(Ink::rail)].light, styles[at(Ink::rail)].dark), level < 15 ? .8f : 1), level < 17 ? 1.f : width * .6f, round_.get());
            if (level > 16) { target->DrawGeometry(path.get(), brush.get(), width * 2, sleepers_.get()); }
        }
    }
    for (const auto what : {Ink::region, Ink::country}) {
        if (level < styles[at(what)].from) { continue; }
        if (const auto path = geometry(what, 4, all)) { target->DrawGeometry(path.get(), ink(fill(styles[at(what)].light, styles[at(what)].dark)), line_width(what, level), what == Ink::region ? dash_.get() : round_.get()); }
    }

    for (const auto& name : names) {
        const float reach = std::hypot(name.width, name.height) / 2 + 3, x = name.x - left, y = name.y - top;
        if (x + reach < 0 || y + reach < 0 || x - reach > size || y - reach > size) { continue; }
        const auto type = lettering(name.kind, level, Ink::minor);
        if (name.dot) {
            target->FillEllipse({{x, y}, 5.5f, 5.5f}, ink(dark ? 0x1C2226 : 0xFFFFFF));
            target->FillEllipse({{x, y}, 4, 4}, ink(fill(type.light, type.dark)));
            continue;
        }
        const auto text = layout(name.text, name.kind, name.size, 0);
        THROW_IF_FAILED(text->SetMaxWidth(name.width));
        if (name.kind < Caption::lake) { THROW_IF_FAILED(text->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP)); }
        target->SetTransform(D2D1::Matrix3x2F::Rotation(name.angle * 180 / std::numbers::pi_v<float>, {x, y}));
        const D2D1_POINT_2F corner{x - name.width / 2, y - name.height / 2};
        // A halo in the color of the land keeps the letters clear of what they cross.
        const float halo = name.kind == Caption::number ? .8f : 1.3f;
        ink(dark ? 0x1C2226 : 0xFFFFFF, .85f);
        for (int i = 0; i < 8; ++i) {
            const float turn = static_cast<float>(i) * std::numbers::pi_v<float> / 4;
            target->DrawTextLayout({corner.x + halo * std::cos(turn), corner.y + halo * std::sin(turn)}, text.get(), brush.get());
        }
        target->DrawTextLayout(corner, text.get(), ink(fill(type.light, type.dark)));
        target->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    target->SetTransform(D2D1::Matrix3x2F::Identity());
    THROW_IF_FAILED(target->EndDraw());
    std::vector<unsigned char> pixels(256 * 256 * 4);
    THROW_IF_FAILED(bitmap->CopyPixels(nullptr, 1024, static_cast<UINT>(pixels.size()), pixels.data()));
    return pixels;
}
}
