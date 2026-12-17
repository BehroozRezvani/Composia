#pragma once

#include "World.hpp"
#include <composia/Controls.hpp>
#include <composia/ElementWindow.hpp>
#include <composia/TextBox.hpp>
#include <composia/VirtualSurface.hpp>

namespace atlas {
class Map final : public composia::Element {
public:
    explicit Map(composia::Application&);
    World world;
    View view;
    std::function<void()> changed;
    void render();
    void locate(const Place&);
    void zoom(float factor);
    void fit();
    void refresh();
    void pop();
    void clear();
    void add_stop(Point);
    std::wstring summary() const;
    bool borders{true}, names{true};

private:
    void tile(composia::ScopedSurfaceDraw&, const RECT&, float rasterScale);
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
    Point anchor_{}, press_{};
    bool pressed_{}, dragging_{}, dirty_{true}, repaint_{true};
    std::uint64_t generation_{};
    float scale_{};
    LONG labelWidth_{};
};

class Atlas final : public composia::ElementWindow {
public:
    explicit Atlas(composia::Application&);
private:
    void filter(std::optional<std::size_t> keep = {});
    void bookmark();
    void on_paint() override;
    void on_appearance_changed() override;
    std::optional<LRESULT> on_message(UINT, WPARAM, LPARAM) override;
    std::shared_ptr<Map> map_;
    std::shared_ptr<composia::controls::StyleScope> rail_;
    std::shared_ptr<composia::TextBox> search_;
    std::shared_ptr<composia::controls::List> results_;
    std::shared_ptr<composia::controls::Button> save_;
    std::vector<std::size_t> matches_;
    std::vector<composia::Connection> connections_;
};
}
