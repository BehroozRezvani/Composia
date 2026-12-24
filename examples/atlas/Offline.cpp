#include "Offline.hpp"
#include "Trip.hpp"
#include <compressapi.h>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <numbers>

namespace atlas {
namespace {
constexpr int closest = 14;
constexpr int month = 30 * 24 * 60 * 60;
constexpr auto forget = "DELETE FROM members WHERE area NOT IN (SELECT id FROM areas)";

struct Finish { void operator()(sqlite3_stmt* s) const noexcept { sqlite3_finalize(s); } };

// One prepared statement. Failures throw, except for reading rows to the end.
class Query {
public:
    Query(sqlite3* db, const char* sql) {
        sqlite3_stmt* made{};
        if (sqlite3_prepare_v2(db, sql, -1, &made, nullptr) != SQLITE_OK) { throw std::runtime_error(sqlite3_errmsg(db)); }
        statement_.reset(made);
    }
    template<class... Values> Query& with(const Values&... values) { int i = 0; (bind(++i, values), ...); return *this; }
    bool row() {
        const int result = sqlite3_step(statement_.get());
        if (result != SQLITE_ROW && result != SQLITE_DONE) { throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(statement_.get()))); }
        return result == SQLITE_ROW;
    }
    void run() { while (row()) {} sqlite3_reset(statement_.get()); }
    [[nodiscard]] std::int64_t number(int column) const { return sqlite3_column_int64(statement_.get(), column); }
    [[nodiscard]] double real(int column) const { return sqlite3_column_double(statement_.get(), column); }
    [[nodiscard]] std::wstring text(int column) const {
        const auto* text = static_cast<const wchar_t*>(sqlite3_column_text16(statement_.get(), column));
        return text ? std::wstring{text, static_cast<std::size_t>(sqlite3_column_bytes16(statement_.get(), column)) / sizeof(wchar_t)} : std::wstring{};
    }
    [[nodiscard]] std::span<const unsigned char> blob(int column) const {
        const auto* bytes = static_cast<const unsigned char*>(sqlite3_column_blob(statement_.get(), column));
        return {bytes, bytes ? static_cast<std::size_t>(sqlite3_column_bytes(statement_.get(), column)) : 0};
    }
private:
    void bind(int i, double v) { sqlite3_bind_double(statement_.get(), i, v); }
    void bind(int i, std::int64_t v) { sqlite3_bind_int64(statement_.get(), i, v); }
    void bind(int i, int v) { sqlite3_bind_int(statement_.get(), i, v); }
    void bind(int i, const std::wstring& v) { sqlite3_bind_text16(statement_.get(), i, v.data(), static_cast<int>(v.size() * sizeof(wchar_t)), SQLITE_TRANSIENT); }
    void bind(int i, const std::vector<unsigned char>& v) { sqlite3_bind_blob(statement_.get(), i, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT); }
    std::unique_ptr<sqlite3_stmt, Finish> statement_;
};

void run(sqlite3* db, const char* sql) {
    if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) { throw std::runtime_error(sqlite3_errmsg(db)); }
}
// Undoes what was not committed.
class Change {
public:
    explicit Change(sqlite3* db) : db_(db) { run(db, "BEGIN IMMEDIATE"); }
    ~Change() { if (db_) { sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr); } }
    void commit() { run(db_, "COMMIT"); db_ = nullptr; }
    Change(const Change&) = delete;
    Change& operator=(const Change&) = delete;
private:
    sqlite3* db_;
};

std::vector<unsigned char> pack(std::span<const unsigned char> bytes) {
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
    if (!size || size > (64u << 20)) { return {}; }
    std::vector<unsigned char> bytes(size);
    if (!Decompress(press, packed.data(), packed.size(), bytes.data(), bytes.size(), &size)) { return {}; }
    bytes.resize(size);
    return bytes;
}

