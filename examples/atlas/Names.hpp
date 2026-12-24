#pragma once

#include "World.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace atlas {

// Small letters without accents, in UTF-8, so that "strasse" and "Cafe" find what they mean.
// Lines stay lines.
[[nodiscard]] std::string fold(std::wstring_view);
// Whether a folded query is long enough to look for. One Chinese character is a word.
[[nodiscard]] bool searchable(std::string_view wanted);
// How a folded name matches a folded query: 0 as a whole, 1 at its start, 2 at the start of a word.
[[nodiscard]] std::optional<int> match(std::string_view name, std::string_view wanted);
// Orders results of every kind. A place counts for its people, a street or station as one of 300,
// and each for less the farther away it is.
[[nodiscard]] float rate(int match, double people, double kilometers);
constexpr double streetPeople = 300;

// What a search shows.
struct Found {
    std::wstring name, where;   // "Beak Street" and "Soho, London".
    Point at;
    bool town{};                // Not a street or a station, so it shows from farther away.
    float score{};
};

// Compressed with Windows' own algorithm. Damaged bytes come back empty.
[[nodiscard]] std::vector<unsigned char> pack(std::span<const unsigned char>);
[[nodiscard]] std::vector<unsigned char> unpack(std::span<const unsigned char>);

// Hundreds of thousands of names with their positions, small enough to ship and searched where they
// lie. Each distinct name is there once, sorted and without what it shares with the one before. A
// position takes only the bits that the area needs.
class Names {
public:
    struct Entry {
        std::wstring name;
        double latitude{}, longitude{};
        double people{};       // Zero for a street.
        std::string region;    // "GB England", or empty.
    };
    // Rounds positions to a part of a degree, such as 1000.
    [[nodiscard]] static std::vector<unsigned char> write(std::vector<Entry>, int parts);
    // Nothing when the bytes are damaged. Takes a tenth of a second, so read on a worker.
    [[nodiscard]] static std::shared_ptr<const Names> read(std::span<const unsigned char>);

    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] Entry operator[](std::uint32_t entry) const;
    struct Hit { float score{}; std::uint32_t entry{}; };
    // The best matches for a folded query, seen from a point of the map.
    [[nodiscard]] std::vector<Hit> search(std::string_view wanted, Point from, std::size_t most) const;
    // The town a point belongs to. A large one reaches farther. Only for names with people.
    [[nodiscard]] std::optional<std::uint32_t> around(Point) const;

private:
    struct Spot { std::uint32_t x{}, y{}; };
    [[nodiscard]] Spot spot(std::uint32_t entry) const;
    [[nodiscard]] double kilometers(std::uint32_t entry, double latitude, double longitude, double narrow) const;
    [[nodiscard]] double people(std::uint32_t entry) const;

    std::uint32_t count_{};
    int parts_{1}, bitsX_{}, bitsY_{};
    std::uint32_t left_{}, top_{};
    std::string names_, folded_;                      // Lines, as written and folded.
    std::vector<std::uint32_t> lines_, foldedLines_;  // Where each begins, and the end.
    std::vector<std::uint32_t> first_;                // The first entry of each name, and the end.
    std::vector<unsigned char> spots_, people_;
    std::vector<std::uint16_t> region_;
    std::vector<std::string> regions_;
    std::vector<std::uint32_t> north_;                // Entries with people from north to south.
};
}
