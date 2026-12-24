#pragma once

#include "Shapes.hpp"
#include "Tiles.hpp"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wincodec.h>

namespace atlas {

// Draws the map's shapes and names into 256-pixel tiles on the calling thread, in memory. The
// tiles then go through the same cache and surface as downloaded pictures.
class Cartography {
public:
    // The deepest tile with shapes. Closer levels draw a smaller piece of it larger.
    static constexpr int deepest = 14;
    // The shape tile that holds a picture tile. It covers twice its width, so the shapes of level 14
    // draw level 15 and closer.
    [[nodiscard]] static Tile source(Tile picture);

    struct Name {
        std::wstring text;
        Caption kind{};
        float size{};
        float x{}, y{}, width{}, height{}, angle{};   // Its center in pixels of the shape tile, and radians.
        bool dot{};                                   // The mark of a station, without words.
    };
    Cartography();
    // Which names fit at a level. Every picture tile of the same shape tile shares the result, so a
    // name that crosses from one to the next is whole.
    [[nodiscard]] std::vector<Name> place(const Shapes&, Tile source, int level) const;
    // The source can be any tile above the picture. A coarser one shows less.
    [[nodiscard]] std::vector<unsigned char> draw(const Shapes&, std::span<const Name>, Tile source, Tile picture, bool dark) const;

private:
    wil::com_ptr<IDWriteTextLayout> layout(const std::wstring&, Caption, float size, float width) const;
    wil::com_ptr<ID2D1Factory1> d2d_;
    wil::com_ptr<IDWriteFactory3> dwrite_;
    wil::com_ptr<ID2D1StrokeStyle> round_, dash_, dots_, sleepers_;
};
}
