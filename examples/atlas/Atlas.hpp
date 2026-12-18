#pragma once

#include "World.hpp"
#include "Tiles.hpp"
#include <composia/Controls.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <composia/VirtualSurface.hpp>

namespace atlas {
std::optional<Point> coordinates(std::wstring_view);

class Map final : public composia::Element {
public:
    explicit Map(composia::Application&);
    World world;
    View view;
    std::function<void()> changed;
    std::function<bool()> dismiss;
    composia::composition::ContainerVisual layer;
    bool has_stops() const { return !route_.empty(); }
    void render();
    void locate(const Place&);
    void zoom(float factor);
    void fit();
    void refresh();
    void pop();
    void clear();
    void add_stop(Point);
    std::wstring summary() const;
    bool streets{true};
    std::unique_ptr<Tiles> source;
    void arrived();
    void directions() const;

private:
    void tile(composia::ScopedSurfaceDraw&, const RECT&);
    void place_names(float scale);
    void update();
    bool on_pointer(const composia::PointerEvent&) override;
    bool on_key(const composia::KeyEvent&) override;
    void on_capture_lost() noexcept override { pressed_ = false; }
    void on_layout_updated() override;
    composia::Application& app_;
    std::optional<composia::VirtualSurface> tiles_;
    composia::composition::CompositionSurfaceBrush brush_;
    composia::composition::SpriteVisual cursor_;
    std::vector<Point> route_;
    std::optional<Point> marker_;
    double length_{};
    Point anchor_{};
    composia::layout::Point press_{};
    int level_{};
    bool pressed_{}, dragging_{}, dirty_{true}, repaint_{true};
    std::uint64_t generation_{};
    LONG labelWidth_{};
};

class Atlas final : public composia::ElementWindow {
public:
    explicit Atlas(composia::Application&, bool online = true);
private:
    enum class Panel { closed, places, saved, recent, cities, countries };
    void display(Panel panel);
    void filter(std::optional<std::size_t> keep = {});
    void go();
    void arrange_results();
    void on_resize() override;
    void bookmark();
    void on_paint() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;
    std::shared_ptr<Map> map_;
    std::shared_ptr<composia::Element> rail_, bar_, sheet_, status_, scaleBar_, zoom_, homeCard_;
    std::shared_ptr<composia::controls::Button> cities_, countries_, add_, credit_, undo_, clear_;
    std::shared_ptr<composia::controls::Toggle> layers_;
    std::shared_ptr<composia::TextBox> search_;
    std::shared_ptr<composia::controls::List> results_;
    std::shared_ptr<composia::controls::Button> save_;
    Panel panel_{Panel::closed};
    std::vector<std::size_t> recent_;
    std::optional<std::wstring> lastQuery_;
    std::vector<std::size_t> matches_;
    std::vector<composia::Connection> connections_;
};
}
