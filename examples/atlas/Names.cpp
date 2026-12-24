#include "Names.hpp"
#include <compressapi.h>
#include <wil/resource.h>
#include <wil/result.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <execution>
#include <limits>
#include <map>
#include <numbers>

namespace atlas {
namespace {
constexpr char mark[]{'A', 'N', 'M', '1'};
constexpr std::uint32_t most = 50'000'000;   // Of anything in a file, to stop at damage.
constexpr double degree = 111.32;            // Kilometers along a meridian.

std::string narrow(std::wstring_view wide) {
    if (wide.empty()) { return {}; }
    const int count = static_cast<int>(wide.size()), size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, nullptr, 0, nullptr, nullptr);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), count, bytes.data(), size, nullptr, nullptr);
    return bytes;
}
std::wstring widen(std::string_view bytes) {
    if (bytes.empty()) { return {}; }
    std::wstring wide(bytes.size(), L'\0');
    wide.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), static_cast<int>(wide.size()))));
    return wide;
}
std::vector<std::uint32_t> lines(std::string_view text) {
    std::vector<std::uint32_t> starts{0};
    for (auto at = text.find('\n'); at != text.npos; at = text.find('\n', at + 1)) { starts.push_back(static_cast<std::uint32_t>(at + 1)); }
    return starts;
}
bool letter(char c) { return static_cast<unsigned char>(c) >= 128 || std::isalnum(static_cast<unsigned char>(c)); }
// Chinese and Japanese have no gaps between words, so any place in a name will do.
bool gapless(std::string_view wanted) { return static_cast<unsigned char>(wanted[0]) >= 0xE3; }

class Writer {
public:
    void number(std::uint32_t v) { for (int i = 0; i < 4; ++i) { bytes.push_back(static_cast<unsigned char>(v >> 8 * i)); } }
    void block(std::span<const unsigned char> plain) { const auto small_ = pack(plain); number(static_cast<std::uint32_t>(small_.size())); bytes.insert(bytes.end(), small_.begin(), small_.end()); }
    std::vector<unsigned char> bytes;
};
class Reader {
public:
    explicit Reader(std::span<const unsigned char> bytes) : bytes_(bytes) {}
    std::uint32_t number() {
        THROW_HR_IF(E_UNEXPECTED, bytes_.size() < 4);
        std::uint32_t v{};
        std::memcpy(&v, bytes_.data(), 4);
        bytes_ = bytes_.subspan(4);
        return v;
    }
    std::vector<unsigned char> block() {
        const auto size = number();
        THROW_HR_IF(E_UNEXPECTED, size > bytes_.size());
        auto plain = size ? unpack(bytes_.first(size)) : std::vector<unsigned char>{};
        bytes_ = bytes_.subspan(size);
        return plain;
    }
private:
    std::span<const unsigned char> bytes_;
};
}

std::string fold(std::wstring_view text) {
    if (text.empty()) { return {}; }
    std::wstring split(text.size() * 2 + 32, L'\0');
    for (;;) {
        const int length = NormalizeString(NormalizationKD, text.data(), static_cast<int>(text.size()), split.data(), static_cast<int>(split.size()));
        if (length > 0) { split.resize(static_cast<std::size_t>(length)); break; }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) { return {}; }
        split.resize(split.size() * 2);
    }
    std::wstring plain;
    plain.reserve(split.size());
    for (const auto c : split) {
        if ((c >= 0x300 && c <= 0x36F) || c == L'\'' || c == 0x2019) { continue; }
        if (c == 0xDF) { plain += L"ss"; } else { plain += c; }
    }
    if (plain.empty()) { return {}; }
    split.resize(plain.size());
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, plain.data(), static_cast<int>(plain.size()), split.data(), static_cast<int>(split.size()), nullptr, nullptr, 0);
    return narrow(split);
}

bool searchable(std::string_view wanted) { return wanted.size() >= 2 && (gapless(wanted) || static_cast<unsigned char>(wanted[0]) < 128 || wanted.size() >= 4); }