// Small letters without accents, so that "strasse" and "Cafe" find what they mean.
std::wstring fold(std::wstring_view text) {
    if (text.empty()) { return {}; }
    std::wstring split(text.size() * 3 + 16, L'\0');
    const int length = NormalizeString(NormalizationKD, text.data(), static_cast<int>(text.size()), split.data(), static_cast<int>(split.size()));
    split.resize(length > 0 ? static_cast<std::size_t>(length) : 0);
    std::erase_if(split, [](wchar_t c) { return (c >= 0x300 && c <= 0x36F) || c == L'\'' || c == 0x2019; });
    if (split.empty()) { return {}; }
    std::wstring lower(split.size(), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, split.data(), static_cast<int>(split.size()), lower.data(), static_cast<int>(lower.size()), nullptr, nullptr, 0);
    for (std::size_t at; (at = lower.find(L'\u00DF')) != lower.npos;) { lower.replace(at, 1, L"ss"); }
    return lower;
}

struct Range { int left, top, right, bottom; };
Range range(const Offline::Bounds& b, int level) {
    const double count = 1 << level;
    const auto x = [&](double degrees) { return std::clamp(static_cast<int>((degrees + 180) / 360 * count), 0, (1 << level) - 1); };
    const auto y = [&](double degrees) { return std::clamp(static_cast<int>(northing(degrees) / 360 * count), 0, (1 << level) - 1); };
    return {x(b.west), y(b.north), x(b.east), y(b.south)};
}
double kilometers(double ax, double ay, double bx, double by) { return distance({ax * 360, ay * 360}, {bx * 360, by * 360}); }
}

void Offline::Close::operator()(sqlite3* db) const noexcept { sqlite3_close_v2(db); }

Offline::Offline(std::filesystem::path file) : file_(std::move(file)) {
    std::error_code error;
    if (std::filesystem::exists(file_, error)) { reader_ = open(false); }
}
Offline::~Offline() {
    worker_.request_stop();
    if (worker_.joinable()) { worker_.join(); }
}

Offline::Database Offline::open(bool create) const {
    try {
        std::error_code error;
        if (create) { std::filesystem::create_directories(file_.parent_path(), error); }
        sqlite3* made{};
        const auto path = file_.u8string();
        const int result = sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()), &made, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX | (create ? SQLITE_OPEN_CREATE : 0), nullptr);
        Database db{made};
        if (result != SQLITE_OK) { return {}; }
        sqlite3_busy_timeout(db.get(), 3000);
        if (create) { run(db.get(), "PRAGMA auto_vacuum=INCREMENTAL; PRAGMA journal_mode=WAL"); }
        run(db.get(), "PRAGMA synchronous=NORMAL");
        if (create) {
            run(db.get(), "CREATE TABLE IF NOT EXISTS tiles(z INTEGER, x INTEGER, y INTEGER, saved INTEGER, data BLOB, PRIMARY KEY(z, x, y));"
                "CREATE TABLE IF NOT EXISTS areas(id INTEGER PRIMARY KEY, name TEXT, west REAL, south REAL, east REAL, north REAL, bytes INTEGER, whole INTEGER);"
                "CREATE TABLE IF NOT EXISTS members(area INTEGER, z INTEGER, x INTEGER, y INTEGER, PRIMARY KEY(area, z, x, y)) WITHOUT ROWID;"
                "CREATE TABLE IF NOT EXISTS names(id INTEGER PRIMARY KEY, key TEXT, name TEXT, kind INTEGER, x REAL, y REAL, tx INTEGER, ty INTEGER);"
                "CREATE INDEX IF NOT EXISTS name_tiles ON names(tx, ty); CREATE INDEX IF NOT EXISTS name_kinds ON names(kind); PRAGMA user_version=1");
        }
        Query version{db.get(), "PRAGMA user_version"};
        if (!version.row() || version.number(0) != 1) { return {}; }
        return db;
    } catch (const std::exception&) { LOG_CAUGHT_EXCEPTION(); return {}; }
}

std::vector<Offline::Area> Offline::areas() const {
    std::vector<Area> result;
    const std::scoped_lock lock{reading_};
    if (!reader_) { return result; }
    try {
        for (Query query{reader_.get(), "SELECT id, name, west, south, east, north, bytes, whole FROM areas ORDER BY id DESC"}; query.row();) {
            result.push_back({query.number(0), query.text(1), {query.real(2), query.real(3), query.real(4), query.real(5)}, static_cast<std::uint64_t>(query.number(6)), query.number(7) != 0});
        }
    } catch (const std::exception&) { LOG_CAUGHT_EXCEPTION(); }
    return result;
}

