#pragma once

#include <windows.h>
#include <compare>
#include <functional>
#include <memory>
#include <vector>

namespace atlas {

struct Tile {
    int z, x, y;
    auto operator<=>(const Tile&) const = default;
};

// Only the current viewport is queued. The last tiles that left it stay decoded, so the map can
// go back at once and show an enlarged piece of one until a closer tile arrives.
// Workers post ready to the owner after
// publishing pixels, never calling into the window or its graphics device.
class Tiles {
public:
    static constexpr UINT ready = WM_APP + 42;
    static constexpr std::size_t kept = 128;    // Tiles out of view, a quarter of a megabyte each.
    using Bytes = std::vector<unsigned char>;
    struct Result {
        Result(Bytes image = {}, bool pause = false) : bytes(std::move(image)), wait(pause) {}
        Bytes bytes;     // A 256 x 256 PNG or its BGRA pixels. Empty when there is none.
        bool wait{};     // Ask for nothing else for a few minutes.
    };
    using Source = std::function<Result(Tile)>;  // Called on up to two workers.
    explicit Tiles(HWND owner, Source source);
    // Starts over with another map. Work in progress for the last one is dropped.
    void use(Source source);
    // The next request also asks for the tiles that could not be had before.
    void again();
    ~Tiles();
    void stop();  // Detach on WM_DESTROY. Destruction joins the workers after the window closes.
    Tiles(const Tiles&) = delete;
    Tiles& operator=(const Tiles&) = delete;
    // Update the viewport, returning tiles decoded since the previous call.
    std::vector<Tile> request(std::vector<Tile> visible);
    std::shared_ptr<const Bytes> pixels(Tile) const;
    // The street pictures of OpenStreetMap, or of the server named in COMPOSIA_ATLAS_TILE_URL.
    [[nodiscard]] static Source pictures();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