std::optional<int> match(std::string_view name, std::string_view wanted) {
    if (wanted.empty()) { return {}; }
    for (auto at = name.find(wanted); at != name.npos; at = name.find(wanted, at + 1)) {
        if (!at) { return wanted.size() == name.size() ? 0 : 1; }
        if (!letter(name[at - 1]) || gapless(wanted)) { return 2; }
    }
    return {};
}

namespace {
constexpr std::array fits{3., 1.5, 0.};
constexpr double fading = .7, nearby = 20;   // Kilometers.
}
float rate(int match, double people, double kilometers) {
    return static_cast<float>(fits[static_cast<std::size_t>(match)] + std::log2(people + 200) - fading * std::log2(1 + kilometers / nearby));
}

std::vector<unsigned char> pack(std::span<const unsigned char> bytes) {
    if (bytes.empty()) { return {}; }
    COMPRESSOR_HANDLE press{};
    THROW_IF_WIN32_BOOL_FALSE(CreateCompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &press));
    const auto close = wil::scope_exit([&] { CloseCompressor(press); });
    SIZE_T size{};
    Compress(press, bytes.data(), bytes.size(), nullptr, 0, &size);
    std::vector<unsigned char> packed(size);
    THROW_IF_WIN32_BOOL_FALSE(Compress(press, bytes.data(), bytes.size(), packed.data(), packed.size(), &size));
    packed.resize(size);
    return packed;
}

std::vector<unsigned char> unpack(std::span<const unsigned char> packed) {
    DECOMPRESSOR_HANDLE press{};
    if (packed.empty() || !CreateDecompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &press)) { return {}; }
    const auto close = wil::scope_exit([&] { CloseDecompressor(press); });
    SIZE_T size{};
    Decompress(press, packed.data(), packed.size(), nullptr, 0, &size);
    if (!size || size > (256u << 20)) { return {}; }
    std::vector<unsigned char> bytes(size);
    if (!Decompress(press, packed.data(), packed.size(), bytes.data(), bytes.size(), &size)) { return {}; }
    bytes.resize(size);
    return bytes;
}

// ---- The file: a mark, seven numbers, then blocks of shared letters, names, counts, positions,
// people, and the regions with their two bytes for each entry.

