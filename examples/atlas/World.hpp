#pragma once

#include <composia/ScopedSurfaceDraw.hpp>
#include <composia/Layout.hpp>
#include <string>
#include <vector>

namespace atlas {

// Web Mercator, with both axes in [0, 360] from the north-west corner.
struct Point { double x{}, y{}; };
double northing(double latitude);
double latitude(double y);
using Size = composia::layout::Size;
struct View {
    Size size{};
    Point center{180, 180};
    double zoom{1};
    double scale() const;
    Point at(Point screen) const;
    Point screen(Point location) const;
    void move(Point location);
    void magnify(Point anchor, float factor);
};

double distance(Point a, Point b);

struct Place {
    Point at;
    unsigned rank;
    std::wstring name, country;
    bool saved{}, visible{};
    std::wstring label() const { return country.empty() ? name : name + L", " + country; }
};

class World {
public:
    explicit World(ID2D1Factory7*);
    std::vector<Place> places;
    void draw(ID2D1RenderTarget&, composia::layout::Point origin, float scale, Size size, ID2D1Brush* land,
              ID2D1Brush* water, ID2D1Brush* border = nullptr) const;
private:
    struct Feature {
        wil::com_ptr<ID2D1PathGeometry> path;
        D2D1_RECT_F box;
        bool lake;
    };
    std::vector<Feature> features_;
};

}
