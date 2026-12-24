#pragma once

#include "World.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace atlas {

struct Stop {
    Point at;
    std::wstring name;   // Empty for a point picked on the map.
    [[nodiscard]] std::wstring label() const;
};

// The stops in order, with great-circle distances between them.
class Trip {
public:
    [[nodiscard]] const std::vector<Stop>& stops() const noexcept { return stops_; }
    [[nodiscard]] bool empty() const noexcept { return stops_.empty(); }
    void add(Stop stop) { stops_.push_back(std::move(stop)); }
    void remove(std::size_t index);
    void move(std::size_t from, std::size_t to);
    void place(std::size_t index, Point);   // Moves a stop on the map. It loses the name of where it was.
    void clear() { stops_.clear(); }
    // Kilometers from the stop before, 0 for the first.
    [[nodiscard]] double leg(std::size_t index) const;
    [[nodiscard]] double length() const;
private:
    std::vector<Stop> stops_;
};

// How to get along a trip: straight from stop to stop, or on foot or by bicycle along the streets.
enum class Travel { line, walk, cycle };
enum class Side { ahead, left, right, back };
struct Turn {
    std::wstring text;          // "Turn left onto Station Road."
    Side side{};
    std::uint32_t at{};         // The point of the line where it is.
    double kilometers{};        // To the next one.
};
struct Leg {
    std::vector<Point> line;    // Along the streets, from near one stop to near the next. Empty when it is not known.
    double kilometers{}, seconds{};
    std::vector<Turn> turns;
};
struct Route {
    std::vector<Leg> legs;      // One between every two stops.
    [[nodiscard]] bool whole(std::size_t stops) const;
    [[nodiscard]] double kilometers() const;
    [[nodiscard]] double seconds() const;
};
// "25 min", "1 h 5 min".
[[nodiscard]] std::wstring time_text(double seconds);

// In miles where the user's region measures in them.
[[nodiscard]] std::wstring distance_text(double kilometers);
// 51.50740, -0.12780: latitude first, as people write it and coordinates() reads it.
[[nodiscard]] std::wstring position_text(Point);
[[nodiscard]] std::optional<Point> coordinates(std::wstring_view);

// The trip as a GPX route, which navigation devices and map sites read. Reading takes the
// first route, track or list of waypoints, and gives no stops for anything else.
[[nodiscard]] std::string write_gpx(const Trip&);
[[nodiscard]] Trip read_gpx(std::string_view);

// The pictures of OpenStreetMap, the map drawn here from shapes, or the built-in one.
enum class Layer { streets, drawn, simple };

// What Atlas keeps between runs. Places are stored by name and position, so a new data set
// keeps the bookmarks it still has.
struct Kept {
    Trip trip;
    std::vector<Stop> saved, recent;
    std::optional<View> view;
    Layer layer{Layer::streets};
    bool offered{};   // The street names of the user's country.
    Travel travel{Travel::line};
};
[[nodiscard]] std::string write_kept(const Kept&);
[[nodiscard]] Kept read_kept(std::string_view);
}