std::vector<unsigned char> Names::write(std::vector<Entry> entries, int parts) {
    std::erase_if(entries, [](const Entry& e) { return e.name.empty() || e.name.size() > 250 || e.name.contains(L'\n'); });
    std::vector<std::pair<std::string, std::size_t>> order;
    for (std::size_t i = 0; i < entries.size(); ++i) { order.emplace_back(narrow(entries[i].name), i); }
    std::ranges::sort(order);
    std::map<std::string, std::uint16_t> regions;
    for (const auto& e : entries) { regions[e.region]; }
    THROW_HR_IF(E_INVALIDARG, regions.size() > 65535);
    std::uint16_t next{};
    for (auto& [name, index] : regions) { index = next++; }

    const auto x = [&](const Entry& e) { return static_cast<std::uint32_t>(std::lround((std::clamp(e.longitude, -180., 180.) + 180) * parts)); };
    const auto y = [&](const Entry& e) { return static_cast<std::uint32_t>(std::lround((90 - std::clamp(e.latitude, -90., 90.)) * parts)); };
    std::uint32_t left = ~0u, top = ~0u, right{}, bottom{};
    for (const auto& e : entries) { left = std::min(left, x(e)); right = std::max(right, x(e)); top = std::min(top, y(e)); bottom = std::max(bottom, y(e)); }
    if (entries.empty()) { left = top = 0; }
    const int bitsX = std::bit_width(right - left), bitsY = std::bit_width(bottom - top);

    std::vector<unsigned char> shared, letters, counts, spots, people, low, high;
    std::uint64_t pool{};
    int held{};
    const auto put = [&](std::uint32_t value, int bits) {
        pool |= static_cast<std::uint64_t>(value) << held;
        for (held += bits; held >= 8; held -= 8, pool >>= 8) { spots.push_back(static_cast<unsigned char>(pool)); }
    };
    bool peopled{};
    std::string_view last;
    std::uint32_t distinct{};
    for (std::size_t i = 0; i < order.size();) {
        const std::string_view name = order[i].first;
        auto end = i;
        while (end < order.size() && order[end].first == name) { ++end; }
        const auto same = std::min<std::size_t>(255, static_cast<std::size_t>(std::ranges::mismatch(name, last).in1 - name.begin()));
        shared.push_back(static_cast<unsigned char>(same));
        letters.insert(letters.end(), name.begin() + static_cast<std::ptrdiff_t>(same), name.end());
        letters.push_back('\n');
        auto rest = static_cast<std::uint32_t>(end - i);
        for (; rest > 127; rest >>= 7) { counts.push_back(static_cast<unsigned char>(rest | 128)); }
        counts.push_back(static_cast<unsigned char>(rest));
        last = name;
        ++distinct;
        for (; i < end; ++i) {
            const auto& e = entries[order[i].second];
            put(x(e) - left, bitsX);
            put(y(e) - top, bitsY);
            people.push_back(static_cast<unsigned char>(std::clamp(std::lround(std::log2(e.people + 1) * 4), 0l, 255l)));
            peopled = peopled || e.people > 0;
            low.push_back(static_cast<unsigned char>(regions[e.region]));
            high.push_back(static_cast<unsigned char>(regions[e.region] >> 8));
        }
    }
    put(0, 7);
    std::string titles;
    for (const auto& [name, index] : regions) { titles += name + "\n"; }

    Writer out;
    out.bytes.assign(std::begin(mark), std::end(mark));
    for (const auto v : {static_cast<std::uint32_t>(order.size()), distinct, static_cast<std::uint32_t>(parts), left, top, static_cast<std::uint32_t>(bitsX), static_cast<std::uint32_t>(bitsY)}) { out.number(v); }
    out.block(shared);
    out.block(letters);
    out.block(counts);
    out.block(spots);
    out.block(peopled ? people : std::vector<unsigned char>{});
    out.block({reinterpret_cast<const unsigned char*>(titles.data()), titles.size()});
    out.block(low);
    out.block(high);
    return std::move(out.bytes);
}

