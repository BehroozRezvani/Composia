#pragma once

#include <composia/Native.hpp>
#include <d2d1.h>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace atlas {

// What a shape of the map is, in the order they are drawn. Areas come before lines.
enum class Ink : std::uint8_t {
    built, works, campus, sand, ice, grass, wood, pitch, water, apron, plaza, building,
    stream, river, ferry, taxiway, runway, path, track, service, minor, tertiary, secondary, primary, trunk, motorway, rail,
    region, country, count
};
constexpr Ink firstLine = Ink::stream;

enum class Caption : std::uint8_t { country, state, city, town, village, suburb, quarter, hamlet, island, sea, park, station, stop, lake, street, number };

// One Mapbox vector tile in the OpenMapTiles schema, reduced to what Atlas draws. Coordinates
// run from 0 to 1 across the tile and a little over its edges.
struct Shapes {
    struct Path {
        std::uint32_t first{}, count{};   // In points.
        D2D1_RECT_F box{};
        bool tunnel{}, ramp{};
    };
    struct Text {
        Caption kind{};
        Ink road{};               // For a street.
        int rank{};               // Lower matters more.
        std::wstring name, local; // In the reader's language, and as written there when it differs.
        std::uint32_t first{}, count{};   // A point, or the line of a street.
    };
    std::vector<D2D1_POINT_2F> points;
    std::array<std::vector<Path>, static_cast<std::size_t>(Ink::count)> paths;
    std::vector<Text> texts;
};

// Language is a code such as "en". Anything unknown or damaged is left out.
[[nodiscard]] Shapes read_shapes(std::span<const std::uint8_t> tile, std::string_view language);
}
