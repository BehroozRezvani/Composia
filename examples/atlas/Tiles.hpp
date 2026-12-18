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

// Only the current viewport is queued. Workers post ready to the owner after
// publishing pixels, never calling into the window or its graphics device.
class Tiles {
public:
    static constexpr UINT ready = WM_APP + 42;
    using Bytes = std::vector<unsigned char>;
    using Source = std::function<Bytes(Tile)>;  // 256 x 256 PNG, called on up to two workers.
    explicit Tiles(HWND owner, Source source = {});
    ~Tiles();
    void stop();  // Detach on WM_DESTROY. Destruction joins the workers after the window closes.
    Tiles(const Tiles&) = delete;
    Tiles& operator=(const Tiles&) = delete;
    // Update the viewport, returning tiles decoded since the previous call.
    std::vector<Tile> request(std::vector<Tile> visible);
    std::shared_ptr<const Bytes> pixels(Tile) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
