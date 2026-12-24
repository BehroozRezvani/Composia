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

// Millions of names with their positions, small enough to ship. In the file each distinct name is
// there once, sorted and without what it shares with the one before, and a position takes only the
// bits that the area needs.
//
// Two orders make a search take well under a millisecond. All words are sorted by the text that
// starts there, so the names that match a query lie side by side. When half of a country matches,
// such as "road", the entries are also sorted along a curve that keeps neighbors together, and the
// search walks outward from the map until nothing farther away can be better.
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
    // Nothing when the bytes are damaged. Takes from a tenth of a second to a few, so read on a worker.
    [[nodiscard]] static std::shared_ptr<const Names> read(std::span<const unsigned char>);

    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] Entry operator[](std::uint32_t entry) const;
    struct Hit { float score{}; std::uint32_t entry{}; };
    // The best matches for a folded query, seen from a point of the map.
    [[nodiscard]] std::vector<Hit> search(std::string_view wanted, Point from, std::size_t most) const;
    // The town a point belongs to, at most 30 kilometers away. A large one reaches farther. Only for
    // names with people.
    [[nodiscard]] std::optional<std::uint32_t> around(Point) const;

private:
    // Where each of many runs begins, and the end, with a shortcut to the run of a position.
    class Runs {
    public:
        Runs() = default;
        Runs(std::vector<std::uint32_t> starts, int shift);
        [[nodiscard]] std::size_t size() const noexcept { return starts_.size() - 1; }
        [[nodiscard]] std::uint32_t operator[](std::size_t run) const { return starts_[run]; }
        [[nodiscard]] std::size_t at(std::uint32_t position) const {
            std::size_t run = shortcuts_[position >> shift_];
            while (starts_[run + 1] <= position) { ++run; }
            return run;
        }
    private:
        std::vector<std::uint32_t> starts_{0}, shortcuts_;
        int shift_{};
    };
    struct Spot { std::uint32_t x{}, y{}; };
    void sort_words();
    void sort_places();
    [[nodiscard]] std::string_view line(std::size_t name) const { return std::string_view{folded_}.substr(foldedLines_[name], foldedLines_[name + 1] - foldedLines_[name] - 1); }
    [[nodiscard]] std::span<const std::uint32_t> range(const std::vector<std::uint32_t>& sorted, std::string_view wanted) const;
    template<class Visit> void walk(double latitude, double longitude, double narrow, const double& reach, Visit&&) const;
    [[nodiscard]] Spot spot(std::uint32_t entry) const;
    [[nodiscard]] double kilometers(std::uint32_t entry, double latitude, double longitude, double narrow) const;
    [[nodiscard]] double people(std::uint32_t entry) const;

    std::uint32_t count_{};
    int parts_{1}, bitsX_{}, bitsY_{};
    std::uint32_t left_{}, top_{};
    std::string names_, folded_;                      // Lines, as written and folded.
    Runs lines_, foldedLines_;
    Runs first_;                                      // The entries of each name.
    std::vector<std::uint32_t> heads_, words_;        // Where names begin, and other words, sorted by what follows.
    std::vector<std::uint32_t> near_;                 // Streets along a curve, for the walk.
    int coarse_{};                                    // The size of its smallest step, in bits.
    std::vector<unsigned char> spots_, people_;
    std::vector<std::uint16_t> region_;
    std::vector<std::string> regions_;
    std::vector<std::uint32_t> bands_;                // Towns by a quarter of a degree north, then west to east.
};
}