std::vector<unsigned char> Offline::shapes(Tile key) const {
    std::vector<unsigned char> packed;
    {
        const std::scoped_lock lock{reading_};
        if (!reader_) { return {}; }
        try {
            Query query{reader_.get(), "SELECT data FROM tiles WHERE z=?1 AND x=?2 AND y=?3"};
            if (query.with(key.z, key.x, key.y).row()) { const auto blob = query.blob(0); packed.assign(blob.begin(), blob.end()); }
        } catch (const std::exception&) { LOG_CAUGHT_EXCEPTION(); }
    }
    return unpack(packed);
}

std::size_t Offline::count(const Bounds& bounds) {
    std::size_t total{};
    for (int z = 0; z <= closest; ++z) {
        const auto r = range(bounds, z);
        total += static_cast<std::size_t>(r.right - r.left + 1) * static_cast<std::size_t>(r.bottom - r.top + 1);
    }
    return total;
}

std::vector<Tile> Offline::tiles(const Bounds& bounds) {
    std::vector<Tile> result;
    for (int z = 0; z <= closest; ++z) {
        const auto r = range(bounds, z);
        const auto first = result.size();
        for (int y = r.top; y <= r.bottom; ++y) { for (int x = r.left; x <= r.right; ++x) { result.push_back({z, x, y}); } }
        std::ranges::sort(result.begin() + static_cast<std::ptrdiff_t>(first), result.end(), {}, [&](Tile t) { return std::hypot(2 * t.x - r.left - r.right, 2 * t.y - r.top - r.bottom); });
    }
    return result;
}

std::size_t Offline::store(sqlite3* db, std::int64_t area, Tile key, const std::vector<unsigned char>& bytes, const std::string& language) {
    const auto packed = pack(bytes);
    const auto shapes = key.z == closest ? read_shapes(bytes, language) : Shapes{};
    Change change{db};
    Query{db, "INSERT OR REPLACE INTO tiles VALUES(?1, ?2, ?3, CAST(strftime('%s', 'now') AS INTEGER), ?4)"}.with(key.z, key.x, key.y, packed).run();
    Query{db, "INSERT OR IGNORE INTO members VALUES(?1, ?2, ?3, ?4)"}.with(area, key.z, key.x, key.y).run();
    if (key.z == closest) {
        Query{db, "DELETE FROM names WHERE tx=?1 AND ty=?2"}.with(key.x, key.y).run();
        Query insert{db, "INSERT INTO names(key, name, kind, x, y, tx, ty) VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7)"};
        const double count = 1 << closest;
        for (const auto& text : shapes.texts) {
            if (text.kind == Caption::number) { continue; }
            const auto p = shapes.points[text.first + text.count / 2];
            if (p.x < 0 || p.y < 0 || p.x >= 1 || p.y >= 1) { continue; }   // A neighbor has it.
            const auto shown = text.local.empty() ? text.name : text.name + L"  " + text.local;
            insert.with(fold(text.local.empty() ? text.name : text.name + L"\n" + text.local), shown, static_cast<int>(text.kind),
                (key.x + static_cast<double>(p.x)) / count, (key.y + static_cast<double>(p.y)) / count, key.x, key.y).run();
        }
    }
    change.commit();
    stale_ = true;
    return packed.size();
}