std::shared_ptr<const Names> Names::read(std::span<const unsigned char> bytes) try {
    if (bytes.size() < sizeof(mark) || !std::ranges::equal(bytes.first(sizeof(mark)), mark, [](unsigned char a, char b) { return a == static_cast<unsigned char>(b); })) { return {}; }
    Reader in{bytes.subspan(sizeof(mark))};
    const auto made = std::make_shared<Names>();
    auto& n = *made;
    const auto check = [](bool fine) { THROW_HR_IF(E_UNEXPECTED, !fine); };
    n.count_ = in.number();
    const auto distinct = in.number(), parts = in.number();
    n.left_ = in.number();
    n.top_ = in.number();
    const auto bitsX = in.number(), bitsY = in.number();
    check(n.count_ <= most && distinct <= n.count_ && parts && parts <= 1'000'000 && bitsX <= 30 && bitsY <= 30 && n.left_ < 1u << 30 && n.top_ < 1u << 30);
    n.parts_ = static_cast<int>(parts);
    n.bitsX_ = static_cast<int>(bitsX);
    n.bitsY_ = static_cast<int>(bitsY);

    const auto shared = in.block(), letters = in.block(), counts = in.block();
    check(shared.size() == distinct);
    n.names_.reserve(letters.size() * 2);
    std::vector<std::uint32_t> starts{0};
    starts.reserve(distinct + std::size_t{1});
    const auto* at = letters.data();
    const auto* const end = at + letters.size();
    for (std::uint32_t i = 0; i < distinct; ++i) {
        const auto* stop = std::find(at, end, static_cast<unsigned char>('\n'));
        const auto before = i ? starts[i - 1] : 0;
        check(stop != end && shared[i] <= (i ? starts[i] - before - 1 : 0) && n.names_.size() < 1u << 30);
        for (std::size_t c = 0; c < shared[i]; ++c) { n.names_ += n.names_[before + c]; }
        n.names_.append(at, stop + 1);
        starts.push_back(static_cast<std::uint32_t>(n.names_.size()));
        at = stop + 1;
    }
    n.lines_ = Runs{std::move(starts), 8};
    std::vector<std::uint32_t> first;
    first.reserve(distinct + std::size_t{1});
    std::uint64_t total{};
    std::size_t c{};
    for (std::uint32_t i = 0; i < distinct; ++i) {
        first.push_back(static_cast<std::uint32_t>(total));
        std::uint64_t value{};
        for (int shift = 0;; shift += 7) {
            check(c < counts.size() && shift < 35);
            value |= static_cast<std::uint64_t>(counts[c] & 127) << shift;
            if (counts[c++] < 128) { break; }
        }
        total += value;
        check(value && total <= n.count_);
    }
    check(total == n.count_);
    first.push_back(n.count_);
    n.first_ = Runs{std::move(first), 5};

    n.spots_ = in.block();
    check(n.spots_.size() * 8 >= std::uint64_t{n.count_} * (bitsX + bitsY));
    n.spots_.resize(n.spots_.size() + 8);   // Every position can be read as eight bytes.
    n.people_ = in.block();
    check(n.people_.empty() || n.people_.size() == n.count_);
    const auto titles = in.block(), low = in.block(), high = in.block();
    check(low.size() == n.count_ && high.size() == n.count_);
    const std::string_view text{reinterpret_cast<const char*>(titles.data()), titles.size()};
    const auto titled = lines(text);
    for (std::size_t i = 0; i + 1 < titled.size(); ++i) { n.regions_.emplace_back(text.substr(titled[i], titled[i + 1] - titled[i] - 1)); }
    if (n.regions_.size() != 1) { n.region_.resize(n.count_); }
    for (std::uint32_t i = 0; i < n.count_; ++i) {
        const auto region = static_cast<std::uint16_t>(low[i] | high[i] << 8);
        check(region < n.regions_.size());
        if (!n.region_.empty()) { n.region_[i] = region; }
    }

    n.names_.shrink_to_fit();
    n.folded_ = fold(widen(n.names_));
    n.foldedLines_ = Runs{lines(n.folded_), 8};
    check(n.foldedLines_.size() == distinct);
    n.sort_words();
    n.sort_places();
    return made;
} catch (...) { LOG_CAUGHT_EXCEPTION(); return {}; }

// ---- Looking things up

double Names::people(std::uint32_t entry) const {
    static const auto steps = [] {
        std::array<float, 256> s{};
        for (std::size_t i = 0; i < s.size(); ++i) { s[i] = static_cast<float>(std::exp2(static_cast<double>(i) / 4) - 1); }
        return s;
    }();
    return people_.empty() ? 0 : steps[people_[entry]];
}

Names::Spot Names::spot(std::uint32_t entry) const {
    const auto bit = std::uint64_t{entry} * static_cast<unsigned>(bitsX_ + bitsY_);
    std::uint64_t word{};
    std::memcpy(&word, spots_.data() + bit / 8, 8);
    word >>= bit % 8;   // At most 7 + 60 bits; the last few come from the byte after.
    if (const auto past = 64 - bit % 8; past < static_cast<unsigned>(bitsX_ + bitsY_)) { word |= std::uint64_t{spots_[bit / 8 + 8]} << past; }
    const auto low = static_cast<std::uint32_t>(word & ((std::uint64_t{1} << bitsX_) - 1));
    return {left_ + low, top_ + static_cast<std::uint32_t>(word >> bitsX_ & ((std::uint64_t{1} << bitsY_) - 1))};
}

