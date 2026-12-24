#pragma once

#include "Http.hpp"
#include "Names.hpp"
#include "Shapes.hpp"
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>

struct sqlite3;

namespace atlas {

// Areas of the drawn map kept in one file, with an index of their names and of those seen elsewhere.
// Windows brings the database. Reading never waits for a download that writes.
class Offline {
public:
    // The file appears with the first download or name. One that cannot be read counts as empty.
    explicit Offline(std::filesystem::path file);
    ~Offline();
    Offline(const Offline&) = delete;
    Offline& operator=(const Offline&) = delete;

    struct Bounds { double west{}, south{}, east{}, north{}; };   // Degrees.
    struct Area {
        std::int64_t id{};
        std::wstring name;
        Bounds bounds;
        std::uint64_t bytes{};
        bool whole{};
    };
    [[nodiscard]] std::vector<Area> areas() const;
    // On a worker. Tiles that another area holds stay.
    void remove(std::int64_t area, std::function<void()> done);
    [[nodiscard]] std::vector<unsigned char> shapes(Tile) const;

    // What OpenFreeMap allows for one download that a user started.
    static constexpr std::size_t mostTiles = 3000;
    static constexpr std::uint64_t mostBytes = 50'000'000;
    static constexpr std::size_t parallel = 4;
    [[nodiscard]] static std::size_t count(const Bounds&);
    // Every level, coarse ones first, then the closest from the middle outward.
    [[nodiscard]] static std::vector<Tile> tiles(const Bounds&);
    enum class State { running, whole, full, stopped, failed, unsaved };
    // Bytes count what is new, as compressed here. The server's compression is about the same.
    struct Progress { State state{}; std::size_t done{}, total{}; std::uint64_t bytes{}; };
    using Get = std::function<Http::Answer(Tile)>;
    // Ends the download before. The report comes on a worker, last with a state other than running.
    // A whole area takes the place of those inside it.
    void download(const Bounds&, Get, std::string language, std::function<void(Progress)> report);
    void stop() noexcept { worker_.request_stop(); }

    // Keeps the names of a tile that was only looked at, for the last tiles of the closest level.
    // From any thread.
    static constexpr int mostSeen = 2000;
    void remember(Tile, const Shapes&);
    // Places, stations, streets, parks and lakes, the best first.
    [[nodiscard]] std::vector<Found> search(std::wstring_view query, Point from, std::size_t most = 40) const;

private:
    struct Close { void operator()(sqlite3*) const noexcept; };
    using Database = std::unique_ptr<sqlite3, Close>;
    struct Spot { std::wstring name; Caption kind{}; double x{}, y{}; };
    Database open(bool create) const;
    void show_reader();   // Once there is a file.
    static void index(sqlite3*, Tile, const Shapes&);
    std::size_t store(sqlite3*, std::int64_t area, Tile, const std::vector<unsigned char>&, const std::string& language);
    // "Soho, London" for a street, or "London" for an area. With the reader locked.
    [[nodiscard]] std::wstring around(double x, double y, bool precise) const;

    std::filesystem::path file_;
    mutable std::mutex reading_;
    mutable Database reader_;
    std::mutex writing_;
    Database writer_;                        // For the names of tiles that were looked at.
    mutable std::vector<Spot> places_;       // For the names around a street.
    mutable std::atomic<bool> stale_{true};
    std::jthread worker_;
};
}
