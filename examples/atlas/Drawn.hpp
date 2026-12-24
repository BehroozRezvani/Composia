#pragma once

#include "Cartography.hpp"
#include "Http.hpp"
#include <chrono>
#include <future>
#include <map>
#include <mutex>

namespace atlas {

// OpenFreeMap, or the server named in COMPOSIA_ATLAS_SHAPE_URL: the address of its description,
// or a pattern with {z}, {x} and {y}. Blocking, on up to four threads.
class ShapeServer {
public:
    [[nodiscard]] Http::Answer get(Tile) const;
private:
    mutable std::mutex mutex_;
    mutable std::wstring pattern_;
};

// The map that Atlas draws from shapes. It keeps the last shape tiles, since sixteen pictures
// or more can come from the same one.
class Drawn {
public:
    using Stored = std::function<std::vector<unsigned char>(Tile)>;   // A shape tile, or nothing.
    using Fetch = std::function<Http::Answer(Tile)>;
    // Looks at what was downloaded first. Without a second source it never goes online.
    // A tile that came from the server is shown to the third, for its names.
    explicit Drawn(Stored, Fetch online = {}, std::function<void(Tile, const Shapes&)> seen = {});
    // Blocks, so call it on a worker. Without the right shape tile a coarser stored one has to do,
    // unless Atlas's own map of the world shows more.
    [[nodiscard]] std::vector<unsigned char> picture(Tile, bool dark, bool online = true);

private:
    struct Sheet {
        Tile tile{};
        Shapes shapes;
        std::mutex mutex;
        std::map<int, std::shared_ptr<const std::vector<Cartography::Name>>> names;   // By level.
    };
    struct Slot {
        std::shared_future<std::shared_ptr<Sheet>> sheet;
        std::uint64_t used{};
    };
    std::shared_ptr<Sheet> sheet(Tile, bool online);

    static constexpr std::size_t kept = 24;   // A megabyte or two each in a dense city.
    Stored stored_;
    Fetch online_;
    std::function<void(Tile, const Shapes&)> seen_;
    std::string language_;
    std::once_flag made_;
    std::unique_ptr<Cartography> maps_;
    std::mutex mutex_;
    std::map<Tile, Slot> sheets_;
    std::map<Tile, std::chrono::steady_clock::time_point> failed_;
    std::chrono::steady_clock::time_point quiet_{};   // The server asked for a pause until then.
    std::uint64_t uses_{};
};

// The language part of the user's locale, such as "en".
[[nodiscard]] std::string user_language();
}