double Names::kilometers(std::uint32_t entry, double latitude, double longitude, double narrow) const {
    const auto s = spot(entry);
    double across = std::abs(static_cast<double>(s.x) / parts_ - 180 - longitude);
    if (across > 180) { across = 360 - across; }
    across *= narrow;
    const double along = 90 - static_cast<double>(s.y) / parts_ - latitude;
    return std::sqrt(across * across + along * along) * degree;
}

Names::Entry Names::operator[](std::uint32_t entry) const {
    const auto name = first_.at(entry);
    const auto s = spot(entry);
    return {widen(std::string_view{names_}.substr(lines_[name], lines_[name + 1] - lines_[name] - 1)), 90 - static_cast<double>(s.y) / parts_, static_cast<double>(s.x) / parts_ - 180,
        people(entry), regions_[region_.empty() ? 0 : region_[entry]]};
}

Names::Runs::Runs(std::vector<std::uint32_t> starts, int shift) : starts_(std::move(starts)), shift_(shift) {
    std::uint32_t run{};
    for (std::uint64_t at = 0; at < starts_.back(); at += std::uint64_t{1} << shift) {
        while (starts_[run + 1] <= at) { ++run; }
        shortcuts_.push_back(run);
    }
}

// ---- The two orders

void Names::sort_words() {
    // The first eight letters decide nearly all comparisons, as one number.
    struct Word { std::uint64_t start; std::uint32_t at; };
    std::vector<Word> heads, words;
    const std::string_view text{folded_};
    for (std::uint32_t i = 0; i < text.size(); ++i) {
        const bool head = !i || text[i - 1] == '\n';
        if (text[i] == '\n' || text[i] == ' ' || (!head && letter(text[i - 1]) && !gapless(text.substr(i)))) { continue; }
        std::uint64_t start{};
        for (std::uint32_t c = 0; c < 8 && text[i + c] != '\n'; ++c) { start |= std::uint64_t{static_cast<unsigned char>(text[i + c])} << (56 - 8 * c); }
        (head ? heads : words).push_back({start, i});
    }
    const auto order = [&](std::vector<Word>& from, std::vector<std::uint32_t>& to) {
        std::sort(std::execution::par, from.begin(), from.end(), [&](const Word& a, const Word& b) {
            return a.start != b.start ? a.start < b.start : text.substr(a.at, text.find('\n', a.at) - a.at) < text.substr(b.at, text.find('\n', b.at) - b.at);
        });
        to.reserve(from.size());
        for (const auto& word : from) { to.push_back(word.at); }
    };
    order(heads, heads_);
    order(words, words_);
}

void Names::sort_places() {
    std::vector<std::uint64_t> keys(count_);
    const int index = std::bit_width(count_);
    if (!people_.empty()) {
        for (std::uint32_t i = 0; i < count_; ++i) { const auto s = spot(i); keys[i] = std::uint64_t{s.y * 4 / static_cast<std::uint32_t>(parts_)} << 54 | std::uint64_t{s.x} << index | i; }
    } else {
        // Every other bit from each axis. The last ones have to go when they and the entry need more than 64.
        coarse_ = std::max(0, std::max(bitsX_, bitsY_) - (64 - index) / 2);
        const auto spread = [](std::uint64_t v) {
            for (const auto& [shift, mask] : {std::pair{16, 0x0000FFFF0000FFFFull}, {8, 0x00FF00FF00FF00FFull}, {4, 0x0F0F0F0F0F0F0F0Full}, {2, 0x3333333333333333ull}, {1, 0x5555555555555555ull}}) { v = (v | v << shift) & mask; }
            return v;
        };
        for (std::uint32_t i = 0; i < count_; ++i) { const auto s = spot(i); keys[i] = (spread((s.y - top_) >> coarse_) << 1 | spread((s.x - left_) >> coarse_)) << index | i; }
    }
    std::sort(std::execution::par, keys.begin(), keys.end());
    auto& sorted = people_.empty() ? near_ : bands_;
    sorted.reserve(count_);
    for (const auto key : keys) { sorted.push_back(static_cast<std::uint32_t>(key & ((std::uint64_t{1} << index) - 1))); }
}

