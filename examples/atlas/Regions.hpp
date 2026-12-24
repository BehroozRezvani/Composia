#pragma once

#include "World.hpp"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace atlas {

// A part of the world whose roads can be downloaded as one file, from Geofabrik.
struct Region {
    std::string path;               // "europe/united-kingdom/england/cambridgeshire".
    std::wstring name;
    std::string country;            // "GB".
    std::string known, english;     // The names by which Valhalla has rules for the country, in UTF-8.
    std::uint32_t megabytes{};
    std::vector<std::vector<Point>> rings;   // Its border, on the map. One inside another is a hole.

    [[nodiscard]] std::string id() const { return path.substr(path.rfind('/') + 1); }   // "cambridgeshire".
    [[nodiscard]] bool holds(Point) const;
};

// The table that Atlas brings along. Damaged bytes give an empty one.
[[nodiscard]] std::vector<unsigned char> write_regions(std::span<const Region>);
[[nodiscard]] std::vector<Region> read_regions(std::span<const unsigned char>);
// The one with the smallest download that holds every point, or nothing.
[[nodiscard]] const Region* smallest_region(std::span<const Region>, std::span<const Point>);

// An OpenStreetMap file in the PBF format that says nothing but which country a region lies in, as a
// rectangle around it. The file with its roads does not say, and the side of the road and the paths
// open to bicycles depend on it.
[[nodiscard]] std::string country_file(const Region&);
}