void Offline::download(const Bounds& bounds, Get get, std::string language, std::function<void(Progress)> report) {
    worker_ = std::jthread{[this, bounds, get = std::move(get), language = std::move(language), report = std::move(report)](std::stop_token stop) {
        Progress progress;
        const auto end = [&](State state) { progress.state = state; report(progress); };
        try {
            progress.total = count(bounds);
            if (progress.total > mostTiles) { end(State::full); return; }
            const auto wanted = tiles(bounds);
            const auto db = open(true);
            if (!db) { end(State::unsaved); return; }
            { const std::scoped_lock lock{reading_}; if (!reader_) { reader_ = open(false); } }
            Query{db.get(), "INSERT INTO areas(name, west, south, east, north, bytes, whole) VALUES('', ?1, ?2, ?3, ?4, 0, 0)"}.with(bounds.west, bounds.south, bounds.east, bounds.north).run();
            const auto area = sqlite3_last_insert_rowid(db.get());

            std::mutex mutex;   // Over everything below, and the database.
            std::size_t next{}, failures{};
            State outcome{State::whole};
            const auto ask = [&](Tile key) {
                try { return get(key); } catch (...) { LOG_CAUGHT_EXCEPTION(); return Http::Answer{}; }
            };
            const auto fetch = [&] {
                std::unique_lock lock{mutex};
                while (next < wanted.size() && outcome == State::whole) {
                    if (stop.stop_requested()) { outcome = State::stopped; break; }
                    if (progress.bytes >= mostBytes) { outcome = State::full; break; }
                    const auto key = wanted[next++];
                    Query fresh{db.get(), "SELECT 1 FROM tiles WHERE z=?1 AND x=?2 AND y=?3 AND saved > CAST(strftime('%s', 'now') AS INTEGER) - ?4"};
                    if (fresh.with(key.z, key.x, key.y, month).row()) {
                        Query{db.get(), "INSERT OR IGNORE INTO members VALUES(?1, ?2, ?3, ?4)"}.with(area, key.z, key.x, key.y).run();
                    } else {
                        lock.unlock();
                        auto answer = ask(key);
                        if (answer.bytes.empty() && !answer.busy() && !stop.stop_requested()) { answer = ask(key); }
                        lock.lock();
                        // One tile can be missing. Several in a row mean that the connection is.
                        if (answer.bytes.empty()) {
                            if (answer.busy() || ++failures >= 5) { outcome = State::failed; }
                            continue;
                        }
                        failures = 0;
                        progress.bytes += store(db.get(), area, key, answer.bytes, language);
                    }
                    ++progress.done;
                    if (outcome == State::whole) { report(progress); }
                }
            };
            const auto guarded = [&] {
                try { fetch(); }
                catch (...) { LOG_CAUGHT_EXCEPTION(); const std::scoped_lock lock{mutex}; outcome = State::unsaved; }
            };
            { std::vector<std::jthread> threads; for (std::size_t i = 0; i < parallel; ++i) { threads.emplace_back(guarded); } }
            if (outcome == State::whole && progress.done < wanted.size()) { outcome = State::failed; }

            // Without anything new there is no area. Its coarse tiles belong to others too.
            if (!progress.bytes && outcome != State::whole) {
                Query{db.get(), "DELETE FROM areas WHERE id=?1"}.with(area).run();
                run(db.get(), forget);
                end(outcome);
                return;
            }
            const double x = ((bounds.west + bounds.east) / 2 + 180) / 360, y = (northing(bounds.north) + northing(bounds.south)) / 720;
            std::wstring name;
            { const std::scoped_lock lock{reading_}; name = around(x, y, kilometers((bounds.west + 180) / 360, y, (bounds.east + 180) / 360, y) < 4); }
            if (name.empty()) { name = position_text({x * 360, y * 360}); }
            Query{db.get(), "UPDATE areas SET name=?2, whole=?3, bytes=(SELECT sum(length(data)) FROM tiles NATURAL JOIN (SELECT z, x, y FROM members WHERE area=?1)) WHERE id=?1"}
                .with(area, name, outcome == State::whole ? 1 : 0).run();
            if (outcome == State::whole) {
                Change change{db.get()};
                Query{db.get(), "DELETE FROM areas WHERE id<>?1 AND west>=?2 AND south>=?3 AND east<=?4 AND north<=?5"}.with(area, bounds.west, bounds.south, bounds.east, bounds.north).run();
                run(db.get(), forget);
                change.commit();
            }
            end(outcome);
        } catch (...) { LOG_CAUGHT_EXCEPTION(); end(State::unsaved); }
    }};
}

void Offline::remove(std::int64_t area, std::function<void()> done) {
    worker_ = std::jthread{[this, area, done = std::move(done)] {
        try {
            if (const auto db = open(true)) {
                Change change{db.get()};
                Query{db.get(), "DELETE FROM areas WHERE id=?1"}.with(area).run();
                run(db.get(), forget);
                run(db.get(), "DELETE FROM tiles WHERE NOT EXISTS(SELECT 1 FROM members m WHERE m.z=tiles.z AND m.x=tiles.x AND m.y=tiles.y);"
                    "DELETE FROM names WHERE NOT EXISTS(SELECT 1 FROM tiles t WHERE t.z=14 AND t.x=names.tx AND t.y=names.ty)");
                change.commit();
                stale_ = true;
                run(db.get(), "PRAGMA incremental_vacuum; PRAGMA wal_checkpoint(TRUNCATE)");
            }
        } catch (...) { LOG_CAUGHT_EXCEPTION(); }
        done();
    }};
}