// ---- The search

std::span<const std::uint32_t> Names::range(const std::vector<std::uint32_t>& sorted, std::string_view wanted) const {
    const auto start = [&](std::uint32_t at) { return std::string_view{folded_}.substr(at, wanted.size()); };
    return {std::ranges::lower_bound(sorted, wanted, {}, start), std::ranges::upper_bound(sorted, wanted, {}, start)};
}

// Visits entries from near to far, a square of the map at a time, up to a distance that may shrink
// on the way.
template<class Visit> void Names::walk(double latitude, double longitude, double narrow, const double& reach, Visit&& visit) const {
    struct Square { double away; std::uint32_t x, y, begin, end; int bits; };
    const auto farther = [](const Square& a, const Square& b) { return a.away > b.away; };
    std::vector<Square> squares;
    const auto add = [&](std::uint32_t x, std::uint32_t y, int bits, std::uint32_t begin, std::uint32_t end) {
        if (begin == end) { return; }
        const double side = static_cast<double>(1u << bits) / parts_, west = static_cast<double>(left_ + x) / parts_ - 180, north = 90 - static_cast<double>(top_ + y) / parts_;
        double across = std::numeric_limits<double>::max();
        for (const double turn : {-360., 0., 360.}) { across = std::min(across, std::abs(longitude + turn - std::clamp(longitude + turn, west, west + side))); }
        const double along = latitude - std::clamp(latitude, north - side, north);
        squares.push_back({std::hypot(across * narrow, along) * degree, x, y, begin, end, bits});
        std::ranges::push_heap(squares, farther);
    };
    add(0, 0, std::max(bitsX_, bitsY_), 0, count_);
    while (!squares.empty() && squares.front().away <= reach) {
        std::ranges::pop_heap(squares, farther);
        const auto s = squares.back();
        squares.pop_back();
        if (s.end - s.begin <= 24 || s.bits <= coarse_) {
            for (auto i = s.begin; i < s.end; ++i) { visit(near_[i]); }
            continue;
        }
        // Its four quarters follow each other on the curve.
        const int bits = s.bits - 1;
        auto begin = s.begin;
        for (std::uint32_t quarter = 0; quarter < 4; ++quarter) {
            const auto end = quarter == 3 ? s.end : static_cast<std::uint32_t>(std::partition_point(near_.begin() + begin, near_.begin() + s.end, [&](std::uint32_t entry) {
                const auto p = spot(entry);
                return ((p.y - top_) >> bits & 1) * 2 + ((p.x - left_) >> bits & 1) <= quarter;
            }) - near_.begin());
            add(s.x + ((quarter & 1) << bits), s.y + ((quarter >> 1) << bits), bits, begin, end);
            begin = end;
        }
    }
}

