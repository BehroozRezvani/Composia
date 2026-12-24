#include "World.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace atlas {
constexpr double rad = std::numbers::pi / 180;

double northing(double lat) {
    const double y = 180 - std::asinh(std::tan(std::clamp(lat, -85.05112878, 85.05112878) * rad)) / rad;
    return std::clamp(y, 0., 360.);
}

double latitude(double y) {
    return std::atan(std::sinh((180 - y) * rad)) / rad;
}

double View::scale() const {
    // Cover the viewport at world zoom. Letterboxing the square would prevent
    // a zoom at the pointer from panning along the longer axis.
    return zoom * std::max({1.f, size.width, size.height}) / 360;
}

Point View::at(Point p) const {
    return {center.x + (p.x - size.width / 2) / scale(), center.y + (p.y - size.height / 2) / scale()};
}

Point View::screen(Point p) const {
    return {size.width / 2 + (p.x - center.x) * scale(), size.height / 2 + (p.y - center.y) * scale()};
}

void View::move(Point p) {
    const auto dx = std::min(180., size.width / (2 * scale()));
    const auto dy = std::min(180., size.height / (2 * scale()));
    center = {std::clamp<double>(p.x, dx, 360 - dx), std::clamp<double>(p.y, dy, 360 - dy)};
}

double View::level() const { return std::log2(scale() * 360 / 256); }

void View::step(Point anchor, int levels) {
    const double now = level(), nearest = std::round(now);
    const double from = levels == 0 || std::abs(now - nearest) < .01 ? nearest : levels > 0 ? std::floor(now) : std::ceil(now);
    magnify(anchor, std::exp2(from + levels - now));
}

void View::magnify(Point anchor, double factor) {
    const auto before = at(anchor);
    const double maximum = 256. * (1 << deepest) / std::max({1.f, size.width, size.height});
    zoom = std::clamp(zoom * factor, 1., std::max(1., maximum));
    const auto after = at(anchor);
    move({center.x + before.x - after.x, center.y + before.y - after.y});
}

// Shorter arc on a sphere, including a crossing of the date line.
double distance(Point a, Point b) {
    a.y = 90 - latitude(a.y);
    b.y = 90 - latitude(b.y);
    const auto dy = std::sin((b.y - a.y) * rad / 2);
    const auto dx = std::sin((b.x - a.x) * rad / 2);
    const auto h = dy * dy + std::sin(a.y * rad) * std::sin(b.y * rad) * dx * dx;
    return 2 * 6371.0088 * std::asin(std::sqrt(std::clamp(h, 0., 1.)));
}

namespace {
// The resource comes from pack.mjs. Each count, coordinate and UTF-16 code unit is one word.
class Reader {
public:
    Reader() {
        const auto data = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_RCDATA);
        THROW_LAST_ERROR_IF_NULL(data);
        const auto loaded = LoadResource(nullptr, data);
        THROW_LAST_ERROR_IF_NULL(loaded);
        const auto start = static_cast<const unsigned char*>(LockResource(loaded));
        THROW_LAST_ERROR_IF_NULL(start);
        bytes_ = {start, SizeofResource(nullptr, data)};
    }
    unsigned word() {
        THROW_HR_IF(E_UNEXPECTED, bytes_.size() < 2);
        const auto value = bytes_[0] | (bytes_[1] << 8);
        bytes_ = bytes_.subspan(2);
        return value;
    }
    Point point() { return {word() * (360. / 65535), northing(90 - word() * (180. / 65535))}; }
    std::wstring text() {
        std::wstring s(word(), L'\0');
        for (auto& c : s) { c = static_cast<wchar_t>(word()); }
        return s;
    }
private:
    std::span<const unsigned char> bytes_;
};
}

World::World(ID2D1Factory7* factory) {
    Reader input;
    std::vector<D2D1_POINT_2F> points;
    for (const bool lake : {false, true}) {
        for (auto n = input.word(); n; --n) {
            auto& feature = features_.emplace_back();
            feature.lake = lake;
            THROW_IF_FAILED(factory->CreatePathGeometry(feature.path.put()));
            wil::com_ptr<ID2D1GeometrySink> sink;
            THROW_IF_FAILED(feature.path->Open(sink.put()));
            for (auto rings = input.word(); rings; --rings) {
                points.resize(input.word());
                for (auto& vertex : points) {
                    const auto p = input.point();
                    vertex = {static_cast<float>(p.x), static_cast<float>(p.y)};
                }
                if (points.size() < 3) { continue; }
                sink->BeginFigure(points.front(), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLines(points.data() + 1, static_cast<UINT32>(points.size() - 1));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            }
            THROW_IF_FAILED(sink->Close());
            THROW_IF_FAILED(feature.path->GetBounds(nullptr, &feature.box));
        }
    }
    places.resize(input.word());
    for (auto& place : places) { place = {input.point(), input.word(), input.text(), input.text()}; }
    std::ranges::sort(places, {}, &Place::name);
}

bool World::land(Point p) const {
    bool inside{};
    for (const auto& feature : features_) {
        const D2D1_POINT_2F at{static_cast<float>(p.x), static_cast<float>(p.y)};
        BOOL hit{};
        if (at.x < feature.box.left || at.x > feature.box.right || at.y < feature.box.top || at.y > feature.box.bottom ||
            FAILED(feature.path->FillContainsPoint(at, nullptr, 0.001f, &hit)) || !hit) { continue; }
        inside = !feature.lake;   // The lakes come after the land.
    }
    return inside;
}

void World::draw(ID2D1RenderTarget& dc, composia::layout::Point origin, float scale, Size size, ID2D1Brush* land,
                 ID2D1Brush* water, ID2D1Brush* border) const {
    D2D1_MATRIX_3X2_F old{};
    dc.GetTransform(&old);
    const auto matrix = D2D1::Matrix3x2F::Scale(scale, scale) *
        D2D1::Matrix3x2F::Translation(origin.x, origin.y);
    dc.SetTransform(matrix * old);
    const auto restore = wil::scope_exit([&] { dc.SetTransform(old); });
    for (const auto& feature : features_) {
        const auto& b = feature.box;
        if (b.right * scale + origin.x < -1 || b.bottom * scale + origin.y < -1 ||
            b.left * scale + origin.x > size.width + 1 || b.top * scale + origin.y > size.height + 1) { continue; }
        dc.FillGeometry(feature.path.get(), feature.lake ? water : land);
        if (border && !feature.lake) { dc.DrawGeometry(feature.path.get(), border, 0.85f / scale); }
    }
}
}