std::wstring Offline::around(double x, double y, bool precise) const {
    if (!reader_) { return {}; }
    if (stale_.exchange(false)) {
        places_.clear();
        Query query{reader_.get(), "SELECT name, kind, x, y FROM names WHERE kind BETWEEN ?1 AND ?2"};
        query.with(static_cast<int>(Caption::city), static_cast<int>(Caption::hamlet));
        while (query.row()) { places_.push_back({query.text(0), static_cast<Caption>(query.number(1)), query.real(2), query.real(3)}); }
    }
    const Spot *part{}, *city{};
    double nearPart = 3, nearCity = 40;
    for (const auto& place : places_) {
        const double away = kilometers(x, y, place.x, place.y);
        const bool large = place.kind == Caption::city || place.kind == Caption::town;
        if (large && away < nearCity) { nearCity = away; city = &place; }
        if (!large && away < nearPart) { nearPart = away; part = &place; }
    }
    // In the center of a town its own name is the closest one.
    if (city && (!part || !precise || nearCity < nearPart)) { return city->name; }
    return city ? part->name + L", " + city->name : part ? part->name : std::wstring{};
}

std::vector<Offline::Found> Offline::search(std::wstring_view query, double latitude_, double longitude, std::size_t most) const {
    std::vector<Found> result;
    const auto wanted = fold(query);
    if (wanted.size() < 2 && !(wanted.size() == 1 && wanted[0] > 0x2E80)) { return result; }   // One Chinese character is a word.
    const double x = (longitude + 180) / 360, y = northing(latitude_) / 360;
    struct Hit { int match, group; double away; std::wstring name; Caption kind; double x, y; };
    std::vector<Hit> hits;
    const std::scoped_lock lock{reading_};
    if (!reader_) { return result; }
    try {
        Query rows{reader_.get(), "SELECT key, name, kind, x, y FROM names WHERE instr(key, ?1)"};
        rows.with(wanted);
        while (rows.row()) {
            const auto key = rows.text(0);
            int match = 3;
            for (auto at = key.find(wanted); at != key.npos; at = key.find(wanted, at + 1)) {
                const bool starts = at == 0 || key[at - 1] == L'\n', ends = at + wanted.size() == key.size() || key[at + wanted.size()] == L'\n';
                match = std::min(match, starts ? ends ? 0 : 1 : !std::iswalnum(key[at - 1]) ? 2 : 3);
            }
            if (match == 3 && wanted[0] < 0x2E80) { continue; }   // In the middle of a word, unless the script has no gaps.
            const auto kind = static_cast<Caption>(rows.number(2));
            const int group = kind <= Caption::village ? 0 : kind <= Caption::island ? 1 : kind == Caption::station || kind == Caption::stop ? 2 : kind == Caption::street ? 3 : 4;
            hits.push_back({match, group, kilometers(x, y, rows.real(3), rows.real(4)), rows.text(1), kind, rows.real(3), rows.real(4)});
        }
        std::ranges::sort(hits, [](const Hit& a, const Hit& b) { return std::tie(a.match, a.group, a.away) < std::tie(b.match, b.group, b.away); });
        std::vector<const Hit*> taken;
        for (const auto& hit : hits) {
            if (result.size() >= most) { break; }
            // A long street is in many tiles, in pieces.
            if (std::ranges::any_of(taken, [&](const Hit* other) { return other->name == hit.name && other->group == hit.group && kilometers(other->x, other->y, hit.x, hit.y) < 2; })) { continue; }
            taken.push_back(&hit);
            const auto where = around(hit.x, hit.y, true);
            result.push_back({hit.name, where == hit.name || where.starts_with(hit.name + L",") ? std::wstring{} : where, hit.kind, latitude(hit.y * 360), hit.x * 360 - 180});
        }
    } catch (const std::exception&) { LOG_CAUGHT_EXCEPTION(); }
    return result;
}
}