std::vector<Names::Hit> Names::search(std::string_view wanted, Point from, std::size_t limit) const {
    std::vector<Hit> hits;   // A heap with the worst of the best on top.
    if (wanted.empty() || !limit) { return hits; }
    const double lat = latitude(from.y), lon = from.x - 180, narrow = std::cos(lat * std::numbers::pi / 180);
    // Once enough are found, a street farther away than this is no better, for each way to match.
    std::array<double, 3> reach;
    reach.fill(std::numeric_limits<double>::max());
    double farthest = reach[0];
    std::array<bool, 3> common{};   // The ways that too many names match, left to the walk.
    const auto consider = [&](std::size_t way, std::uint32_t entry) {
        const double away = kilometers(entry, lat, lon, narrow);
        if (people_.empty() && away > reach[way]) { return; }
        const Hit hit{rate(static_cast<int>(way), people_.empty() ? streetPeople : people(entry), away), entry};
        if (hits.size() == limit) {
            if (hit.score <= hits.front().score) { return; }
            std::ranges::pop_heap(hits, std::ranges::greater{}, &Hit::score);
            hits.pop_back();
        }
        hits.push_back(hit);
        std::ranges::push_heap(hits, std::ranges::greater{}, &Hit::score);
        if (hits.size() < limit) { return; }
        farthest = 0;
        for (std::size_t i = 0; i < reach.size(); ++i) {
            reach[i] = nearby * (std::exp2((fits[i] + std::log2(streetPeople + 200) - hits.front().score) / fading) - 1);
            if (common[i]) { farthest = std::max(farthest, reach[i]); }
        }
    };
    const auto consider_all = [&](std::size_t way, std::size_t name) { for (auto i = first_[name]; i < first_[name + 1]; ++i) { consider(way, i); } };

    // The walk is quicker once one name in a hundred matches.
    const auto few = std::max<std::size_t>(4000, foldedLines_.size() / 100);
    const auto heads = range(heads_, wanted), words = range(words_, wanted);
    common = {false, people_.empty() && heads.size() > few, people_.empty() && words.size() > few};
    // A name that is the whole query ends right after it, so it comes first.
    const auto whole = [&](std::uint32_t at) { return folded_[at + wanted.size()] == '\n'; };
    for (const auto at : heads) {
        const bool exact = whole(at);
        if (!exact && common[1]) { break; }
        consider_all(exact ? 0 : 1, foldedLines_.at(at));
    }
    if (!common[2]) {
        for (const auto at : words) {
            const auto name = foldedLines_.at(at);
            // Not again for a word that is in it twice.
            if (match(line(name).substr(0, at - foldedLines_[name] + wanted.size() - 1), wanted)) { continue; }
            consider_all(2, name);
        }
    }
    if (common[1] || common[2]) {
        walk(lat, lon, narrow, farthest, [&](std::uint32_t entry) {
            const auto way = match(line(first_.at(entry)), wanted);
            if (way && common[static_cast<std::size_t>(*way)]) { consider(static_cast<std::size_t>(*way), entry); }
        });
    }
    std::ranges::sort_heap(hits, std::ranges::greater{}, &Hit::score);
    return hits;
}

std::optional<std::uint32_t> Names::around(Point from) const {
    constexpr double reach = .27;   // Degrees, thirty kilometers.
    const double lat = latitude(from.y), lon = from.x - 180, narrow = std::max(.05, std::cos(lat * std::numbers::pi / 180));
    const auto band = [&](std::uint32_t entry) { return static_cast<int>(spot(entry).y * 4 / static_cast<std::uint32_t>(parts_)); };
    const auto east = [&](std::uint32_t entry) { return static_cast<double>(spot(entry).x) / parts_ - 180; };
    std::optional<std::uint32_t> best;
    double closest = 12;   // In radii of a town.
    if (bands_.empty()) { return best; }
    for (int b = static_cast<int>((90 - lat - reach) * 4); b <= static_cast<int>((90 - lat + reach) * 4); ++b) {
        for (const double turn : {-360., 0., 360.}) {
            const double west = lon + turn - reach / narrow, end = lon + turn + reach / narrow;
            if (end < -180 || west > 180) { continue; }
            auto at = std::ranges::partition_point(bands_, [&](std::uint32_t entry) { const int there = band(entry); return there < b || (there == b && east(entry) < west); });
            for (; at != bands_.end() && band(*at) == b && east(*at) <= end; ++at) {
                const double away = kilometers(*at, lat, lon, narrow);
                const double radius = .3 + std::sqrt(people(*at) / 12000);   // Four thousand people to a square kilometer.
                if (away < 30 && away / radius < closest) { closest = away / radius; best = *at; }
            }
        }
    }
    return best;
}
}
